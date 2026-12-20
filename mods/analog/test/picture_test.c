// SPDX-License-Identifier: AGPL-3.0-or-later
/* picture.c on the host, and built for aarch64 its NEON paths: both must give the checksums in main(). */
#include "../view/picture.c"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define SHARPEN_SUM 0x350db267u

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s: ", #c); printf(__VA_ARGS__); puts(""); } } while (0)

static field_t f;
static scaler_t s;
static uint32_t argb[FIELD_H * FIELD_W];
#define STRIDE 2048
static int width, height;               /* the picture's: PIC_W x PIC_H, PIC_WIDE x PIC_H, PIC_2X_W x PIC_2X_H */
static uint8_t out[STRIDE * PIC_H * 3 / 2];
#define Y(row, x)  out[(row) * STRIDE + (x)]
#define UV(row, x) out[(height + (row)) * STRIDE + (x)]

static void scale(void) {
    picture_begin(&s, &f);
    picture_across(&s, &f, 0, f.h);
    picture_down(&s, &f, out, out + STRIDE * height, STRIDE, 0, height);
}
static void fill(uint32_t c) { for (int i = 0; i < FIELD_H * FIELD_W; i++) argb[i] = c; }

/* A field of one grey; lines [from, to) are torn: white, and the decoder says noise */
static void torn_field(calm_t *m, int lower, int grey, int from, int to, int noise) {
    f.h = 240; f.lower = lower;
    memset(f.c, 128, sizeof f.c);
    memset(f.noise, 0, sizeof f.noise);
    for (int l = 0; l < 240; l++) memset(f.y[l], l >= from && l < to ? 235 : grey, FIELD_W);
    for (int l = from; l < to; l++) f.noise[l] = (uint8_t)noise;
    for (int l = 0; l < 240; l += 8) field_calm(m, &f, l, l + 8);
}
static int white(void) { int n = 0; for (int l = 0; l < 240; l++) n += f.y[l][300] > 200; return n; }

static void bursts(void) {
    static calm_t m;
    torn_field(&m, 0, 60, 100, 106, 9);
    CHECK(white() == 6, "the first field has nothing to hold: %d", white());
    for (int i = 0; i < 4; i++) torn_field(&m, i & 1, 60, 0, 0, 0);
    torn_field(&m, 0, 120, 100, 106, 9);
    CHECK(white() == 0, "a burst is hidden: %d", white());
    CHECK(f.y[103][300] == 60 && f.y[106][300] == 60, "by the line of a frame ago, and the line after it: %d %d", f.y[103][300], f.y[106][300]);
    CHECK(f.y[99][300] == 120 && f.y[107][300] == 120, "the lines around it are today's: %d %d", f.y[99][300], f.y[107][300]);
    torn_field(&m, 0, 120, 100, 106, 9);
    CHECK(white() == 0, "a second time: %d", white());
    torn_field(&m, 0, 120, 100, 106, 9);
    CHECK(white() == 6, "not a third time, nothing is held for long: %d", white());
    for (int i = 0; i < 4; i++) torn_field(&m, i & 1, 120, 0, 0, 0);
    torn_field(&m, 0, 120, 100, 106, BURST_BEGIN - 1);
    CHECK(white() == 6, "a bright spot stays: %d", white());
    /* a weak transmitter: noise everywhere. Once it is, nothing is held */
    for (int i = 0; i < 8; i++) torn_field(&m, i & 1, 120, 0, 0, 0);
    torn_field(&m, 0, 120, 0, 240, 9);
    CHECK(white() >= 240 - BURST_LINES * 5 / 4, "the snow comes through at once: %d", white());
    torn_field(&m, 1, 120, 0, 240, 9);
    CHECK(white() == 240, "and then all of it: %d", white());
}

/* Every pixel across by the rule itself: 2x pixel doubling for Native 2x, cubic filter elsewhere */
static void across_by_rule(void) {
    int bad = 0;
    for (int p = 0; p < 3; p++) for (int l = 0; l < f.h; l++) for (int x = 0, out_w = p ? width / 2 : width, in = p ? FIELD_W / 2 : FIELD_W; x < out_w; x++) {
        const uint8_t *src = p ? f.c[p - 1][l] : f.y[l];
        if (width == PIC_2X_W) { bad += s.across[p][l * width + x] != src[x / 2]; continue; }
        const double at = (x + 0.5) * in / out_w - 0.5;
        const int x0 = (int)floor(at);
        const taps_t t = cubic(at - x0);
        int v[4];
        for (int j = 0; j < 4; j++) { const int k = x0 - 1 + j; v[j] = src[k < 0 ? 0 : k >= in ? in - 1 : k]; }
        bad += s.across[p][l * width + x] != tap4(v[0], v[1], v[2], v[3], t.w);
    }
    CHECK(!bad, "%d wide: %d pixels not by the rule", width, bad);
}

/* want: the checksum of the pictures below. In 4:3 it is that of the scaler before it had a second width; a change of the filter or of the
 * text's rule on purpose changes both */
static void pictures(int w, int h_out, uint32_t want_sum) {
    uint32_t sum = 2166136261u;
    width = w;
    height = h_out;
    picture_init(w, h_out);
    memset(&s, 0, sizeof s);

    static const struct { uint32_t c; int y, u, v; } flat[] = {
        { 0xff000000, 16, 128, 128 }, { 0xffffffff, 235, 128, 128 }, { 0xffff0000, 63, 102, 240 },
        { 0xff00ff00, 172, 42, 26 }, { 0xff0000ff, 32, 240, 118 } };
    for (unsigned i = 0; i < sizeof flat / sizeof *flat; i++) {
        fill(flat[i].c); f.h = 240; field_lines_from_argb(&f, argb, 0, 240); f.lower = i & 1; scale();
        int ok = 1;
        for (int r = 0; r < height; r++) for (int x = 0; x < width; x++) ok &= abs(Y(r, x) - flat[i].y) <= 1;
        for (int r = 0; r < height / 2; r++) for (int x = 0; x < width; x += 2)
            ok &= abs(UV(r, x) - flat[i].u) <= 1 && abs(UV(r, x + 1) - flat[i].v) <= 1;
        CHECK(ok, "flat %08x: got %d %d %d", flat[i].c, Y(500, 700), UV(250, 700), UV(250, 701));
    }

    /* A field that grows: the same picture as from the whole one, although the lines to come hold rubbish, and no row waits
     * for a line more than its filter needs */
    for (int v = 0; v < 8; v++) {
        static field_t all;
        static scaler_t g;
        static uint8_t want[STRIDE * PIC_H * 3 / 2], got[sizeof want];
        all.h = v & 1 ? 288 : 240; all.lower = v >> 1 & 1;
        for (int l = 0; l < all.h; l++) for (int x = 0; x < FIELD_W; x++) {
            all.y[l][x] = (x / 9 + l / 5) % 4 == 0 ? (x / 3 % 3 ? 235 : 20) : (uint8_t)(rand() % 200 + 20);
            all.c[0][l][x / 2] = (uint8_t)rand(); all.c[1][l][x / 2] = (uint8_t)rand();
        }
        memset(&g, 0, sizeof g);
        picture_begin(&g, &all);
        g.osd = v >> 2 & 1;
        picture_across(&g, &all, 0, all.h);
        picture_down(&g, &all, want, want + STRIDE * height, STRIDE, 0, height);
        f = all;
        memset(f.y, 0x77, sizeof f.y); memset(f.c, 0x77, sizeof f.c);
        memset(&g, 0x77, sizeof g);
        memset(&g.white, 0, sizeof g.white); g.h = 0;
        picture_begin(&g, &f);
        g.osd = v >> 2 & 1;
        int rows = 0, waits = 0;
        for (int l = 0, e; l < f.h; l = e) {
            e = l + 1 + rand() % 6;
            if (e > f.h) e = f.h;
            memcpy(f.y[l], all.y[l], (size_t)(e - l) * FIELD_W);
            for (int p = 0; p < 2; p++) memcpy(f.c[p][l], all.c[p][l], (size_t)(e - l) * FIELD_W / 2);
            picture_across(&g, &f, l, e);
            const int r = picture_ready(&g, &f, rows, e);
            if (r > rows) picture_down(&g, &f, got, got + STRIDE * height, STRIDE, rows, r);
            rows = r;
            if (e < f.h && e - rows * f.h / height > 3) waits++;
        }
        CHECK(rows == height && !waits, "%d lines, lower %d: %d rows, %d times more than 3 lines behind", f.h, f.lower, rows, waits);
        int bad = 0;
        for (int r = 0; r < height * 3 / 2; r++) bad += memcmp(want + r * STRIDE, got + r * STRIDE, width) != 0;
        CHECK(!bad, "%d lines, lower %d, text %d: %d rows differ", f.h, f.lower, g.osd, bad);
    }

    /* A slope seen by both fields of one frame must land on the same rows: no bobbing */
    for (int h = 240; h <= 288; h += 48) {
        int at[2][PIC_H];
        for (int lower = 0; lower < 2; lower++) {
            f.h = h; f.lower = lower;
            for (int l = 0; l < h; l++) memset(f.y[l], 16 + (2 * l + lower) * 200 / (2 * h), FIELD_W);
            memset(f.c, 128, sizeof f.c);
            scale();
            for (int r = 0; r < height; r++) at[lower][r] = Y(r, 720);
        }
        int worst = 0;
        for (int r = 12; r < height - 12; r++) { int d = abs(at[0][r] - at[1][r]); if (d > worst) worst = d; }
        CHECK(worst <= 1, "h=%d: the fields differ by %d", h, worst);
    }

    /* Noise: edges stay inside the picture, and a checksum to compare C with NEON */
    unsigned seed = 1;
    for (int i = 0; i < FIELD_H * FIELD_W; i++) { seed = seed * 1103515245u + 12345u; argb[i] = seed ^ (seed >> 13); }
    for (int h = 240; h <= 288; h += 48) for (int lower = 0; lower < 2; lower++) for (int text = 0; text < 2; text++) {
        memset(out, 7, sizeof out);
        f.h = h; field_lines_from_argb(&f, argb, 0, h); f.lower = lower;
        for (int l = 10; l < h; l += 20) for (int x = 40; x < 600; x += 50) for (int k = 0; k < 6; k++) {       /* the OSD's text: white, black edges */
            memset(&f.y[l + k][x], 16, 9); memset(&f.y[l + k][x + 2], 235, 5);
        }
        picture_begin(&s, &f);
        s.osd = text ? OSD_SURE : -OSD_SURE;
        picture_across(&s, &f, 0, h);
        if (width != PIC_2X_W) across_by_rule();
        picture_down(&s, &f, out, out + STRIDE * height, STRIDE, 0, height);
        int ok = 1;
        for (int r = 0; r < height * 3 / 2; r++) for (int x = width; x < STRIDE; x++) ok &= out[r * STRIDE + x] == 7;
        CHECK(ok, "wrote outside the picture");
        for (int r = 0; r < height * 3 / 2; r++) for (int x = 0; x < width; x++) sum = (sum ^ out[r * STRIDE + x]) * 16777619u;
    }
    CHECK(sum == want_sum, "%dx%d: checksum %08x, not %08x", width, height, sum, want_sum);

    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < 50; i++) { f.h = 240; field_lines_from_argb(&f, argb, 0, 240); scale(); }
    clock_gettime(CLOCK_MONOTONIC, &b);
    fprintf(stderr, "%dx%d: %.2f ms per field\n", width, height, ((b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6) / 50);
}

static double contrast(const uint8_t *p, double mhz) {
    const double w = 2 * 3.14159265358979 * mhz * 52.4 / FIELD_W;
    double a = 0, b = 0;
    for (int x = 8; x < FIELD_W - 8; x++) { a += (p[x] - 126) * sin(w * x); b += (p[x] - 126) * cos(w * x); }
    return 2 * hypot(a, b) / (FIELD_W - 16);
}
static void stripes(double mhz, double amp) {
    f.h = 240;
    for (int l = 0; l < 240; l++) for (int x = 0; x < FIELD_W; x++) f.y[l][x] = (uint8_t)lround(126 + amp * sin(2 * 3.14159265358979 * mhz * 52.4 / FIELD_W * x));
}

static void sharpening(void) {
    static field_t was;
    stripes(3, 40);
    was = f;
    field_sharpen(&f, 0, 240, 0, 0);
    CHECK(!memcmp(&was, &f, sizeof f), "a gain of 0 changes the picture");
    field_sharpen(&f, 10, 20, 128, 12);
    CHECK(!memcmp(was.y, f.y, 10 * FIELD_W) && !memcmp(was.y[20], f.y[20], 220 * FIELD_W) && memcmp(was.y[10], f.y[10], FIELD_W), "other lines than asked for");
    CHECK(!memcmp(was.c, f.c, sizeof f.c), "the colours change");

    static const struct { double mhz; int gain; double from, to; } g[] = { { 0.25, 256, 0.98, 1.05 }, { 1, 128, 1.05, 1.15 }, { 3, 128, 1.45, 1.55 }, { 3, 256, 1.9, 2.05 } };
    for (unsigned i = 0; i < sizeof g / sizeof *g; i++) {
        stripes(g[i].mhz, 40);
        const double before = contrast(f.y[7], g[i].mhz);
        field_sharpen(&f, 0, 240, g[i].gain, 0);
        const double is = contrast(f.y[7], g[i].mhz) / before;
        CHECK(is > g[i].from && is < g[i].to, "%.2f MHz, gain %d: %.2f", g[i].mhz, g[i].gain, is);
    }

    for (int x = 0; x < FIELD_W; x++) f.y[0][x] = x < 320 ? 120 : 126;         /* 6 up: less than the core */
    was = f;
    field_sharpen(&f, 0, 1, 256, 12);
    CHECK(!memcmp(was.y[0], f.y[0], FIELD_W), "grain is sharpened");
    for (int x = 0; x < FIELD_W; x++) f.y[0][x] = x & 4 ? 235 : 16;
    field_sharpen(&f, 0, 1, 1023, 0);
    int bad = 0;
    for (int x = 0; x < FIELD_W; x++) bad += f.y[0][x] != (x & 4 ? 235 : 16);
    CHECK(!bad, "%d pixels outside video range", bad);

    unsigned seed = 1;
    uint32_t sum = 2166136261u;
    static const int set[][2] = { { 26, 0 }, { 128, 12 }, { 256, 40 }, { 1023, 0 } };
    for (unsigned i = 0; i < sizeof set / sizeof *set; i++) {
        for (int l = 0; l < 240; l++) for (int x = 0; x < FIELD_W; x++) { seed = seed * 1103515245u + 12345u; f.y[l][x] = (uint8_t)(16 + (seed >> 16) % 220); }
        field_sharpen(&f, 0, 240, set[i][0], set[i][1]);
        for (int l = 0; l < 240; l++) for (int x = 0; x < FIELD_W; x++) sum = (sum ^ f.y[l][x]) * 16777619u;
    }
    CHECK(sum == SHARPEN_SUM, "sharpened noise: checksum %08x, not %08x", sum, SHARPEN_SUM);
}

/* The flight controller's text is found in every tone, and a camera's white is not taken for it */
static void text_levels(void) {
    static const struct { tone_t tone; uint8_t white, black, sky; } at[] = {
        { { 0 }, 235, 30, 215 }, { { .tone = 1 }, 235, 42, 216 }, { { .tone = 2 }, 194, 45, 178 },
        { { 3, 4, 80, 0, 0 }, 182, 45, 168 }, { { 3, 20, 50, 100, 0 }, 182, 45, 168 }, { { 3, -20, 60, 0, 0 }, 182, 45, 168 },
        { { 3, 0, 100, 0, 100 }, 182, 45, 168 }, { { 3, 4, 80, 100, 100 }, 182, 45, 168 } };
    for (int t = 0; t < (int)(sizeof at / sizeof *at); t++) {
        f.tone = at[t].tone;
        for (int pass = 0; pass < 2; pass++) {
            f.h = 240;
            for (int l = 0; l < 240; l++) for (int x = 0; x < FIELD_W; x++)
                f.y[l][x] = l >= 100 && l < 112 && x >= 300 && x < 340 ? (x / 10 & 1 ? (pass ? at[t].sky : at[t].white) : at[t].black) : 100;
            memset(f.c, 128, sizeof f.c);
            picture_begin(&s, &f);
            picture_curve(&s, &f, 0, f.h);
            picture_across(&s, &f, 0, f.h);
            int n = 0;
            for (int b = 0; b < width / OSD_BLOCK; b++) n += s.text[105][b];
            CHECK(pass ? !n : n > 0, "tone %d, %s: %d blocks of text", t, pass ? "sky" : "text", n);
        }
    }
    f.tone = (tone_t){ 0 };
}

/* What custom shows a level of the signal as, 16 to 235 */
static int shown(tone_t t, double ire) {
    f.h = 240; f.tone = t;
    memset(f.y, (int)lround(16 + 219 * (ire / 100 + 0.06) / 1.4), sizeof f.y);
    picture_begin(&s, &f);
    picture_curve(&s, &f, 0, 8);
    return f.y[3][300];
}
static void sliders(void) {
    const tone_t dflt = { CVBS_TONE_CUSTOM, 4, 80, 0, 0 }, plain = { CVBS_TONE_CUSTOM, 0, 100, 0, 0 };
    for (int i = 0; i <= 120; i += 10) {
        const double soft = 16 + 219 * (i / 100.0 + 0.05) / 1.29, natural = 16 + 219 * fmin(i / 100.0, 1);
        CHECK(abs(shown(dflt, i) - (int)lround(soft)) <= 7, "the defaults are not close to Soft: %d IRE is %d, not %.0f", i, shown(dflt, i), soft);
        CHECK(abs(shown(plain, i) - (int)lround(natural)) <= 2, "0 and 100 %% are not Natural: %d IRE is %d, not %.0f", i, shown(plain, i), natural);
    }
    tone_t t = dflt;
#define IS(ire) shown(t, ire)
#define WAS(ire) shown(dflt, ire)
    t.brightness = 14;  CHECK(IS(0) - WAS(0) > 18 && IS(60) - WAS(60) > 18, "brightness: %d %d", IS(0) - WAS(0), IS(60) - WAS(60));
    t = dflt; t.contrast = 100; CHECK(IS(0) == WAS(0) && IS(80) - WAS(80) > 30, "contrast: %d %d", IS(0) - WAS(0), IS(80) - WAS(80));
    t = dflt; t.shadows = 100;  CHECK(abs(IS(0) - WAS(0)) <= 1 && IS(20) - WAS(20) > 30 && IS(110) - WAS(110) < 5, "shadows: %d %d %d", IS(0) - WAS(0), IS(20) - WAS(20), IS(110) - WAS(110));
    t = plain; CHECK(IS(105) == 235 && IS(120) == 235, "nothing to protect: %d %d", IS(105), IS(120));
    t.highlights = 100; CHECK(IS(120) - IS(105) >= 4 && IS(120) < 235 && abs(IS(40) - shown(plain, 40)) <= 1, "highlights: %d %d %d", IS(105), IS(120), IS(40));

    /* No place of any slider turns the picture's order around or leaves video range */
    int bad = 0, n = 0;
    for (int b = -20; b <= 20; b += 10) for (int c = 50; c <= 120; c += 10) for (int l = 0; l <= 100; l += 20) for (int h = 0; h <= 100; h += 20, n++) {
        f.tone = (tone_t){ CVBS_TONE_CUSTOM, b, c, l, h };
        picture_begin(&s, &f);
        bad += s.curve[0] < 16 || s.curve[255] > 235 || s.osd_white <= s.osd_black;
        for (int i = 1; i < 256; i++) bad += s.curve[i] < s.curve[i - 1];
    }
    CHECK(!bad, "%d wrong in %d curves", bad, n);

    /* Only the lines asked for, no colours, and nothing in the other tones; every value through the table */
    static field_t was;
    for (int l = 0; l < 240; l++) for (int x = 0; x < FIELD_W; x++) f.y[l][x] = (uint8_t)(x + 3 * l);
    f.tone = (tone_t){ CVBS_TONE_CUSTOM, 6, 90, 60, 50 };
    was = f;
    picture_begin(&s, &f);
    picture_curve(&s, &f, 10, 20);
    for (int l = 0; l < 240; l++) for (int x = 0; x < FIELD_W; x++) bad += f.y[l][x] != (l >= 10 && l < 20 ? s.curve[was.y[l][x]] : was.y[l][x]);
    CHECK(!bad && !memcmp(was.c, f.c, sizeof f.c), "%d pixels wrong", bad);
    for (int k = 0; k < CVBS_TONE_CUSTOM; k++) {
        f.tone.tone = k;
        was = f;
        picture_begin(&s, &f);
        picture_curve(&s, &f, 0, 240);
        CHECK(!memcmp(&was, &f, sizeof f), "tone %d goes through the curve", k);
    }
    f.tone = (tone_t){ 0 };
}

int main(void) {
    pictures(PIC_W, PIC_H, 0xfab9dd1du);
    pictures(PIC_WIDE, PIC_H, 0xdc6c90a7u);
    pictures(PIC_2X_W, PIC_2X_H, 0x17661987u);

    /* The sharper filters, switched to while running, and back to the same picture as before */
    static const struct { int choice; uint32_t sum[3]; } scalers[] = {
        { 1, { 0x1aac8e4du, 0xe9b84550u, 0xfe6e72ddu } },
        { 2, { 0xb41c043cu, 0x0be56242u, 0x6d38e897u } },
        { 0, { 0xfab9dd1du, 0xdc6c90a7u, 0x17661987u } } };
    for (unsigned i = 0; i < sizeof scalers / sizeof *scalers; i++) {
        picture_sharpness(&s, scalers[i].choice);
        CHECK(!s.taps_h, "the rows keep the old filter");
        pictures(PIC_W, PIC_H, scalers[i].sum[0]);
        pictures(PIC_WIDE, PIC_H, scalers[i].sum[1]);
        pictures(PIC_2X_W, PIC_2X_H, scalers[i].sum[2]);
    }
    sharpening();
    text_levels();
    sliders();

    /* Field order */
    parity_t p = { 0 };
    int bad = 0;
    for (int i = 0; i < 200; i++) {
        int got = parity_next(&p, i % 37 == 30 ? 0.5f : (i & 1) ? 0.21f : 0.71f);
        if (i > 20) bad += got != (i & 1);
    }
    CHECK(!bad, "interlaced: %d wrong", bad);
    for (int i = 0; i < 60; i++) { int got = parity_next(&p, 0.21f); if (i > 40) bad += got != 1; }
    CHECK(!bad, "progressive: %d wrong", bad);

    bursts();

    puts(fails ? "FAIL" : "ok");
    return fails != 0;
}
