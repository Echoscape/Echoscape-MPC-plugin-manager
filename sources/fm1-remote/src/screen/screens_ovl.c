/* FM1EXXL's screens overlay (L'Cronx). The first part of this file is XYZ's overlay code, reused as is ("Pseudo X/Y pad for
 * akai mpc community plugins, by L'Cronx", https://github.com/sunskiefer/Pseudo-X-Y-pad, MIT with credit; it in turn reuses
 * VADER 0.5.0's src/overlay.c): the log, MPC's DRM handle, a spare overlay plane and its buffers, reading the display's
 * picture to find the skin's marker pixels, and the rotation-aware page search. New here: two marker sets (two pages),
 * drawing the four FM-1 screens (RGB565 240 x 240) scaled into the boxes of screens.txt. No touch is read or written.
 * Log: "<plugin folder>/fm1exxl/screens.log". "<plugin folder>/fm1exxl/screens.off" switches the overlay off. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>
#include <linux/input.h>
#include "screens_ovl.h"
#include "frame_hook.h"
#include "font5x7.h"
/* covers: PNG or JPEG pictures, read by stb_image (Sean Barrett, public domain / MIT, third_party/stb) */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 4096
#include "../../third_party/stb/stb_image.h"

/* ---- from VADER (src/overlay.c 0.5.0), with the buffer size taken from the overlay (o->bw, o->bh) instead of constants ---- */
/* ------------------------------------------------------------------------------------------------ the log */
static void logf_(overlay_t *o, const char *fmt, ...) {
    if (!o->log_path[0]) return;
    FILE *f = fopen(o->log_path, "a");
    if (!f) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    fprintf(f, "[%6ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* ------------------------------------------------------------------------------------------------ DRM */
static int xioctl(int fd, unsigned long req, void *arg) {
    int r;
    do r = ioctl(fd, req, arg); while (r < 0 && (errno == EINTR || errno == EAGAIN));
    return r;
}

/* the DRM cards this process has open (MPC's own handles): up to 8 candidates; the one that lets us set a plane is
 * MPC's master handle */
static int find_card_fds(overlay_t *o, int *fds, int max) {
    DIR *d = opendir("/proc/self/fd");
    if (!d) { logf_(o, "no /proc/self/fd: %s", strerror(errno)); return 0; }
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d)) && n < max) {
        char link[64], target[256];
        int fd = atoi(e->d_name);
        if (fd < 3) continue;
        snprintf(link, sizeof link, "/proc/self/fd/%s", e->d_name);
        ssize_t ln = readlink(link, target, sizeof target - 1);   /* XYZ: was "n", which shadowed the card counter below (VADER's overlay.c has the same slip) */
        if (ln <= 0) continue;
        target[ln] = 0;
        if (strncmp(target, "/dev/dri/card", 13)) continue;
        struct drm_mode_card_res r;
        memset(&r, 0, sizeof r);
        if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &r)) { logf_(o, "fd %d %s: GETRESOURCES: %s", fd, target, strerror(errno)); continue; }
        logf_(o, "fd %d is %s: %u crtcs, %u connectors, %u fbs", fd, target, r.count_crtcs, r.count_connectors, r.count_fbs);
        fds[n++] = fd;
    }
    closedir(d);
    return n;
}

static int get_prop_u64(int fd, uint32_t obj, uint32_t type, const char *name, uint64_t *val, uint32_t *prop_id,
                        uint64_t *vmin, uint64_t *vmax) {
    struct drm_mode_obj_get_properties gp;
    memset(&gp, 0, sizeof gp);
    gp.obj_id = obj;
    gp.obj_type = type;
    if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return -1;
    uint32_t n = gp.count_props;
    if (!n || n > 64) return -1;
    uint32_t ids[64];
    uint64_t vals[64];
    gp.props_ptr = (uintptr_t)ids;
    gp.prop_values_ptr = (uintptr_t)vals;
    gp.count_props = n;
    if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return -1;
    for (uint32_t i = 0; i < n && i < gp.count_props; i++) {
        struct drm_mode_get_property p;
        memset(&p, 0, sizeof p);
        p.prop_id = ids[i];
        if (xioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p)) continue;
        if (strcmp(p.name, name)) continue;
        if (val) *val = vals[i];
        if (prop_id) *prop_id = ids[i];
        if ((vmin || vmax) && p.count_values >= 2 && (p.flags & DRM_MODE_PROP_RANGE)) {
            uint64_t range[2];
            p.values_ptr = (uintptr_t)range;
            p.count_values = 2;
            p.count_enum_blobs = 0;
            if (!xioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p)) { if (vmin) *vmin = range[0]; if (vmax) *vmax = range[1]; }
        }
        return (int)(p.flags & DRM_MODE_PROP_IMMUTABLE ? 2 : 1);
    }
    return 0;
}

static void log_props(overlay_t *o, int fd, uint32_t obj, uint32_t type, const char *what) {
    struct drm_mode_obj_get_properties gp;
    memset(&gp, 0, sizeof gp);
    gp.obj_id = obj;
    gp.obj_type = type;
    if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return;
    uint32_t n = gp.count_props;
    if (!n || n > 64) return;
    uint32_t ids[64];
    uint64_t vals[64];
    gp.props_ptr = (uintptr_t)ids;
    gp.prop_values_ptr = (uintptr_t)vals;
    gp.count_props = n;
    if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return;
    char line[512];
    int ln = snprintf(line, sizeof line, "  %s %u props:", what, obj);
    for (uint32_t i = 0; i < n && i < gp.count_props && ln < 480; i++) {
        struct drm_mode_get_property p;
        memset(&p, 0, sizeof p);
        p.prop_id = ids[i];
        if (xioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p)) continue;
        ln += snprintf(line + ln, sizeof line - (size_t)ln, " %s=%llu%s", p.name, (unsigned long long)vals[i],
                       (p.flags & DRM_MODE_PROP_IMMUTABLE) ? "(ro)" : "");
    }
    logf_(o, "%s", line);
}

static int create_buffer(overlay_t *o, ovl_buf_t *b) {
    struct drm_mode_create_dumb cd;
    memset(&cd, 0, sizeof cd);
    cd.width = o->bufd;
    cd.height = o->bufd;
    cd.bpp = 32;
    if (xioctl(o->fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd)) { logf_(o, "CREATE_DUMB: %s", strerror(errno)); return -1; }
    b->handle = cd.handle;
    b->pitch = cd.pitch;
    b->size = cd.size;
    struct drm_mode_fb_cmd2 fb;
    memset(&fb, 0, sizeof fb);
    fb.width = o->bufd;
    fb.height = o->bufd;
    fb.pixel_format = o->format;
    fb.handles[0] = cd.handle;
    fb.pitches[0] = cd.pitch;
    if (xioctl(o->fd, DRM_IOCTL_MODE_ADDFB2, &fb)) { logf_(o, "ADDFB2 (%.4s): %s", (char *)&o->format, strerror(errno)); return -1; }
    b->fb_id = fb.fb_id;
    struct drm_mode_map_dumb md;
    memset(&md, 0, sizeof md);
    md.handle = cd.handle;
    if (xioctl(o->fd, DRM_IOCTL_MODE_MAP_DUMB, &md)) { logf_(o, "MAP_DUMB: %s", strerror(errno)); return -1; }
    b->map = (uint8_t *)mmap(NULL, cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, o->fd, (off_t)md.offset);
    if (b->map == MAP_FAILED) { b->map = NULL; logf_(o, "mmap dumb: %s", strerror(errno)); return -1; }
    memset(b->map, 0, cd.size);
    logf_(o, "buffer: handle %u fb %u pitch %u size %llu", b->handle, b->fb_id, b->pitch, (unsigned long long)b->size);
    return 0;
}

static void destroy_buffer(overlay_t *o, ovl_buf_t *b) {
    if (b->map) munmap(b->map, b->size);
    if (b->fb_id) { uint32_t id = b->fb_id; xioctl(o->fd, DRM_IOCTL_MODE_RMFB, &id); }
    if (b->handle) { struct drm_mode_destroy_dumb dd = {.handle = b->handle}; xioctl(o->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd); }
    memset(b, 0, sizeof *b);
}

static int set_plane(overlay_t *o, uint32_t fb_id, int x, int y) {
    struct drm_mode_set_plane sp;
    memset(&sp, 0, sizeof sp);
    sp.plane_id = o->plane_id;
    sp.crtc_id = o->crtc_id;
    sp.fb_id = fb_id;
    if (fb_id) {
        sp.crtc_x = x;
        sp.crtc_y = y;
        sp.crtc_w = o->pw;
        sp.crtc_h = o->ph;
        sp.src_x = 0;
        sp.src_y = 0;
        sp.src_w = o->pw << 16;
        sp.src_h = o->ph << 16;
    }
    return xioctl(o->fd, DRM_IOCTL_MODE_SETPLANE, &sp);
}

/* MPC (atomic commits on newer MPC OS / Gen2) can take the plane back or push it under its own picture. 1: the plane still
 * shows our buffer at the top; 0: it was taken (then it is set again by the caller) */
static int plane_still_ours(overlay_t *o, uint32_t fb_id) {
    struct drm_mode_get_plane gp;
    memset(&gp, 0, sizeof gp);
    gp.plane_id = o->plane_id;
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETPLANE, &gp)) return 1;   /* can't tell: leave it */
    int ok = gp.fb_id == fb_id && gp.crtc_id == o->crtc_id;
    if (o->has_zpos && o->zpos_max) {
        uint64_t z = 0;
        uint32_t pid = 0;
        if (get_prop_u64(o->fd, o->plane_id, DRM_MODE_OBJECT_PLANE, "zpos", &z, &pid, NULL, NULL) == 1 && z != o->zpos_max) {
            struct drm_mode_obj_set_property sp = {.value = o->zpos_max, .prop_id = pid, .obj_id = o->plane_id, .obj_type = DRM_MODE_OBJECT_PLANE};
            xioctl(o->fd, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &sp);
            ok = 0;
        }
    }
    return ok;
}

/* the display: MPC's CRTC and a spare plane on it that takes ARGB. 0: ready. */
static int drm_setup_fd(overlay_t *o);
static int drm_setup(overlay_t *o) {
    int fds[8], n = find_card_fds(o, fds, 8);
    if (!n) { logf_(o, "no DRM card among this process's files"); return -1; }
    for (int i = 0; i < n; i++) {
        o->fd = fds[i];
        logf_(o, "trying fd %d", o->fd);
        if (drm_setup_fd(o) == 0) {
            /* can we set a plane on it? (only the display's master can: a disable of our unused plane is harmless) */
            if (set_plane(o, 0, 0, 0) == 0) return 0;
            logf_(o, "fd %d: SETPLANE: %s (not the master handle?)", o->fd, strerror(errno));
        }
        for (int k = 0; k < 2; k++) destroy_buffer(o, &o->buf[k]);
    }
    o->fd = -1;
    return -1;
}
static int drm_setup_fd(overlay_t *o) {
    uint64_t cap = 1;
    struct drm_set_client_cap cc = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = cap};
    if (xioctl(o->fd, DRM_IOCTL_SET_CLIENT_CAP, &cc)) logf_(o, "universal planes: %s", strerror(errno));
    /* the active CRTC */
    struct drm_mode_card_res r;
    memset(&r, 0, sizeof r);
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETRESOURCES, &r)) { logf_(o, "GETRESOURCES: %s", strerror(errno)); return -1; }
    uint32_t crtcs[16], ncrtc = r.count_crtcs > 16 ? 16 : r.count_crtcs;
    memset(&r, 0, sizeof r);
    r.crtc_id_ptr = (uintptr_t)crtcs;
    r.count_crtcs = ncrtc;
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETRESOURCES, &r)) { logf_(o, "GETRESOURCES 2: %s", strerror(errno)); return -1; }
    o->crtc_id = 0;
    for (uint32_t i = 0; i < ncrtc; i++) {
        struct drm_mode_crtc c;
        memset(&c, 0, sizeof c);
        c.crtc_id = crtcs[i];
        if (xioctl(o->fd, DRM_IOCTL_MODE_GETCRTC, &c)) continue;
        logf_(o, "crtc %u: fb %u, %ux%u at %u,%u, mode %s %ux%u", c.crtc_id, c.fb_id, c.mode.hdisplay, c.mode.vdisplay, c.x, c.y,
              c.mode.name, c.mode.hdisplay, c.mode.vdisplay);
        if (c.fb_id && !o->crtc_id) { o->crtc_id = c.crtc_id; o->crtc_index = (int)i; o->disp_w = c.mode.hdisplay; o->disp_h = c.mode.vdisplay; }
    }
    if (!o->crtc_id) { logf_(o, "no active crtc"); return -1; }
    /* the planes */
    struct drm_mode_get_plane_res pr;
    memset(&pr, 0, sizeof pr);
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) { logf_(o, "GETPLANERESOURCES: %s", strerror(errno)); return -1; }
    uint32_t planes[32], np = pr.count_planes > 32 ? 32 : pr.count_planes;
    pr.plane_id_ptr = (uintptr_t)planes;
    pr.count_planes = np;
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) { logf_(o, "GETPLANERESOURCES 2: %s", strerror(errno)); return -1; }
    logf_(o, "%u planes", np);
    o->plane_id = 0;
    int best_rank = -1;
    for (uint32_t i = 0; i < np; i++) {
        struct drm_mode_get_plane gp;
        memset(&gp, 0, sizeof gp);
        gp.plane_id = planes[i];
        uint32_t fmts[64];
        gp.format_type_ptr = (uintptr_t)fmts;
        gp.count_format_types = 64;
        if (xioctl(o->fd, DRM_IOCTL_MODE_GETPLANE, &gp)) { logf_(o, "plane %u: GETPLANE: %s", planes[i], strerror(errno)); continue; }
        uint64_t type = 99, zpos = 0, zmin = 0, zmax = 0;
        get_prop_u64(o->fd, planes[i], DRM_MODE_OBJECT_PLANE, "type", &type, NULL, NULL, NULL);
        int hasz = get_prop_u64(o->fd, planes[i], DRM_MODE_OBJECT_PLANE, "zpos", &zpos, NULL, &zmin, &zmax);
        int ar24 = 0, xr24 = 0;
        char fl[256];
        int fn = 0;
        for (uint32_t k = 0; k < gp.count_format_types && k < 64; k++) {
            if (fmts[k] == DRM_FORMAT_ARGB8888) ar24 = 1;
            if (fmts[k] == DRM_FORMAT_XRGB8888) xr24 = 1;
            if (fn < 240) fn += snprintf(fl + fn, sizeof fl - (size_t)fn, " %.4s", (char *)&fmts[k]);
        }
        logf_(o, "plane %u: type %s, crtcs 0x%x, in use: crtc %u fb %u, zpos %llu [%llu..%llu]%s, formats:%s",
              planes[i], type == 1 ? "primary" : type == 2 ? "cursor" : type == 0 ? "overlay" : "?", gp.possible_crtcs,
              gp.crtc_id, gp.fb_id, (unsigned long long)zpos, (unsigned long long)zmin, (unsigned long long)zmax,
              hasz == 2 ? "(ro)" : hasz == 1 ? "" : "(none)", fl);
        log_props(o, o->fd, planes[i], DRM_MODE_OBJECT_PLANE, "plane");
        if (type == 1 && gp.crtc_id == o->crtc_id) o->primary = planes[i];   /* MPC's picture */
        if (!(gp.possible_crtcs & (1u << o->crtc_index))) continue;
        if (gp.fb_id) continue;              /* MPC's own */
        if (type == 1) continue;             /* a primary plane */
        if (!ar24 && !xr24) continue;
        int rank = (type == 0 ? 2 : 1) + (ar24 ? 4 : 0);
        if (rank > best_rank) { best_rank = rank; o->plane_id = planes[i]; o->format = ar24 ? DRM_FORMAT_ARGB8888 : DRM_FORMAT_XRGB8888; o->zpos_max = zmax; o->has_zpos = hasz == 1; }
    }
    if (!o->plane_id) { logf_(o, "no spare plane on crtc %u takes ARGB/XRGB", o->crtc_id); return -1; }
    logf_(o, "using plane %u (%.4s) on crtc %u", o->plane_id, (char *)&o->format, o->crtc_id);
    if (o->has_zpos && o->zpos_max) {
        uint32_t pid = 0;
        get_prop_u64(o->fd, o->plane_id, DRM_MODE_OBJECT_PLANE, "zpos", NULL, &pid, NULL, NULL);
        struct drm_mode_obj_set_property sp = {.value = o->zpos_max, .prop_id = pid, .obj_id = o->plane_id, .obj_type = DRM_MODE_OBJECT_PLANE};
        if (xioctl(o->fd, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &sp)) logf_(o, "zpos %llu: %s", (unsigned long long)o->zpos_max, strerror(errno));
        else logf_(o, "zpos set to %llu", (unsigned long long)o->zpos_max);
    }
    if (create_buffer(o, &o->buf[0])) return -1;
    return 0;
}

/* ------------------------------------------------------------------------------------------------ where the box is */
/* MPC's picture, read back from the display (read-only), to find the skin's marker pixels. Mapped for one look and
 * released at once: a mapping kept would pin MPC's buffer, and MPC needs its buffers back when it rebuilds a page
 * (0.5.1 froze the display on leaving the MAIN page). */
typedef struct { uint32_t fb_id; uint8_t *map; uint8_t *base; size_t len; uint32_t pitch, w, h, fmt; } fbmap_t;

static int scanout_open(overlay_t *o, fbmap_t *m) {
    memset(m, 0, sizeof *m);
    struct drm_mode_crtc c;
    memset(&c, 0, sizeof c);
    c.crtc_id = o->crtc_id;
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETCRTC, &c) || !c.fb_id) return -1;
    struct drm_mode_fb_cmd2 f;
    memset(&f, 0, sizeof f);
    f.fb_id = c.fb_id;
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETFB2, &f)) {
        /* an older kernel: the legacy GETFB (a handle, the pitch, bpp and depth; the format follows) */
        struct drm_mode_fb_cmd f1;
        memset(&f1, 0, sizeof f1);
        f1.fb_id = c.fb_id;
        if (xioctl(o->fd, DRM_IOCTL_MODE_GETFB, &f1)) { if (!o->fb_err_logged++) logf_(o, "GETFB2 and GETFB %u: %s", c.fb_id, strerror(errno)); return -1; }
        memset(&f, 0, sizeof f);
        f.fb_id = f1.fb_id;
        f.width = f1.width;
        f.height = f1.height;
        f.pitches[0] = f1.pitch;
        f.handles[0] = f1.handle;
        f.pixel_format = f1.bpp == 32 ? DRM_FORMAT_XRGB8888 : f1.bpp == 24 ? DRM_FORMAT_RGB888 : f1.bpp == 16 ? DRM_FORMAT_RGB565 : 0;
    }
    if (!f.handles[0]) { if (!o->fb_err_logged++) logf_(o, "GETFB %u: no handle (not the master handle, and not root?)", c.fb_id); return -1; }
    struct drm_prime_handle p = {.handle = f.handles[0], .flags = DRM_CLOEXEC};
    int rc = xioctl(o->fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &p);
    struct drm_gem_close gc = {.handle = f.handles[0]};
    xioctl(o->fd, DRM_IOCTL_GEM_CLOSE, &gc);   /* GETFB gave us a handle of our own: drop it at once */
    if (rc) { if (!o->fb_err_logged++) logf_(o, "PRIME export of fb %u: %s", c.fb_id, strerror(errno)); return -1; }
    size_t len = (size_t)f.pitches[0] * f.height + f.offsets[0];
    uint8_t *mm = (uint8_t *)mmap(NULL, len, PROT_READ, MAP_SHARED, p.fd, 0);
    close(p.fd);
    if (mm == MAP_FAILED) { if (!o->fb_err_logged++) logf_(o, "mmap of fb %u: %s", c.fb_id, strerror(errno)); return -1; }
    m->fb_id = c.fb_id;
    m->base = mm;
    m->map = mm + f.offsets[0];
    m->len = len;
    m->pitch = f.pitches[0];
    m->w = f.width;
    m->h = f.height;
    m->fmt = f.pixel_format;
    if (!o->fb_logged) { o->fb_logged = 1; logf_(o, "MPC's picture: fb %u, %ux%u %.4s, pitch %u", c.fb_id, f.width, f.height, (char *)&f.pixel_format, f.pitches[0]); }
    return 0;
}

static void scanout_close(fbmap_t *m) {
    if (m->base) munmap(m->base, m->len);
    memset(m, 0, sizeof *m);
}

/* the markers (tools/vader_skin.py glass()): 2 x 2 pixels at the tiles' top-left and bottom-right, in these colours */
static const uint8_t MARK_TL[4][3] = {{23, 7, 91}, {91, 7, 23}, {7, 91, 23}, {23, 91, 7}};
static const uint8_t MARK_BR[4][3] = {{91, 23, 7}, {7, 23, 91}, {61, 7, 61}, {7, 61, 61}};

static inline int px_rgb(const fbmap_t *m, int x, int y, uint8_t *rgb) {
    if (x < 0 || y < 0 || x >= (int)m->w || y >= (int)m->h) return 0;
    const uint8_t *p = m->map + (size_t)y * m->pitch;
    switch (m->fmt) {
    case DRM_FORMAT_XRGB8888: case DRM_FORMAT_ARGB8888: p += x * 4; rgb[0] = p[2]; rgb[1] = p[1]; rgb[2] = p[0]; return 1;
    case DRM_FORMAT_XBGR8888: case DRM_FORMAT_ABGR8888: p += x * 4; rgb[0] = p[0]; rgb[1] = p[1]; rgb[2] = p[2]; return 1;
    case DRM_FORMAT_RGB888: p += x * 3; rgb[0] = p[2]; rgb[1] = p[1]; rgb[2] = p[0]; return 1;
    case DRM_FORMAT_BGR888: p += x * 3; rgb[0] = p[0]; rgb[1] = p[1]; rgb[2] = p[2]; return 1;
    case DRM_FORMAT_RGB565: { p += x * 2; uint16_t v = (uint16_t)(p[0] | p[1] << 8); rgb[0] = (uint8_t)((v >> 11) << 3); rgb[1] = (uint8_t)(((v >> 5) & 63) << 2); rgb[2] = (uint8_t)((v & 31) << 3); return 1; }
    default: return 0;
    }
}
static inline int near_(const uint8_t *a, const uint8_t *b) {
    return abs(a[0] - b[0]) <= 8 && abs(a[1] - b[1]) <= 8 && abs(a[2] - b[2]) <= 8;
}

/* ================================================================================================ new in FM1EXXL */
/* page 1 (PARAMETERS with SCREEN on) has its own top-left marker colours; both pages share the bottom-right block */
/* the machine pages A-D: one marker set each (pages 1-4); each draws its own machine's screen */
static const uint8_t MARK_ZOOM[4][4][3] = {
    {{91, 61, 7}, {7, 61, 91}, {61, 91, 7}, {91, 7, 61}},
    {{91, 61, 23}, {23, 61, 91}, {61, 91, 23}, {91, 23, 91}},
    {{91, 91, 7}, {7, 91, 61}, {61, 7, 91}, {7, 7, 91}},
    {{23, 91, 91}, {91, 91, 23}, {23, 23, 91}, {61, 61, 7}}};
/* page 5: MIXER, where the overlay draws the four machines' meters */
static const uint8_t MARK_TL3[4][3] = {{61, 23, 91}, {23, 61, 7}, {91, 23, 61}, {7, 91, 91}};
/* page 6: a loader in COVERS view (any page), where the overlay draws the covers */
static const uint8_t MARK_COV[4][3] = {{7, 23, 61}, {61, 91, 91}, {91, 61, 61}, {23, 7, 23}};
static const uint8_t MARK_TAB[4][3] = {{23, 61, 91}, {91, 23, 23}, {61, 91, 61}, {7, 7, 61}};
static const uint8_t MARK_LDL[4][3] = {{61, 7, 23}, {23, 91, 61}, {7, 61, 23}, {91, 91, 61}};

static inline int clampi_(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

/* the boxes, in page pixels (1280 x 628), from <dir>/user/screens.txt (yours, kept by updates) or <dir>/screens.txt:  "screens x y w h", "gap g", "zoom x y w h".
 * Defaults: the four screens in a row as on the SCREENS page, the single screen over the PARAMETERS buttons. */
static void load_layout(overlay_t *o) {
    int d0[4] = {25, 150, 1239, 300}, d1[4] = {580, 148, 278, 278}, d2[4] = {184, 212, 960, 300}, d3[4] = {30, 84, 300, 532};
    memcpy(o->box[0], d0, sizeof d0);
    for (int p = 1; p <= 4; p++) memcpy(o->box[p], d1, sizeof d1);
    memcpy(o->box[5], d2, sizeof d2);
    memcpy(o->box[6], d3, sizeof d3);
    memcpy(o->box[7], d3, sizeof d3);   /* LIST: no plane is shown; the box only keeps the page code the same */
    o->scroll[0] = 670; o->scroll[1] = 84; o->scroll[2] = 30; o->scroll[3] = 532;
    o->gap = 13;
    o->meter_w = 30;
    char path[800];
    snprintf(path, sizeof path, "%s/user/screens.txt", o->dir);   /* your own (kept across updates) */
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(path, sizeof path, "%s/screens.txt", o->dir); f = fopen(path, "r"); }
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            int x, y, w, h, g;
            if (line[0] == '#') continue;
            if (sscanf(line, " screens %d %d %d %d", &x, &y, &w, &h) == 4) { o->box[0][0] = x; o->box[0][1] = y; o->box[0][2] = w; o->box[0][3] = h; }
            else if (sscanf(line, " zoom %d %d %d %d", &x, &y, &w, &h) == 4) { for (int p = 1; p <= 4; p++) { o->box[p][0] = x; o->box[p][1] = y; o->box[p][2] = w; o->box[p][3] = h; } }
            else if (sscanf(line, " meters %d %d %d %d", &x, &y, &w, &h) == 4) { o->box[5][0] = x; o->box[5][1] = y; o->box[5][2] = w; o->box[5][3] = h; }
            else if (sscanf(line, " covers %d %d %d %d", &x, &y, &w, &h) == 4) { o->box[6][0] = x; o->box[6][1] = y; o->box[6][2] = w; o->box[6][3] = h; }
            else if (sscanf(line, " scroll %d %d %d %d", &x, &y, &w, &h) == 4) { o->scroll[0] = x; o->scroll[1] = y; o->scroll[2] = w; o->scroll[3] = h; }
            else if (sscanf(line, " meter_w %d", &g) == 1) o->meter_w = clampi_(g, 8, 200);
            else if (sscanf(line, " gap %d", &g) == 1) o->gap = clampi_(g, 0, 200);
        }
        fclose(f);
    }
    o->bufd = 0;
    for (int p = 0; p < OVL_PAGES; p++) {
        int *b = o->box[p];
        b[2] = clampi_(b[2], 64, OVL_TILES_W); b[3] = clampi_(b[3], 64, OVL_TILES_H);
        b[0] = clampi_(b[0], 0, OVL_TILES_W - b[2]); b[1] = clampi_(b[1], 0, OVL_TILES_H - b[3]);
        if (b[2] > o->bufd) o->bufd = b[2];
        if (b[3] > o->bufd) o->bufd = b[3];
        if ((p >= 2 && p <= 4) || p == 7) continue;
        logf_(o, "%s box: %d,%d %dx%d (page pixels)%s", p == 6 ? "covers" : p == 5 ? "meters" : p ? "single screen" : "four screens", b[0], b[1], b[2], b[3], f ? "" : " (default; screens.txt not found)");
    }
}

static void use_page(overlay_t *o, int p) {
    o->page = p;
    o->pad_x = o->box[p][0]; o->pad_y = o->box[p][1]; o->bw = o->box[p][2]; o->bh = o->box[p][3];
}

#define PAGE_W OVL_TILES_W
#define PAGE_H OVL_TILES_H

static inline void ui_to_fb(int rot, int lw, int lh, int u, int v, int *x, int *y) {
    switch (rot) {
    case 0: *x = u; *y = v; break;
    case 1: *x = lh - 1 - v; *y = u; break;
    case 2: *x = lw - 1 - u; *y = lh - 1 - v; break;
    default: *x = v; *y = lw - 1 - u; break;
    }
}

static int marker_rot(const fbmap_t *m, int rot, int lw, int lh, int u, int v, const uint8_t mk[4][3]) {
    for (int k = 0; k < 4; k++) {
        int x, y;
        uint8_t c[3];
        ui_to_fb(rot, lw, lh, u + (k & 1), v + (k >> 1), &x, &y);
        if (!px_rgb(m, x, y, c) || !near_(c, mk[k])) return 0;
    }
    return 1;
}
/* which of our pages is at (ox, oy): 0 or 1, -1 for none */
static int page_here(const fbmap_t *m, int rot, int lw, int lh, int ox, int oy) {
    if (!marker_rot(m, rot, lw, lh, ox + PAGE_W - 2, oy + PAGE_H - 2, MARK_BR)) return -1;
    if (marker_rot(m, rot, lw, lh, ox, oy, MARK_TL)) return 0;
    for (int k = 0; k < 4; k++) if (marker_rot(m, rot, lw, lh, ox, oy, MARK_ZOOM[k])) return 1 + k;
    if (marker_rot(m, rot, lw, lh, ox, oy, MARK_TL3)) return 5;
    if (marker_rot(m, rot, lw, lh, ox, oy, MARK_COV)) return 6;
    if (marker_rot(m, rot, lw, lh, ox, oy, MARK_LDL)) return 7;
    return -1;
}
/* at the known place (page already found once): MPC's Q-Link panel can slide over one side of the page while a Q-Link is
 * touched (MPC 3: from the left, over the top-left marker). Either corner still there means the page is still up: the top-left
 * one also says which page, the bottom-right one alone keeps the page already known. Both gone: the page has changed. */
static int page_known(const fbmap_t *m, const overlay_t *o) {
    int p = page_here(m, o->rot, o->lw, o->lh, o->box_x, o->box_y);
    if (p >= 0) return p;
    int ox = o->box_x, oy = o->box_y;
    if (marker_rot(m, o->rot, o->lw, o->lh, ox, oy, MARK_TL)) return 0;
    for (int k = 0; k < 4; k++) if (marker_rot(m, o->rot, o->lw, o->lh, ox, oy, MARK_ZOOM[k])) return 1 + k;
    if (marker_rot(m, o->rot, o->lw, o->lh, ox, oy, MARK_TL3)) return 5;
    if (marker_rot(m, o->rot, o->lw, o->lh, ox, oy, MARK_COV)) return 6;
    if (marker_rot(m, o->rot, o->lw, o->lh, ox, oy, MARK_LDL)) return 7;
    if (marker_rot(m, o->rot, o->lw, o->lh, ox + PAGE_W - 2, oy + PAGE_H - 2, MARK_BR)) return o->page;
    return -1;
}
static int find_page(const fbmap_t *m, int *rot, int *lw, int *lh, int *ox, int *oy, int *pg) {
    for (int r = 0; r < 4; r++) {
        int LW = (r & 1) ? (int)m->h : (int)m->w, LH = (r & 1) ? (int)m->w : (int)m->h;
        if (LW < PAGE_W - 4 || LH < PAGE_H - 4) continue;
        for (int y0 = -2; y0 <= LH - PAGE_H + 2; y0++)
            for (int x0 = -2; x0 <= LW - PAGE_W + 2; x0++) {
                int p = page_here(m, r, LW, LH, x0, y0);
                if (p >= 0) { *rot = r; *lw = LW; *lh = LH; *ox = x0; *oy = y0; *pg = p; return 1; }
            }
    }
    return 0;
}

static int compute_plane(overlay_t *o) {
    int u0 = o->box_x + o->pad_x, v0 = o->box_y + o->pad_y;
    int xa, ya, xb, yb;
    ui_to_fb(o->rot, o->lw, o->lh, u0, v0, &xa, &ya);
    ui_to_fb(o->rot, o->lw, o->lh, u0 + o->bw - 1, v0 + o->bh - 1, &xb, &yb);
    o->pl_x = xa < xb ? xa : xb;
    o->pl_y = ya < yb ? ya : yb;
    o->pw = abs(xa - xb) + 1;
    o->ph = abs(ya - yb) + 1;
    if ((long)o->pw * o->ph != (long)o->bw * o->bh || o->pw > o->bufd || o->ph > o->bufd || o->pl_x < 0 || o->pl_y < 0 ||
        o->pl_x + o->pw > (int)o->fb_w || o->pl_y + o->ph > (int)o->fb_h) {
        logf_(o, "the screens do not fit on the display: plane %d,%d %dx%d on %ux%u", o->pl_x, o->pl_y, o->pw, o->ph, o->fb_w, o->fb_h);
        return -1;
    }
    o->geom++;
    return 0;
}

/* 1: one of our pages is on screen (o->page says which); 0: not. full: search the whole picture when it isn't where it was */
static int ql_recent(overlay_t *o) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const double now = ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
    const unsigned n = __atomic_load_n(&o->ql_turns, __ATOMIC_RELAXED);
    if (n != o->ql_seen) { o->ql_seen = n; o->ql_at = now; }
    return o->ql_at > 0 && now - o->ql_at < 2000;
}
static int loader_tab_here(const fbmap_t *m, overlay_t *o, int on) {
    int tab = on && o->page >= 6 && marker_rot(m, o->rot, o->lw, o->lh, o->box_x + PAGE_W - 2, o->box_y, MARK_TAB);
    /* a Q-Link panel over the top-right corner hides the LOADER tab's marker: while Q-Link 1 is being turned (and 2 s after)
     * it stays the list's scroll, so it never turns into A LEVEL in the middle of a scroll */
    if (!tab && on && o->ld_tab && o->page >= 6 && ql_recent(o)) tab = 1;
    return tab;
}
static int locate(overlay_t *o, int full) {
    fbmap_t m;
    if (scanout_open(o, &m)) { o->fmt_unknown = o->fb_err_logged > 0; return 0; }
    o->fmt_unknown = 0;
    o->fb_w = m.w; o->fb_h = m.h;
    int on = 0;
    if (o->have_page) {
        int p = page_known(&m, o);
        if (p >= 0) {
            on = 1;
            if (p != o->page) { use_page(o, p); if (compute_plane(o)) on = 0; }
        }
    }
    if (!on && full) {
        int r, lw, lh, ox, oy, pg;
        if (find_page(&m, &r, &lw, &lh, &ox, &oy, &pg)) {
            int moved = !o->have_page || r != o->rot || lw != o->lw || ox != o->box_x || oy != o->box_y;
            o->rot = r; o->lw = lw; o->lh = lh; o->box_x = ox; o->box_y = oy;
            use_page(o, pg);
            if (compute_plane(o) == 0) {
                o->have_page = 1; on = 1;
                if (moved) logf_(o, "FM1EXXL's page found: display %ux%u %.4s, MPC's %dx%d screen turned %s, page at %d,%d on it",
                                 m.w, m.h, (char *)&m.fmt, lw, lh, r == 0 ? "not at all" : r == 1 ? "90 degrees clockwise" : r == 2 ? "180 degrees" : "90 degrees anticlockwise", ox, oy);
            } else o->have_page = 0;
        }
    }
    o->ld_tab = loader_tab_here(&m, o, on);
    scanout_close(&m);
    return on;
}

/* ---- drawing: each screen scaled (nearest pixel) from 240 x 240 RGB565 into its square, B G R A bytes, the rest clear */
static uint16_t g_lcd[4][OVL_LCD * OVL_LCD];
static unsigned g_seen[4];

static void draw_screen_wh(uint32_t *out, int stride, int x0, int y0, int sw, int sh, const uint16_t *lcd) {
    for (int y = 0; y < sh; y++) {
        const uint16_t *row = lcd + (size_t)(y * OVL_LCD / sh) * OVL_LCD;
        uint32_t *d = out + (size_t)(y0 + y) * stride + x0;
        for (int x = 0; x < sw; x++) {
            uint16_t v = row[x * OVL_LCD / sw];
            uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
            d[x] = 0xff000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
        }
    }
}
static void draw_screen(uint32_t *out, int stride, int x0, int y0, int s, const uint16_t *lcd) { draw_screen_wh(out, stride, x0, y0, s, s, lcd); }

/* the page's picture (bw x bh): page 0 the four screens side by side (or 2 x 2 when the box is near square), page 1 the
 * selected machine's screen. Returns 1 when something changed since the last call. */
/* MIXER: four stereo meters (two bars each), segments in the accent colour with a red top; -48 dB .. 0 dB, falling back
 * at about 24 dB a second. Only the meters are drawn; the rest of the box stays clear (the faders show through). */
static int render_meters(overlay_t *o, uint32_t *land, int force) {
    float pk[8] = {0};
    if (o->src.levels) o->src.levels(o->src.ctx, pk);
    int changed = force;
    for (int i = 0; i < 8; i++) {
        float db = pk[i] > 1e-6f ? 20.0f * log10f(pk[i]) : -120.0f;
        float v = (db + 48.0f) / 48.0f;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        float d = o->meter_v[i] - 0.025f;
        float nv = v > d ? v : d < 0 ? 0 : d;
        if (fabsf(nv - o->meter_v[i]) > 0.004f) changed = 1;
        o->meter_v[i] = nv;
    }
    if (!changed) return 0;
    memset(land, 0, (size_t)o->bw * o->bh * 4);
    int mw = o->meter_w < o->bw ? o->meter_w : o->bw;
    int bar = (mw - 6) / 2;
    if (bar < 2) return 1;
    const uint32_t slot = 0xff0e0d0cu, dim = 0xff2a2730u, lit = 0xffb080f5u, hot = 0xffe65a5au;
    for (int m = 0; m < 4; m++) {
        int x0 = (o->bw - mw) * m / 3;
        for (int y = 0; y < o->bh; y++) {
            uint32_t *d = land + (size_t)y * o->bw + x0;
            for (int x = 0; x < mw; x++) d[x] = slot;
        }
        for (int c = 0; c < 2; c++) {
            int bx = x0 + 2 + c * (bar + 2);
            float v = o->meter_v[m * 2 + c];
            int top = o->bh - 4 - (int)((o->bh - 8) * v);
            for (int y = o->bh - 6; y >= 4; y -= 7) {   /* a segment 4 px tall every 7 px, from the bottom */
                int on = y > top;
                uint32_t col = !on ? dim : y < o->bh * 18 / 100 ? hot : lit;
                for (int yy = y - 3; yy <= y; yy++) {
                    uint32_t *d = land + (size_t)yy * o->bw + bx;
                    for (int x = 0; x < bar; x++) d[x] = col;
                }
            }
        }
    }
    return 1;
}

/* ================================================================================================ COVERS (0.1.6) */
/* the loader's COVERS view: the highlighted entry's cover big in the middle, the ones before and after it above and below,
 * smaller, darker and tilted away (a vertical cover flow). The flow eases to the highlighted entry, so a wheel click or a
 * drag on the bar slides it. Covers: the engine's own picture (<engine>.png / .jpg beside it, or covers/<name>.png in the
 * engines pack); anything without one gets a card with its name. Pictures are read once and kept (the last 24). */
#define COV_N 24
typedef struct { char key[600]; uint32_t px[OVL_LCD * OVL_LCD]; unsigned used; } cov_t;
static cov_t *g_cov;
static unsigned g_cov_tick;

static void card(uint32_t *px, int kind, const char *title) {   /* no picture: a dark card with its name */
    static uint16_t img[OVL_LCD * OVL_LCD];
    const uint16_t bg = kind == 0 || kind == 5 ? 0x2104 : kind == 1 ? 0x1082 : 0x18c3;
    for (int i = 0; i < OVL_LCD * OVL_LCD; i++) img[i] = bg;
    const char *top = kind == 0 ? "FOLDER" : kind == 5 ? "BACK" : kind == 1 ? "FM1" : kind == 2 ? "MACHINE" : "SETUP";
    font_draw(img, OVL_LCD, OVL_LCD, top, 120, 46, 4, 0xb41f);
    char up[96];
    int n = 0;
    for (const char *c = title; *c && n < 95; c++) up[n++] = (*c >= 'a' && *c <= 'z') ? (char)(*c - 32) : *c;
    up[n] = 0;
    /* the name on up to 3 lines of 12 letters, broken at spaces where it can be */
    const char *s = up;
    for (int line = 0; line < 3 && *s; line++) {
        while (*s == ' ') s++;
        int len = (int)strlen(s);
        int cut = len <= 12 ? len : 12;
        if (len > 12) { for (int k = 12; k > 3; k--) if (s[k] == ' ') { cut = k; break; } }
        char b[16];
        memcpy(b, s, (size_t)cut);
        b[cut] = 0;
        font_draw(img, OVL_LCD, OVL_LCD, b, 120, 120 + line * 34, 3, 0xef5c);
        s += cut;
    }
    for (int i = 0; i < OVL_LCD * OVL_LCD; i++) {
        uint16_t v = img[i];
        uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
        px[i] = 0xff000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
    }
}

static const uint32_t *cover_px(int kind, const char *path, const char *title) {
    if (!g_cov) { g_cov = (cov_t *)calloc(COV_N, sizeof *g_cov); if (!g_cov) return NULL; }
    char key[600];
    /* the file's time and size are part of the key: a cover replaced on the drive is read again, with no MPC restart */
    struct stat st;
    long long mt = 0, sz = 0;
    if (path[0] && stat(path, &st) == 0) { mt = (long long)st.st_mtime; sz = (long long)st.st_size; }
    snprintf(key, sizeof key, "%d|%s|%s|%lld|%lld", kind, path, path[0] ? "" : title, mt, sz);
    int lru = 0;
    for (int i = 0; i < COV_N; i++) {
        if (g_cov[i].key[0] && !strcmp(g_cov[i].key, key)) { g_cov[i].used = ++g_cov_tick; return g_cov[i].px; }
        if (g_cov[i].used < g_cov[lru].used) lru = i;
    }
    cov_t *c = &g_cov[lru];
    snprintf(c->key, sizeof c->key, "%s", key);
    c->used = ++g_cov_tick;
    int w = 0, h = 0, ch = 0;
    unsigned char *im = path[0] ? stbi_load(path, &w, &h, &ch, 3) : NULL;
    if (im && w > 0 && h > 0) {   /* fitted into the square (the shorter side filled), centred */
        int s = w < h ? w : h, ox = (w - s) / 2, oy = (h - s) / 2;
        for (int y = 0; y < OVL_LCD; y++)
            for (int x = 0; x < OVL_LCD; x++) {
                const unsigned char *q = im + ((size_t)(oy + y * s / OVL_LCD) * w + (ox + x * s / OVL_LCD)) * 3;
                c->px[y * OVL_LCD + x] = 0xff000000u | (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2];
            }
    } else card(c->px, kind, title);
    if (im) stbi_image_free(im);
    return c->px;
}

/* one cover at its place in the flow: d = how far it is from the middle (0 = the highlighted one), drawn w wide and h tall,
 * its top edge narrower (above the middle) or its bottom edge (below), darkened by its distance */
static void draw_cover(uint32_t *out, int bw, int bh, int cx, int cy, int w, int h, int inset, float dark, int above,
                       const uint32_t *px) {
    if (w < 4 || h < 4) return;
    const int y0 = cy - h / 2;
    const uint32_t keep = (uint32_t)(256 * (1.0f - dark));
    for (int r = 0; r < h; r++) {
        int y = y0 + r;
        if (y < 0 || y >= bh) continue;
        float f = h > 1 ? (float)r / (float)(h - 1) : 0;   /* 0 top .. 1 bottom */
        int in = (int)(inset * (above ? 1.0f - f : f));
        int rw = w - 2 * in;
        if (rw < 2) continue;
        int x0 = cx - rw / 2;
        const uint32_t *srow = px + (size_t)(r * OVL_LCD / h) * OVL_LCD;
        uint32_t *d = out + (size_t)y * bw;
        for (int x = 0; x < rw; x++) {
            int xx = x0 + x;
            if (xx < 0 || xx >= bw) continue;
            uint32_t v = srow[x * OVL_LCD / rw];
            uint32_t R = ((v >> 16) & 255) * keep >> 8, G = ((v >> 8) & 255) * keep >> 8, B = (v & 255) * keep >> 8;
            d[xx] = 0xff000000u | R << 16 | G << 8 | B;
        }
    }
}

static void frame_rect(uint32_t *out, int bw, int bh, int x0, int y0, int w, int h, int t, uint32_t col) {
    for (int y = y0; y < y0 + h; y++) {
        if (y < 0 || y >= bh) continue;
        for (int x = x0; x < x0 + w; x++) {
            if (x < 0 || x >= bw) continue;
            if (y < y0 + t || y >= y0 + h - t || x < x0 + t || x >= x0 + w - t) out[(size_t)y * bw + x] = col;
        }
    }
}

static int render_covers(overlay_t *o, uint32_t *land, int force) {
    if (!o->src.cursor || !o->src.entry) return 0;
    int n = 0;
    unsigned ver = 0;
    int cur = o->src.cursor(o->src.ctx, &n, &ver);
    if (ver != o->cov_ver || force) {   /* a new list (or first picture): no slide, straight there */
        if (ver != o->cov_ver) o->cov_pos = (float)cur;
        o->cov_ver = ver;
        force = 1;
    }
    float target = (float)cur, d0 = target - o->cov_pos;
    if (fabsf(d0) > 6.0f) o->cov_pos = target - (d0 > 0 ? 6.0f : -6.0f);   /* a long jump: only the last few slide */
    if (fabsf(target - o->cov_pos) < 0.02f) {
        if (!force && o->cov_pos == target) return 0;
        o->cov_pos = target;
    } else o->cov_pos += (target - o->cov_pos) * 0.45f;
    const int bw = o->bw, bh = o->bh;
    for (size_t i = 0; i < (size_t)bw * bh; i++) land[i] = 0xff100f12u;
    if (n <= 0) return 1;
    /* sizes from the box: the middle cover as wide as the box allows (and room above and below for two each side) */
    int S = bw - 64;
    if (S > bh * 45 / 100) S = bh * 45 / 100;
    if (S > OVL_LCD) S = OVL_LCD;
    const float pos = o->cov_pos;
    const int mid = bh / 2;
    int lo = (int)floorf(pos) - 3, hi = (int)floorf(pos) + 4;
    /* far ones first, the middle one last */
    for (int pass = 3; pass >= 0; pass--) {
        for (int i = lo; i <= hi; i++) {
            if (i < 0 || i >= n) continue;
            float d = (float)i - pos, a = fabsf(d);
            int ring = a < 0.5f ? 0 : a < 1.5f ? 1 : a < 2.5f ? 2 : 3;
            if (ring != pass) continue;
            if (a > 2.6f) continue;
            /* size, squash and shade by distance: 0 -> S x S, 1 -> 0.89 S x 0.39 S, 2 -> 0.64 S x 0.2 S */
            float t1 = a < 1 ? a : 1, t2 = a < 1 ? 0 : a - 1;
            float w = S * (1.0f - 0.11f * t1 - 0.25f * t2);
            float h = S * (1.0f - 0.61f * t1 - 0.19f * t2);
            float off = (S * 0.5f + S * 0.39f * 0.5f + 8) * t1 + (S * 0.39f * 0.5f + S * 0.2f * 0.5f + 4) * t2;
            int cy = mid + (int)(d < 0 ? -off : off);
            int inset = (int)(w * 0.13f * (t1 + t2 * 0.0f));
            float dark = 0.45f * t1 + 0.25f * t2;
            int kind = 1;
            char path[600] = {0}, title[96] = {0};
            if (!o->src.entry(o->src.ctx, i, &kind, path, sizeof path, title, sizeof title)) continue;
            const uint32_t *px = cover_px(kind, path, title);
            if (!px) continue;
            draw_cover(land, bw, bh, bw / 2, cy, (int)w, (int)h, inset, dark, d < 0, px);
            if (ring == 0 && a < 0.25f) frame_rect(land, bw, bh, bw / 2 - (int)w / 2 - 4, cy - (int)h / 2 - 4, (int)w + 8, (int)h + 8, 4, 0xffb080f5u);
        }
    }
    return 1;
}

static int render_page(overlay_t *o, uint32_t *land, int force) {
    if (o->page == 5) return render_meters(o, land, force);
    if (o->page == 6) return render_covers(o, land, force);
    int changed = force;
    const int one = o->page >= 1 && o->page <= 4;
    int sel = one ? o->page - 1 : 0;   /* a machine page shows its own machine's screen */
    for (int m = 0; m < 4; m++) {
        if (one && m != sel) continue;
        unsigned c = o->src.fetch ? o->src.fetch(o->src.ctx, m, g_lcd[m]) : 0;
        if (c != g_seen[m]) { g_seen[m] = c; changed = 1; }
    }
    static int last_sel = -1;
    if (one && sel != last_sel) changed = 1;
    last_sel = sel;
    if (!changed) return 0;
    memset(land, 0, (size_t)o->bw * o->bh * 4);
    if (one) {   /* a machine page: the screen fills its whole box, the size placed in the editor */
        draw_screen_wh(land, o->bw, 0, 0, o->bw, o->bh, g_lcd[sel & 3]);
        return 1;
    }
    int row = o->bw >= 2 * o->bh;   /* wide box: 4 in a row; otherwise 2 x 2 */
    int s = row ? (o->bw - 3 * o->gap) / 4 : (o->bw - o->gap) / 2;
    int s2 = row ? o->bh : (o->bh - o->gap) / 2;
    if (s2 < s) s = s2;
    if (s < 16) return 1;
    for (int m = 0; m < 4; m++) {
        int cx = row ? m : (m & 1), cy = row ? 0 : (m >> 1);
        int x0 = row ? cx * (s + o->gap) : cx * (s + o->gap), y0 = row ? (o->bh - s) / 2 : cy * (s + o->gap);
        if (row) x0 += (o->bw - (4 * s + 3 * o->gap)) / 2;
        draw_screen(land, o->bw, x0, y0, s, g_lcd[m]);
    }
    return 1;
}

static void rotate_page(const overlay_t *o, const uint8_t *src, uint8_t *dst) {
    int u0 = o->box_x + o->pad_x, v0 = o->box_y + o->pad_y;
    int x0, y0, x1, y1, x2, y2;
    ui_to_fb(o->rot, o->lw, o->lh, u0, v0, &x0, &y0);
    ui_to_fb(o->rot, o->lw, o->lh, u0 + 1, v0, &x1, &y1);
    ui_to_fb(o->rot, o->lw, o->lh, u0, v0 + 1, &x2, &y2);
    long sa = (long)(y1 - y0) * o->pw + (x1 - x0), sb = (long)(y2 - y0) * o->pw + (x2 - x0);
    long base = (long)(y0 - o->pl_y) * o->pw + (x0 - o->pl_x);
    const uint32_t *s = (const uint32_t *)src;
    uint32_t *d = (uint32_t *)dst;
    for (int b = 0; b < o->bh; b++) {
        long r = base + (long)b * sb;
        for (int a = 0; a < o->bw; a++) d[r + (long)a * sa] = s[(size_t)b * o->bw + a];
    }
}

int screens_render_test(overlay_t *o, int page, uint8_t *out) {
    use_page(o, page);
    return render_page(o, (uint32_t *)out, 1) ? 0 : -1;
}

static pthread_mutex_t g_owner_lock = PTHREAD_MUTEX_INITIALIZER;
static overlay_t *g_owner;   /* one FM1EXXL instance per process draws its screens; the others run without */

static double now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6; }

/* frame mode: is our page in the picture MPC is about to show? (its markers where they were found) */
static int frame_check(void *ctx, const uint8_t *map, uint32_t pitch, uint32_t w, uint32_t h, uint32_t fmt) {
    overlay_t *o = (overlay_t *)ctx;
    fbmap_t m;
    memset(&m, 0, sizeof m);
    m.map = (uint8_t *)map; m.pitch = pitch; m.w = w; m.h = h; m.fmt = fmt;
    return page_known(&m, o) == o->page;
}
static overlay_t *g_log_ovl;
static void frame_log(const char *msg) { if (g_log_ovl) logf_(g_log_ovl, "%s", msg); }

static void *screens_thread(void *p) {
    overlay_t *o = (overlay_t *)p;
    logf_(o, "screen starting (FM1EXXL's screen code)");
    for (;;) {
        pthread_mutex_lock(&g_owner_lock);
        if (!g_owner) g_owner = o;
        int mine = g_owner == o;
        pthread_mutex_unlock(&g_owner_lock);
        if (mine) break;
        if (o->stop) return NULL;
        if (!o->waited_logged) { o->waited_logged = 1; logf_(o, "another FM1EXXL instance draws its screens: waiting"); }
        for (int i = 0; i < 20 && !o->stop; i++) usleep(100000);
    }
    uint8_t *land = NULL, *rotf = NULL, *prev = NULL;
    size_t area = 0;
    int tries = 0;
    while (!o->stop && drm_setup(o)) {
        for (int i = 0; i < 2; i++) destroy_buffer(o, &o->buf[i]);
        if (++tries >= 3) { logf_(o, "giving up: no screens (the plugin keeps working without them)"); goto done; }
        logf_(o, "retry %d in 3 s", tries);
        for (int i = 0; i < 30 && !o->stop; i++) usleep(100000);
    }
    if (o->stop) goto done;
    area = 0;
    for (int pg = 0; pg < OVL_PAGES; pg++) if ((size_t)o->box[pg][2] * o->box[pg][3] > area) area = (size_t)o->box[pg][2] * o->box[pg][3];
    land = (uint8_t *)malloc(area * 4);
    rotf = (uint8_t *)calloc(area, 4);
    prev = (uint8_t *)calloc(area, 4);
    if (!land || !rotf || !prev) { logf_(o, "no memory"); goto done; }
    {   /* a block, so the gotos above jump over no initialisation (C++) */
    __atomic_store_n(&o->live, 1, __ATOMIC_RELEASE);
    logf_(o, "live");
    int shown = 0, first = 1, fails = 0, looks = 0;
    unsigned geom_seen = ~0u;
    double last_look = 0, last_draw = 0, last_stat = now_ms(), last_check = 0;
    long retaken = 0;
    int tab_seen = 0;
    long frames = 0;
    while (!o->stop) {
        usleep(10000);
        double now = now_ms();
        /* while a screen is up, look 30 times a second (8 pixels at the known place), so it is gone within about 33 ms of a
         * page change; while nothing is shown, 10 looks a second, a whole-picture search twice a second */
        if (now - last_look >= (o->on_screen ? 33 : 100)) {
            int on = locate(o, !o->on_screen && (looks++ % 5) == 0);
            if (on != o->on_screen) logf_(o, "%s", on ? (o->page == 7 ? "loader LIST on screen" : o->page == 6 ? "loader COVERS on screen" : o->page == 5 ? "MIXER page on screen" : o->page ? "a machine page (A-D) on screen" : "SCREENS page on screen") : "our page is not on screen");
            o->on_screen = on;
            last_look = now;
            if (o->ld_tab != tab_seen) {
                tab_seen = o->ld_tab;
                logf_(o, "LOADER tab %s: Q-Link 1 %s", tab_seen ? "on screen" : "gone", tab_seen ? "scrolls the list" : "is A LEVEL again");
                if (o->src.loader_tab) o->src.loader_tab(o->src.ctx, tab_seen);
            }
        }

        /* the meters need a plane that blends (ARGB): over an opaque one the faders under the box would be covered */
        int on = o->on_screen && !o->fmt_unknown && o->have_page && o->page != 7 && !(o->page == 5 && !o->frame_mode && o->format != DRM_FORMAT_ARGB8888);
        if (on) {
            unsigned geom = o->geom;
            if (now - last_draw >= (o->page == 6 ? 33 : 50)) {   /* up to 20 pictures a second (the covers slide at 30) */
                if (geom != geom_seen) first = 1;
                if (o->frame_mode) {   /* paint into MPC's picture: the next one it shows, and the one on the display now */
                    if (render_page(o, (uint32_t *)land, first) || geom != geom_seen) {
                        rotate_page(o, land, rotf);
                        fh_publish((const uint32_t *)rotf, o->pl_x, o->pl_y, o->pw, o->ph, o->page == 5, frame_check, o);
                        fh_paint_current();
                        first = 0; last_draw = now; frames++; geom_seen = geom; shown = 1;
                    }
                } else if (render_page(o, (uint32_t *)land, first || !shown)) {
                    rotate_page(o, land, rotf);
                    if (!o->no_vblank) {
                        union drm_wait_vblank wv;
                        memset(&wv, 0, sizeof wv);
                        wv.request.type = (enum drm_vblank_seq_type)(_DRM_VBLANK_RELATIVE | (o->crtc_index ? (unsigned)(o->crtc_index << _DRM_VBLANK_HIGH_CRTC_SHIFT) & _DRM_VBLANK_HIGH_CRTC_MASK : 0));
                        wv.request.sequence = 1;
                        if (xioctl(o->fd, DRM_IOCTL_WAIT_VBLANK, &wv)) { o->no_vblank = 1; logf_(o, "WAIT_VBLANK: %s (copying without it)", strerror(errno)); }
                    }
                    ovl_buf_t *b = &o->buf[0];
                    for (int yy = 0; yy < o->ph; yy++) {
                        const uint8_t *s = rotf + (size_t)yy * o->pw * 4;
                        uint8_t *pv = prev + (size_t)yy * o->pw * 4;
                        if (!first && !memcmp(s, pv, (size_t)o->pw * 4)) continue;
                        memcpy(b->map + (size_t)yy * b->pitch, s, (size_t)o->pw * 4);
                        memcpy(pv, s, (size_t)o->pw * 4);
                    }
                    int replace = !shown || geom != geom_seen;
                    first = 0; last_draw = now; frames++; geom_seen = geom;
                    if (replace) {
                        if (set_plane(o, b->fb_id, o->pl_x, o->pl_y)) {
                            if (++fails == 1 || fails % 300 == 0) logf_(o, "SETPLANE: %s (%d so far)", strerror(errno), fails);
                            if (errno == EACCES || errno == EPERM) { logf_(o, "not the display's master: no screens"); break; }
                            shown = 0;
                        } else { shown = 1; logf_(o, "shown: plane at %d,%d, %dx%d on the display", o->pl_x, o->pl_y, o->pw, o->ph); }
                    }
                }
            }
            if (shown && !o->frame_mode && now - last_check >= 10) {   /* still on screen? MPC may have taken the plane back: put it back at once */
                last_check = now;
                if (!plane_still_ours(o, o->buf[0].fb_id)) {
                    if (++retaken <= 20 || retaken % 500 == 0) logf_(o, "MPC took the plane back (%ld times): set again", retaken);
                    set_plane(o, o->buf[0].fb_id, o->pl_x, o->pl_y);
                    /* this MPC keeps clearing the plane (newer MPC OS): paint into MPC's own picture instead */
                    if (retaken >= 3 && o->primary && !o->frame_mode) {
                        g_log_ovl = o;
                        if (!fh_install(frame_log)) {
                            set_plane(o, 0, 0, 0);
                            fh_target(o->fd, o->crtc_id, o->primary);
                            o->frame_mode = 1;
                            shown = 0; first = 1;
                            logf_(o, "frame mode: the screens are painted into MPC's picture from now on");
                        } else logf_(o, "frame mode not possible: staying on the plane");
                    }
                }
            }
        } else if (shown) {
            if (o->frame_mode) fh_publish(NULL, 0, 0, 0, 0, 0, NULL, NULL);
            else set_plane(o, 0, 0, 0);
            shown = 0; first = 1;
            logf_(o, "hidden (%s)", o->fmt_unknown ? "the display's picture can't be read" : "our page is not on the display");
        }
        if (now - last_stat >= 60000) {
            long fc = 0, fp = 0;
            if (o->frame_mode) fh_stats(&fc, &fp);
            logf_(o, "%ld pictures, %s%s", frames, shown ? "shown" : "hidden", o->frame_mode ? " (frame mode)" : "");
            if (o->frame_mode) logf_(o, "frame mode: %ld of MPC's pictures, %ld painted", fc, fp);
            last_stat = now;
        }
    }
    set_plane(o, 0, 0, 0);
    if (o->frame_mode) { fh_publish(NULL, 0, 0, 0, 0, 0, NULL, NULL); fh_target(-1, 0, 0); }
    if (tab_seen && o->src.loader_tab) o->src.loader_tab(o->src.ctx, 0);
    for (int i = 0; i < 2; i++) destroy_buffer(o, &o->buf[i]);
    __atomic_store_n(&o->live, 0, __ATOMIC_RELEASE);
    logf_(o, "stopped");
    }
done:
    free(land); free(rotf); free(prev);
    pthread_mutex_lock(&g_owner_lock);
    if (g_owner == o) g_owner = NULL;
    pthread_mutex_unlock(&g_owner_lock);
    return NULL;
}

void screens_start(overlay_t *o, const char *data_dir, ovl_source_t src) {
    memset(o, 0, sizeof *o);
    o->fd = -1;
    o->src = src;
    if (!data_dir || !data_dir[0]) return;
    snprintf(o->dir, sizeof o->dir, "%s", data_dir);
    char off[700];
    snprintf(off, sizeof off, "%s/screens.off", data_dir);
    if (access(off, F_OK) == 0) return;
    snprintf(o->log_path, sizeof o->log_path, "%s/screens.log", data_dir);
    FILE *f = fopen(o->log_path, "w");
    if (f) fclose(f); else { o->log_path[0] = 0; return; }
    if (access("/proc/self/fd", R_OK)) return;
    load_layout(o);
    use_page(o, 0);
    o->started = 1;
    if (pthread_create(&o->thread, NULL, screens_thread, o)) { o->started = 0; logf_(o, "no thread"); }
}

void screens_stop(overlay_t *o) {
    if (!o->started) return;
    o->stop = 1;
    pthread_join(o->thread, NULL);
    o->started = 0;
}
