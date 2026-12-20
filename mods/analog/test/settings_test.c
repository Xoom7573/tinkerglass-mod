// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../view/settings.c"
#include "../view/picture.c"
#include "../view/fm_cvbs_demod.c"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static analog_settings_t from(const char *text) {
    char path[] = "/tmp/tg-settings-XXXXXX";
    const int fd = mkstemp(path);
    if (write(fd, text, strlen(text)) != (ssize_t)strlen(text)) abort();
    close(fd);
    analog_settings_t s;
    settings_read(path, &s);
    unlink(path);
    return s;
}

/* A field of one grey, then the same a little brighter: the temporal filter pulls the second towards the first */
static int second_field(int temporal) {
    static calm_t m;
    static field_t f;
    analog_settings_t s = from(temporal ? "temporal_filter=1\n" : "temporal_filter=0\n");
    int despike = 1, steady = 0, lowpass = 0, fly = 1;
    settings_apply(&s, &despike, &steady, &g_calm, &lowpass, &fly, &g_hold_lost);
    memset(&m, 0, sizeof m);
    memset(&f, 0, sizeof f);
    f.h = 240;
    memset(f.y, 100, sizeof f.y);
    memset(f.c, 128, sizeof f.c);
    field_calm(&m, &f, 0, f.h);
    memset(f.y, 104, sizeof f.y);
    field_calm(&m, &f, 0, f.h);
    return f.y[100][300];
}

/* One sample far outside its neighbours: the click filter replaces it */
static int click(int on) {
    static fm_cvbs_demod_t d;
    analog_settings_t s = from(on ? "click_filter=Single samples\n" : "click_filter=Off\n");
    int calm = 1, lowpass = 0, hold = 1;
    memset(&d, 0, sizeof d);
    settings_apply(&s, &d.despike, &d.steady_black, &calm, &lowpass, &d.flywheel, &hold);
    int16_t x[9] = { 0, 100, 0, -100, 20000, -100, 0, 100, 0 };
    despike_q13(&d, x, 8, NULL);
    return x[4];
}

int main(void) {
    analog_settings_t s;
    settings_read("/nonexistent/analog.conf", &s);
    CHECK(s.wide == 1 && s.combine == 2 && s.click_filter == CVBS_CLICK_IMPULSES && s.temporal == 1 && s.shape == PIC_SHAPE_43);
    CHECK(s.channel_filter == 1 && s.steady_black == 1 && s.flywheel == 1 && s.hold_lost == 1);
    CHECK(s.hud_side == 3 && s.hud_vpos == 2 && s.hud_size == 1);
    CHECK(s.cp_offload == 1);
    s = from("cp_offload=0\n");
    CHECK(s.cp_offload == 0);
    s = from("record_fields=1\nbandwidth=20 MHz\nclick_filter=Off\ntemporal_filter=0\n");
    CHECK(s.wide == 1 && s.click_filter == 0 && s.temporal == 0 && s.combine == 2);
    CHECK(s.shape == PIC_SHAPE_43);
    s = from("picture_shape=16:9\n");
    CHECK(s.shape == PIC_SHAPE_169);
    s = from("picture_shape=Native 2x\n");
    CHECK(s.shape == PIC_SHAPE_2X);
    s = from("picture_shape=4:3\n");
    CHECK(s.shape == PIC_SHAPE_43);
    s = from("picture_shape=2:1\n");
    CHECK(s.shape == PIC_SHAPE_43);
    s = from("bandwidth=20 MHz\nantennas=Two combined\n");
    CHECK(s.wide == 1 && s.combine == 1);
    s = from("antennas=All four\n");
    CHECK(s.combine == 2);
    s = from("antennas=Best one\n");
    CHECK(s.combine == 0);
    s = from("bandwidth=10 MHz\nclick_filter=Single samples\n");
    CHECK(s.wide == 0 && s.click_filter == 1 && s.temporal == 1);
    s = from("bandwidth=\nantennas=x\nclick_filter=x\n");
    CHECK(s.wide == 1 && s.combine == 2 && s.click_filter == CVBS_CLICK_IMPULSES);

    /* the old 0/1 are not among click_filter's choices: the default, as Settings shows it */
    s = from("click_filter=0\n");
    CHECK(s.click_filter == CVBS_CLICK_IMPULSES);
    s = from("click_filter=1\n");
    CHECK(s.click_filter == CVBS_CLICK_IMPULSES);

    /* click_filter's third choice and the switches (on unless set off) */
    CHECK(s.channel_filter == 1 && s.steady_black == 1);
    s = from("channel_filter=0\nsteady_black=0\nsync_flywheel=0\nhold_lost_lines=0\n");
    CHECK(s.channel_filter == 0 && s.steady_black == 0 && s.flywheel == 0 && s.hold_lost == 0);
    s = from("click_filter=Phase impulses\nchannel_filter=1\nsteady_black=1\n");
    CHECK(s.click_filter == CVBS_CLICK_IMPULSES && s.channel_filter == 1 && s.steady_black == 1);
    s = from("click_filter=Off\n");
    CHECK(s.click_filter == CVBS_CLICK_OFF);
    s = from("click_filter=Single samples\n");
    CHECK(s.click_filter == CVBS_CLICK_SPIKES);
    {
        int despike = 0, steady = 0, calm = 1, lowpass = 0, fly = 0, hold = 0;
        s = from("click_filter=Phase impulses\nchannel_filter=1\nsteady_black=1\n");
        settings_apply(&s, &despike, &steady, &calm, &lowpass, &fly, &hold);
        CHECK(despike == CVBS_CLICK_IMPULSES && steady == 1 && lowpass == 1 && fly == 1 && hold == 1);
        s = from("sync_flywheel=0\nhold_lost_lines=0\n");
        settings_apply(&s, &despike, &steady, &calm, &lowpass, &fly, &hold);
        CHECK(fly == 0 && hold == 0);
    }

    const int mixed = second_field(1), plain = second_field(0);
    CHECK(mixed < 104 && mixed >= 100);
    CHECK(plain == 104);

    CHECK(click(1) != 20000);
    CHECK(click(0) == 20000);

    s = from("hud_side=Center\nhud_vpos=Middle\n");
    CHECK(s.hud_side == 3 && s.hud_vpos == 1);
    s = from("hud_side=Left\nhud_vpos=Top\n");
    CHECK(s.hud_side == 1 && s.hud_vpos == 2);

    CHECK(from("").tone == CVBS_TONE_STANDARD && from("tone=x\n").tone == CVBS_TONE_STANDARD);
    CHECK(from("tone=Natural\n").tone == CVBS_TONE_NATURAL && from("tone=Soft\n").tone == CVBS_TONE_SOFT);
    CHECK(from("tone=Soft\ntone=Standard\n").tone == CVBS_TONE_STANDARD);
    s = from("tone=Custom\n");
    CHECK(s.tone == CVBS_TONE_CUSTOM && s.tone_brightness == 4 && s.tone_contrast == 80 && s.tone_shadows == 0 && s.tone_highlights == 0 && s.tone_colour == 100);
    s = from("tone=Custom\ntone_brightness=-6\ntone_contrast=95\ntone_shadows=30\ntone_highlights=40\ntone_colour=0\n");
    CHECK(s.tone_brightness == -6 && s.tone_contrast == 95 && s.tone_shadows == 30 && s.tone_highlights == 40 && s.tone_colour == 0);
    s = from("tone_brightness=-99\ntone_contrast=0\ntone_shadows=-1\ntone_highlights=900\ntone_colour=900\n");
    CHECK(s.tone == CVBS_TONE_STANDARD && s.tone_brightness == -20 && s.tone_contrast == 50 && s.tone_shadows == 0 && s.tone_highlights == 100 && s.tone_colour == 150);
    s = from("tone_brightness=x\ntone_contrast=\ntone_shadows=1x\ntone_highlights=x\ntone_colour=x\n");
    CHECK(s.tone_brightness == 4 && s.tone_contrast == 80 && s.tone_shadows == 0 && s.tone_highlights == 0 && s.tone_colour == 100);

    /* sharpening: nothing of it unless the switch is on, whatever its three settings say; out of range is held within */
    s = from("sharpen_strength=80\nsharpen_noise=20\nsharpen_scaler=Sharpest\n");
    CHECK(s.sharpen == 0 && s.sharpen_core == 0 && s.sharpen_scaler == 0);
    s = from("sharpen=1\n");
    CHECK(s.sharpen == 50 && s.sharpen_core == 12 && s.sharpen_scaler == 0);
    s = from("sharpen_strength=80\nsharpen_noise=20\nsharpen_scaler=Sharpest\nsharpen=1\n");
    CHECK(s.sharpen == 80 && s.sharpen_core == 20 && s.sharpen_scaler == 2);
    s = from("sharpen=1\nsharpen_strength=900\nsharpen_noise=-4\nsharpen_scaler=Sharper\n");
    CHECK(s.sharpen == 100 && s.sharpen_core == 0 && s.sharpen_scaler == 1);
    s = from("sharpen=1\nsharpen_strength=5x\nsharpen_noise=\nsharpen_scaler=x\n");
    CHECK(s.sharpen == 50 && s.sharpen_core == 12 && s.sharpen_scaler == 0);
    s = from("sharpen=x\n");
    CHECK(s.sharpen == 0);
    s = from("");
    CHECK(s.sharpen == 0 && s.sharpen_core == 0 && s.sharpen_scaler == 0);

    if (fails) return 1;
    puts("settings: ok");
    return 0;
}
