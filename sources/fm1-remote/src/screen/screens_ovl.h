/* FM1EXXL's firmware screens: the four FM-1 screens (240 x 240 colour) drawn by the plugin on a spare hardware overlay
 * plane of the Force's display, over the SCREENS page (and the selected machine's screen over the PARAMETERS page while
 * SCREEN is on). The DRM plane, the buffers and the rotation-aware marker search are XYZ's (Pseudo X/Y pad for akai mpc
 * community plugins, by L'Cronx, https://github.com/sunskiefer/Pseudo-X-Y-pad), which reuses VADER 0.5.0's overlay
 * code. No touch is read here: MPC owns the touchscreen and the skin's own buttons sit under the screens. */
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <linux/input.h>

#define OVL_TILES_W 1280
#define OVL_TILES_H 628
#define OVL_LCD 240                 /* an FM-1 screen is 240 x 240 */
#define OVL_PAGES 8                 /* 0: SCREENS (4 screens), 1-4: machine A-D's own page, 5: MIXER meters, 6: loader COVERS,
                                       7: loader LIST (nothing drawn: only the wheel tap below) */

typedef struct { uint32_t handle, pitch, fb_id; uint64_t size; uint8_t *map; } ovl_buf_t;

/* what the plugin gives the overlay: the latest picture of a machine's screen (RGB565, 240 x 240) and which machine is
 * selected. fetch() copies screen m into dst and returns its frame counter (changes when the picture changed). */
typedef struct {
    void *ctx;
    unsigned (*fetch)(void *ctx, int m, uint16_t *dst);
    int (*selected)(void *ctx);
    /* the four machines' output peaks since the last call (L, R per machine, 0..1 after level, pan, mute), for the MIXER meters */
    void (*levels)(void *ctx, float pk[8]);
    /* the loader's COVERS view: cursor() gives the highlighted entry (and the list's length in *n, its version in *ver: it
     * changes with every new listing); entry() describes entry i: kind (0 folder, 1 engine, 2 machine file, 3 setup,
     * 4 factory setup, 5 back), its cover picture's path ("" for none) and a title. 0 when i is outside the list. */
    int (*cursor)(void *ctx, int *n, unsigned *ver);
    int (*entry)(void *ctx, int i, int *kind, char *cover, int cn, char *title, int tn);
    /* the LOADER tab came on screen (1) or left it (0): MPC gives that tab the first page's Q-Links, so the plugin turns
     * Q-Link 1 into the list's up and down while it is shown */
    void (*loader_tab)(void *ctx, int on);
} ovl_source_t;

typedef struct {
    char log_path[700], dir[600];
    int started, stop, live, waited_logged;
    pthread_t thread;
    ovl_source_t src;
    /* DRM */
    int fd, crtc_index;
    uint32_t crtc_id, plane_id, format, disp_w, disp_h;
    uint64_t zpos_max;
    int has_zpos;
    ovl_buf_t buf[2];
    int back, fb_slot;
    int box_found, box_logged, box_x, box_y, on_screen, fmt_unknown, fb_logged, fb_err_logged, no_vblank;
    double ms_avg;
    /* the overlay's box on the page that is shown (page pixels) */
    int pad_x, pad_y, bw, bh;
    /* the boxes per page (screens.txt): page 0 the 4-screen strip, pages 1-4 the single screen, page 5 the meters */
    int box[OVL_PAGES][4];
    int gap;                        /* pixels between the 4 screens */
    int meter_w;                    /* MIXER: one meter's width; the four sit evenly across box[2] */
    float meter_v[8];               /* MIXER: what the meters show (0..1, falling back slowly) */
    float cov_pos;                  /* COVERS: where the flow is drawn (eases to the highlighted entry) */
    unsigned cov_ver;
    int page;                       /* which page's markers were found */
    int ld_tab;                     /* the LOADER tab's own marker (top right) is on screen */
    unsigned ql_turns;              /* the plugin counts Q-Link 1's turns on the LOADER tab (any thread) */
    unsigned ql_seen;
    double ql_at;                   /* when the overlay last saw that count change (ms, monotonic) */
    uint32_t primary;               /* MPC's primary plane on our CRTC */
    int frame_mode;                 /* 1: the screens are painted into MPC's own picture (frame_hook.c), no plane */
    int scroll[4];                  /* the loader's scroll bar (screens.txt "scroll"), page pixels */
    int have_page, rot, lw, lh, pw, ph, bufd, pl_x, pl_y;
    unsigned fb_w, fb_h, geom;
} overlay_t;

void screens_start(overlay_t *o, const char *data_dir, ovl_source_t src);
void screens_stop(overlay_t *o);
/* offline check: the picture the overlay would draw for page p (bw x bh x 4 bytes, B G R A), 0 on success */
int screens_render_test(overlay_t *o, int page, uint8_t *out);
