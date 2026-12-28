// touch.h - reads the MPC's touchscreen from /dev/input while the MPC software is stopped.
// SPDX-License-Identifier: MIT, Copyright (c) 2026 ECHOSCAPE
//
// Panels report in their own direction, so a point is turned with one of eight transforms (swap the axes, mirror x,
// mirror y). Which one is found by asking for one tap on a known spot (solve) and kept in a file by the app.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct Touch {
    struct Ev { unsigned long sec, usec; uint16_t type, code; int32_t value; };   // the kernel's layout: 16 bytes on 32-bit, 24 on 64-bit
    int fd = -1, minX = 0, maxX = 1, minY = 0, maxY = 1, rawX = 0, rawY = 0, slot = 0; bool mt = false, down = false, wasDown = false;
    std::string name;

    bool openPanel()
    {
        if (const char* t = std::getenv("ECHOSCAPE_TOUCH_DEV")) {   // tests: a pipe with raw events
            fd = open(t, O_RDWR | O_NONBLOCK | O_CLOEXEC); mt = true; name = t;
            const char* r = std::getenv("ECHOSCAPE_TOUCH_RANGE"); return fd >= 0 && std::sscanf(r ? r : "1280x720", "%dx%d", &maxX, &maxY) == 2;
        }
        auto bit = [](const uint8_t* b, int n) { return (b[n / 8] >> (n % 8)) & 1; };
        for (int pass = 0; pass < 2; ++pass) for (int i = 0; i < 32; ++i) {   // first the devices that say they are a touchscreen
            const int f = open(("/dev/input/event" + std::to_string(i)).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (f < 0) continue;
            uint8_t props[INPUT_PROP_CNT / 8 + 8] = {0}, abs[ABS_CNT / 8 + 8] = {0}; char nm[128] = "";
            ioctl(f, EVIOCGPROP(sizeof props - 1), props); ioctl(f, EVIOCGBIT(EV_ABS, sizeof abs - 1), abs); ioctl(f, EVIOCGNAME(sizeof nm - 1), nm);
            const bool m = bit(abs, ABS_MT_POSITION_X) && bit(abs, ABS_MT_POSITION_Y), s = bit(abs, ABS_X) && bit(abs, ABS_Y);
            input_absinfo ax{}, ay{};
            if ((!pass && !bit(props, INPUT_PROP_DIRECT)) || !(m || s) || ioctl(f, EVIOCGABS(m ? ABS_MT_POSITION_X : ABS_X), &ax) < 0 || ioctl(f, EVIOCGABS(m ? ABS_MT_POSITION_Y : ABS_Y), &ay) < 0
                || ax.maximum <= ax.minimum || ay.maximum <= ay.minimum) { ::close(f); continue; }
            fd = f; mt = m; minX = ax.minimum; maxX = ax.maximum; minY = ay.minimum; maxY = ay.maximum; name = nm; return true;
        }
        return false;
    }
    void close() { if (fd >= 0) ::close(fd); fd = -1; }
    // Waits up to ms. True when the finger state may have changed: look at down / wasDown / u() / v().
    enum Event { Nothing, Press, Move, Release, Gone };
    Event read(int ms)
    {
        if (fd < 0) return Gone;
        pollfd p{fd, POLLIN, 0}; if (poll(&p, 1, ms) <= 0) return Nothing;
        Ev e;
        while (true) {
            const ssize_t n = ::read(fd, &e, sizeof e);
            if (n < 0 && errno == ENODEV) return Gone;
            if (n != (ssize_t)sizeof e) return Nothing;
            if (e.type == EV_ABS) {
                if (e.code == ABS_MT_SLOT) slot = e.value;
                else if (mt && slot) continue;                       // only the first finger
                else if (e.code == ABS_MT_TRACKING_ID) down = e.value >= 0;
                else if (e.code == (mt ? ABS_MT_POSITION_X : ABS_X)) rawX = e.value;
                else if (e.code == (mt ? ABS_MT_POSITION_Y : ABS_Y)) rawY = e.value;
            } else if (e.type == EV_KEY && e.code == BTN_TOUCH) down = e.value != 0;
            else if (e.type == EV_SYN && e.code == SYN_REPORT) {
                const bool was = wasDown; wasDown = down;
                if (down && !was) return Press;
                if (!down && was) return Release;
                if (down) return Move;
            }
        }
    }
    static void turn(int t, float u, float v, float& x, float& y) { x = t & 1 ? v : u; y = t & 1 ? u : v; if (t & 2) x = 1 - x; if (t & 4) y = 1 - y; }
    void at(int t, float& x, float& y) const
    {
        const float u = (float)(rawX - minX) / (float)(maxX - minX), v = (float)(rawY - minY) / (float)(maxY - minY); turn(t, u, v, x, y);
    }
    // The transform that puts the last touch on the spot (x, y as parts of the screen), or -1 if none does.
    int solve(float x, float y) const
    {
        int best = -1; float bd = .075f;
        for (int t = 0; t < 8; ++t) { float a, b; at(t, a, b); const float d = std::hypot(a - x, b - y); if (d < bd) { bd = d; best = t; } }
        return best;
    }
};
