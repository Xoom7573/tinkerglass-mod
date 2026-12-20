// SPDX-License-Identifier: AGPL-3.0-or-later
/* picture.c: a decoded field to the NV12 picture the video plane shows. The display has no
 * plane scaler (/proc/display/feature), so this is the scaler. */
#ifndef ANALOG_PICTURE_H
#define ANALOG_PICTURE_H
#include <stdint.h>
#include "fm_cvbs_demod.h"

#define FIELD_W  640
#define FIELD_H  288            /* PAL; NTSC has 240 lines */
#define PIC_W    1440           /* 4:3 on the 1920x1080 panel */
#define PIC_WIDE 1920           /* 16:9, from a camera that squeezes it into the same signal */
#define PIC_2X_W 1280           /* Native 2x: exact 2x width (640 -> 1280), 4:3 */
#define PIC_H    1080
#define PIC_2X_H 960            /* Native 2x: exact 2x NTSC height (480 -> 960), centred */

/* The setting tone, and for CVBS_TONE_CUSTOM its sliders in %. contrast: 100 shows 100 IRE as white, black stays. shadows:
 * dark parts lighter, black and white stay. highlights: how far below white the curve begins to bend towards it. */
typedef struct { int tone, brightness, contrast, shadows, highlights; } tone_t;

/* One field as the decoder drew it, before scaling. */
typedef struct {
    tone_t tone;                /* it was decoded with, so that a change never meets a field of the old one */
    int h;                      /* lines */
    int lower;                  /* its lines lie between (below) those of the other field */
    uint64_t t_us;              /* when its last samples arrived */
    uint8_t noise[FIELD_H];     /* per line, the decoder's line_noise */
    uint8_t y[FIELD_H][FIELD_W];
    uint8_t c[2][FIELD_H][FIELD_W / 2];     /* Cb, Cr */
} field_t;

/* Which field is it? The decoder measures where in a line the vertical sync began: at the start
 * of one or in its middle. One noisy measurement must not make the picture jump by a line, so
 * the pattern over the last fields decides (alternating, or always the same from cameras that
 * send no interlace). */
typedef struct { int alternating, constant; unsigned n; } parity_t;
int parity_next(parity_t *p, float vsync_line_fraction);

/* The picture's size for this run, e.g. PIC_W x PIC_H, PIC_WIDE x PIC_H, or PIC_2X_W x PIC_2X_H; before anything else here */
void picture_init(int width, int height);
/* Lines [line0, line1) of the decoder's picture (f->h is set) */
void field_lines_from_argb(field_t *f, const uint32_t *argb, int line0, int line1);

/* Less grain where the picture stands still: a line is mixed with what was shown of it one frame ago,
 * the more the more alike the two are over a few pixels. Where something moves nothing is mixed, and
 * it needs no later field, so it adds no delay.
 * Lines torn by a short burst (Wi-Fi: 5 to 15 lines) are replaced by those of one frame ago, as long as the
 * picture around them is clean and not more than HOLD_MAX times in a row: what comes in from a weak
 * transmitter is shown as it is, never held. With g_hold_lost, lines with nothing of the picture left (the signal gone) are
 * held too, however many, up to HOLD_MAX times. */
#define BURST_BEGIN 5           /* line_noise; bright spots and text stay below */
#define BURST_GOES_ON 3
#define BURST_LINES 32          /* torn lines, of the last few hundred, that are still bursts */
#define HOLD_MAX 2
#define LOST_NOISE 15           /* line_noise of a line that is noise from end to end */
typedef struct {
    int h;
    int burst, torn;                    /* the line before was torn; leaky count of them, in 1/256 */
    uint8_t held[2][FIELD_H];           /* times in a row; HOLD_MAX also while there is nothing to hold */
    uint8_t y[2][FIELD_H][FIELD_W], c[2][2][FIELD_H][FIELD_W / 2];      /* by field->lower */
} calm_t;
void field_calm(calm_t *m, field_t *f, int line0, int line1);
extern int g_calm;                      /* 0: no mixing with the frame before (the setting temporal_filter) */
extern int g_hold_lost;                 /* the setting hold_lost_lines */

/* Lines [line0, line1) with their edges made steeper, across only: each pixel moves away from the mean of the two that lie
 * two pixels to either side, most at 3 MHz. After field_calm, whose memory of the frame before must not be sharpened.
 * gain: in 1/256 of the contrast at 3 MHz, 1023 at most, 0: nothing. core: differences up to it are grain and stay, and
 * it is taken off larger ones, so that nothing jumps at the limit. */
void field_sharpen(field_t *f, int line0, int line1, int gain, int core);

/* The flight controller's OSD chip draws its text one line higher in every lower field, although the
 * field lies only half a line lower: scaled like the camera's picture, the text shakes by half a
 * line. So blocks with text in them (hard white next to black) are placed by the chip's rule.
 * Whether it applies is seen from the white pixels per line of successive fields. */
#define OSD_BLOCK 16
typedef struct { int16_t line; uint8_t w[4]; } row_tap_t;    /* the filter's top line but one, weights */
typedef struct {
    uint8_t across[3][FIELD_H * PIC_WIDE];  /* Y, Cb, Cr; a line every `width` bytes */
    uint8_t text[FIELD_H][PIC_WIDE / OSD_BLOCK];
    uint16_t white[2][FIELD_H];             /* per line: this field's and the one before */
    tone_t tone;                            /* the two below are for */
    uint8_t osd_white, osd_black;           /* the text's limits (find_text) */
    uint8_t curve[256];                     /* CVBS_TONE_CUSTOM: the decoder's Y to the picture's */
    int h, lower, osd;                      /* osd > 0: the rule applies */
    int taps_h, taps_out_h;                 /* field and picture heights the tables below are for */
    row_tap_t luma[2][PIC_H], text_taps[2][PIC_H], chroma[2][PIC_H / 2];  /* by lower */
    int16_t need[2][2][PIC_H / 2];          /* [lower][osd > 0][row / 2]: picture_ready's lowest line */
} scaler_t;                                 /* one per thread of use */
/* Before the field's first line */
void picture_begin(scaler_t *s, const field_t *f);
/* Lines [line0, line1) through the sliders' curve; nothing in the other tones. After field_calm, whose reach is for even
 * steps, and before field_sharpen, so that its noise limit is for what is seen */
void picture_curve(const scaler_t *s, field_t *f, int line0, int line1);
/* The scaler's filter: 0 as ever, 1 sharper, 2 sharpest (the setting sharpen_scaler). Between two fields, on the thread
 * that scales: it builds the tables again */
void picture_sharpness(scaler_t *s, int choice);
/* First across for the field's lines, then down for the picture's rows [row0, row1) (even numbers)
 * whose source lines (two above, two below) are done. Both can follow a field that is still
 * coming in. */
void picture_across(scaler_t *s, const field_t *f, int line0, int line1);
/* With the field's first `lines` lines there: the picture's rows before this one can be made (from: some are known to be) */
int picture_ready(const scaler_t *s, const field_t *f, int from, int lines);
void picture_down(const scaler_t *s, const field_t *f, uint8_t *y, uint8_t *uv, int stride, int row0, int row1);
#endif
