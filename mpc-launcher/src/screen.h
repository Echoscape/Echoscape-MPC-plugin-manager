// screen.h - puts whole 1280x800 pictures on the MPC's display while the MPC software is stopped.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 ECHOSCAPE. The way to the display follows the Open MPC Plugin Manager's src/splash.c
// (MIT, Copyright (c) 2026 poloq).
//
// 1. az0x-splashctl (second-generation MPCs: Live III, XL, One G2, Key 37 G2): Akai's own start-up picture program shows a
//    PNG, turns it for the panel, and with --drop lets go of the display at once.
// 2. Elsewhere, or if that fails: the display itself (DRM), with one plain buffer. close() lets go of everything: the MPC
//    software can't start while another program holds the display.
#pragma once
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "drm_abi.h"

namespace screen {
constexpr int W = 1280, H = 800;
inline void nap(long ms) { timespec t{ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&t, nullptr); }
inline std::string env(const char* k, const char* def) { const char* v = std::getenv(k); return v && *v ? v : def; }

// PNG with stored (not compressed) blocks: quick to write, about 3 MB, goes to RAM. Renamed into place when complete.
inline bool writePng(const std::string& path, const uint32_t* px)
{
    static uint32_t tab[256];
    if (!tab[1]) for (uint32_t i = 0; i < 256; ++i) { uint32_t v = i; for (int k = 0; k < 8; ++k) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1; tab[i] = v; }
    std::vector<uint8_t> raw; raw.reserve((size_t)(W * 3 + 1) * H);
    for (int y = 0; y < H; ++y) { raw.push_back(0); for (int x = 0; x < W; ++x) { uint32_t v = px[y * W + x]; raw.push_back((uint8_t)(v >> 16)); raw.push_back((uint8_t)(v >> 8)); raw.push_back((uint8_t)v); } }
    std::vector<uint8_t> z{0x78, 0x01}; z.reserve(raw.size() + 1024);
    uint32_t a = 1, b = 0;
    for (size_t p = 0; p < raw.size();) {
        const size_t n = std::min<size_t>(65535, raw.size() - p);
        z.push_back(p + n == raw.size()); z.push_back((uint8_t)n); z.push_back((uint8_t)(n >> 8)); z.push_back((uint8_t)~n); z.push_back((uint8_t)(~n >> 8));
        z.insert(z.end(), raw.begin() + (long)p, raw.begin() + (long)(p + n)); p += n;
    }
    for (size_t p = 0; p < raw.size();) { const size_t e = std::min(raw.size(), p + 5552); for (; p < e; ++p) { a += raw[p]; b += a; } a %= 65521; b %= 65521; }
    auto be = [](std::vector<uint8_t>& o, uint32_t v) { for (int s = 24; s >= 0; s -= 8) o.push_back((uint8_t)(v >> s)); };
    be(z, b << 16 | a);
    const std::string tmp = path + ".new"; FILE* f = std::fopen(tmp.c_str(), "wb"); if (!f) return false;
    auto chunk = [&](const char* type, const std::vector<uint8_t>& d) {
        std::vector<uint8_t> h; be(h, (uint32_t)d.size()); h.insert(h.end(), type, type + 4);
        uint32_t c = ~0u; for (size_t i = 4; i < 8; ++i) c = tab[(c ^ h[i]) & 255] ^ (c >> 8); for (uint8_t v : d) c = tab[(c ^ v) & 255] ^ (c >> 8);
        std::vector<uint8_t> t; be(t, ~c);
        std::fwrite(h.data(), 1, 8, f); if (!d.empty()) std::fwrite(d.data(), 1, d.size(), f); std::fwrite(t.data(), 1, 4, f);
    };
    const uint8_t sig[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10}; std::fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ih; be(ih, W); be(ih, H); for (int v : {8, 2, 0, 0, 0}) ih.push_back((uint8_t)v);
    chunk("IHDR", ih); chunk("IDAT", z); chunk("IEND", {});
    const bool ok = !std::ferror(f);
    return (std::fclose(f) == 0) && ok && std::rename(tmp.c_str(), path.c_str()) == 0;
}

class Screen {
public:
    static std::string ctl() { return env("ECHOSCAPE_SPLASHCTL", "/usr/bin/az0x-splashctl"); }
    static bool haveCtl() { struct stat st; return access(ctl().c_str(), X_OK) == 0 && stat(env("ECHOSCAPE_SPLASH_SOCK", "/run/az0x-splash-control").c_str(), &st) == 0; }
    static bool haveCard() { for (int i = 0; i < 4; ++i) if (access(("/dev/dri/card" + std::to_string(i)).c_str(), R_OK | W_OK) == 0) return true; return false; }

    explicit Screen(std::string ramDir) : png_(std::move(ramDir) + "/screen.png") {}
    ~Screen() { close(); }
    bool show(const uint32_t* px)
    {
        if (mode_ != Drm && haveCtl()) {
            for (int k = 0; k < 3; ++k) { if (writePng(png_, px) && runCtl()) { mode_ = Ctl; return true; } nap(150); }
            std::fprintf(stderr, "screen: az0x-splashctl show-image failed\n");
        }
        if (mode_ != Drm && !openDrm()) return false;
        mode_ = Drm; blit(px); return true;
    }
    const char* name() const { return mode_ == Ctl ? "az0x-splashctl" : mode_ == Drm ? "drm" : "none"; }
    void close()
    {
        if (map_ != MAP_FAILED) munmap(map_, cd_.size);
        map_ = MAP_FAILED;
        if (fb_) io(DRM_IOCTL_MODE_RMFB, &fb_);
        if (cd_.handle) { drm_mode_destroy_dumb d{cd_.handle}; io(DRM_IOCTL_MODE_DESTROY_DUMB, &d); }
        if (fd_ >= 0) { io(DRM_IOCTL_DROP_MASTER, nullptr); ::close(fd_); }
        fb_ = 0; cd_ = {}; fd_ = -1; mode_ = None; unlink(png_.c_str());
    }

private:
    enum { None, Ctl, Drm } mode_ = None;
    std::string png_; int fd_ = -1; uint32_t fb_ = 0; drm_mode_create_dumb cd_{}; void* map_ = MAP_FAILED; std::vector<uint32_t> back_;

    int io(unsigned long req, void* arg) { int r; do r = ioctl(fd_, req, arg); while (r < 0 && (errno == EINTR || errno == EAGAIN)); return r; }
    bool runCtl()
    {
        const std::string c = ctl(); const pid_t pid = fork(); if (pid < 0) return false;
        if (!pid) { const int n = open("/dev/null", O_RDWR); if (n >= 0) { dup2(n, 1); dup2(n, 2); } execl(c.c_str(), c.c_str(), "show-image", "--drop", png_.c_str(), (char*)nullptr); _exit(127); }
        for (int i = 0; i < 600; ++i) {
            int st; const pid_t r = waitpid(pid, &st, WNOHANG);
            if (r == pid) return WIFEXITED(st) && WEXITSTATUS(st) == 0;
            if (r < 0 && errno != EINTR) return false;
            nap(5);
        }
        kill(pid, SIGKILL); waitpid(pid, nullptr, 0); return false;
    }
    bool openDrm()
    {
        for (int i = 0; i < 4; ++i) {
            fd_ = open(("/dev/dri/card" + std::to_string(i)).c_str(), O_RDWR | O_CLOEXEC); if (fd_ < 0) continue;
            if (io(DRM_IOCTL_SET_MASTER, nullptr) == 0 && setMode()) return true;
            std::fprintf(stderr, "screen: card%d: %s\n", i, std::strerror(errno)); close();
        }
        return false;
    }
    bool setMode()
    {
        uint32_t conns[16], crtcs[16], encs[16]; drm_mode_card_res res{};
        if (io(DRM_IOCTL_MODE_GETRESOURCES, &res) < 0 || !res.count_connectors || !res.count_crtcs) return false;
        res.count_connectors = std::min(res.count_connectors, 16u); res.count_crtcs = std::min(res.count_crtcs, 16u); res.count_encoders = std::min(res.count_encoders, 16u); res.count_fbs = 0;
        res.connector_id_ptr = (uintptr_t)conns; res.crtc_id_ptr = (uintptr_t)crtcs; res.encoder_id_ptr = (uintptr_t)encs;
        if (io(DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) return false;
        for (uint32_t i = 0; i < std::min(res.count_connectors, 16u); ++i) {
            drm_mode_get_connector q{}; q.connector_id = conns[i];
            if (io(DRM_IOCTL_MODE_GETCONNECTOR, &q) < 0 || q.connection != 1 || !q.count_modes) continue;
            std::vector<drm_mode_modeinfo> modes(q.count_modes + 8); std::vector<uint32_t> ce(q.count_encoders + 8);
            drm_mode_get_connector g{}; g.connector_id = conns[i]; g.count_modes = (uint32_t)modes.size(); g.modes_ptr = (uintptr_t)modes.data(); g.count_encoders = (uint32_t)ce.size(); g.encoders_ptr = (uintptr_t)ce.data();
            if (io(DRM_IOCTL_MODE_GETCONNECTOR, &g) < 0 || !g.count_modes) continue;
            drm_mode_modeinfo mode = modes[0];
            for (uint32_t m = 0; m < std::min<uint32_t>(g.count_modes, (uint32_t)modes.size()); ++m) if (modes[m].type & DRM_MODE_TYPE_PREFERRED) { mode = modes[m]; break; }
            drm_mode_get_encoder e{}; e.encoder_id = g.encoder_id ? g.encoder_id : g.count_encoders ? ce[0] : 0;
            if (!e.encoder_id || io(DRM_IOCTL_MODE_GETENCODER, &e) < 0) continue;
            uint32_t crtc = e.crtc_id; for (uint32_t k = 0; !crtc && k < std::min(res.count_crtcs, 16u); ++k) if (e.possible_crtcs & (1u << k)) crtc = crtcs[k];
            if (!crtc) continue;
            cd_ = {}; cd_.width = mode.hdisplay; cd_.height = mode.vdisplay; cd_.bpp = 32;
            if (io(DRM_IOCTL_MODE_CREATE_DUMB, &cd_) < 0) return false;
            drm_mode_fb_cmd fc{0, cd_.width, cd_.height, cd_.pitch, 32, 24, cd_.handle};
            if (io(DRM_IOCTL_MODE_ADDFB, &fc) < 0) return false;
            fb_ = fc.fb_id; drm_mode_map_dumb md{cd_.handle, 0, 0};
            if (io(DRM_IOCTL_MODE_MAP_DUMB, &md) < 0) return false;
            map_ = mmap(nullptr, cd_.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, (off_t)md.offset); if (map_ == MAP_FAILED) return false;
            std::memset(map_, 0, cd_.size); back_.assign(cd_.size / 4, 0);
            drm_mode_crtc sc{}; sc.crtc_id = crtc; sc.fb_id = fb_; sc.set_connectors_ptr = (uintptr_t)&conns[i]; sc.count_connectors = 1; sc.mode = mode; sc.mode_valid = 1;
            return io(DRM_IOCTL_MODE_SETCRTC, &sc) == 0;
        }
        return false;
    }
    // The panels are portrait and scanned out sideways: a tall mode gets the picture turned by 90 degrees.
    void blit(const uint32_t* px)
    {
        const int bw = (int)cd_.width, bh = (int)cd_.height, st = (int)cd_.pitch / 4; const bool tall = bh > bw;
        for (int y = 0; y < bh; ++y) for (int x = 0; x < bw; ++x) {
            const int sx = tall ? (int)((long)(bh - 1 - y) * W / bh) : (int)((long)x * W / bw), sy = tall ? (int)((long)x * H / bw) : (int)((long)y * H / bh);
            back_[(size_t)(y * st + x)] = px[sy * W + sx];
        }
        std::memcpy(map_, back_.data(), cd_.size);
    }
};
} // namespace screen
