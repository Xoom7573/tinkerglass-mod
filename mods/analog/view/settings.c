// SPDX-License-Identifier: AGPL-3.0-or-later
#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int on(const char *v, int dflt) {
    return v[0] == '1' ? 1 : v[0] == '0' ? 0 : dflt;
}

/* click_filter's 0 and 1 from before it got a third choice: the default, as Settings shows them (tgc_cfg_get) */
static int click_choice(const char *v, int dflt) {
    if (!strncmp(v, "Off", 3)) return 0;
    if (!strncmp(v, "Single", 6)) return 1;
    if (!strncmp(v, "Phase", 5)) return 2;
    return dflt;
}
/* an enum's label (mod.json's options, in G3H_* order) as its index; anything else keeps the default */
static int choice(const char *v, const char *const *labels, int dflt) {
    for (int i = 0; labels[i]; i++) if (!strcmp(v, labels[i])) return i;
    return dflt;
}
static const char *const HUD_SIDE[] = { "Off", "Left", "Right", "Center", NULL };
static const char *const HUD_VPOS[] = { "Bottom", "Middle", "Top", NULL };
static const char *const HUD_SIZE[] = { "Small", "Medium", "Large", "Extra large", NULL };
static const char *const TONE_LABEL[] = { "Standard", "Natural", "Soft", "Custom", NULL };       /* CVBS_TONE_* */
static const char *const SCALER[] = { "Normal", "Sharper", "Sharpest", NULL };

/* an int setting within mod.json's limits */
static int number(const char *v, int min, int max, int dflt) {
    char *end;
    const long n = strtol(v, &end, 10);
    return end == v || *end ? dflt : n < min ? min : n > max ? max : (int)n;
}

void settings_read(const char *path, analog_settings_t *s) {
    s->wide = 1;
    s->combine = 2;
    s->shape = PIC_SHAPE_43;
    s->click_filter = 2;
    s->temporal = 1;
    s->channel_filter = 1;
    s->steady_black = 1;
    s->flywheel = 1;
    s->hold_lost = 1;
    s->cp_offload = 1;
    s->hud_side = 3;                    /* Center */
    s->hud_vpos = 2;                    /* Top */
    s->hud_size = 1;                    /* Medium */
    s->tone = 0;
    s->tone_brightness = 4;
    s->tone_contrast = 80;
    s->tone_shadows = s->tone_highlights = 0;
    s->tone_colour = 100;
    s->sharpen = s->sharpen_core = s->sharpen_scaler = 0;
    int sharpen = 0, strength = 50, noise = 12, scaler = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *v = strchr(line, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(line, "bandwidth")) s->wide = !strncmp(v, "20", 2) ? 1 : !strncmp(v, "10", 2) ? 0 : s->wide;
        if (!strcmp(line, "antennas"))
            s->combine = !strncmp(v, "All", 3) ? 2 : !strncmp(v, "Two", 3) ? 1 : !strncmp(v, "Best", 4) ? 0 : s->combine;
        if (!strcmp(line, "picture_shape")) s->shape = !strcmp(v, "16:9") ? PIC_SHAPE_169 : !strcmp(v, "Native 2x") ? PIC_SHAPE_2X : !strcmp(v, "4:3") ? PIC_SHAPE_43 : s->shape;
        if (!strcmp(line, "click_filter")) s->click_filter = click_choice(v, 2);
        if (!strcmp(line, "channel_filter")) s->channel_filter = on(v, 1);
        if (!strcmp(line, "steady_black")) s->steady_black = on(v, 1);
        if (!strcmp(line, "sync_flywheel")) s->flywheel = on(v, 1);
        if (!strcmp(line, "hold_lost_lines")) s->hold_lost = on(v, 1);
        if (!strcmp(line, "temporal_filter")) s->temporal = on(v, 1);
        if (!strcmp(line, "cp_offload")) s->cp_offload = on(v, 1);
        if (!strcmp(line, "hud_side")) s->hud_side = choice(v, HUD_SIDE, 3);
        if (!strcmp(line, "hud_vpos")) s->hud_vpos = choice(v, HUD_VPOS, 2);
        if (!strcmp(line, "hud_size")) s->hud_size = choice(v, HUD_SIZE, 1);
        if (!strcmp(line, "tone")) s->tone = choice(v, TONE_LABEL, 0);
        if (!strcmp(line, "tone_brightness")) s->tone_brightness = number(v, -20, 20, 4);
        if (!strcmp(line, "tone_contrast")) s->tone_contrast = number(v, 50, 120, 80);
        if (!strcmp(line, "tone_shadows")) s->tone_shadows = number(v, 0, 100, 0);
        if (!strcmp(line, "tone_highlights")) s->tone_highlights = number(v, 0, 100, 0);
        if (!strcmp(line, "tone_colour")) s->tone_colour = number(v, 0, 150, 100);
        if (!strcmp(line, "sharpen")) sharpen = on(v, 0);
        if (!strcmp(line, "sharpen_strength")) strength = number(v, 0, 100, 50);
        if (!strcmp(line, "sharpen_noise")) noise = number(v, 0, 40, 12);
        if (!strcmp(line, "sharpen_scaler")) scaler = choice(v, SCALER, 0);
    }
    fclose(f);
    if (sharpen) { s->sharpen = strength; s->sharpen_core = noise; s->sharpen_scaler = scaler; }
}

void settings_apply(const analog_settings_t *s, int *despike, int *steady, int *calm, int *lowpass, int *flywheel, int *hold) {
    *despike = s->click_filter;
    *steady = s->steady_black;
    *flywheel = s->flywheel;
    __atomic_store_n(hold, s->hold_lost, __ATOMIC_RELAXED);
    __atomic_store_n(lowpass, s->channel_filter, __ATOMIC_RELAXED);
    __atomic_store_n(calm, s->temporal, __ATOMIC_RELAXED);
}
