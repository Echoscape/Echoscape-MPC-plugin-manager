// ECHOSCAPE Store - the Plugin Store as an MPC launcher (MPC OS 3.11 or later).
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 ECHOSCAPE
//
// launch.sh stops the MPC software, runs this, and starts the MPC software again when it ends, however it ends.
// The store engine is the plugin's own (../mpc-plugin/src/store.h); this file draws the plugin's pages (skin_gen.h,
// store.dat) on the whole screen and turns touches into the engine's button presses.
//
//   echoscape-store --run <launcher folder> <ram folder>     the store
//   echoscape-store --check <launcher folder>                can this MPC show it? (0 yes; asked before MPC is stopped)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <mutex>
#include "store.h"
#include "skin_gen.h"
#include "screen.h"
#include "touch.h"

using Clock = std::chrono::steady_clock;
constexpr int W = screen::W, H = screen::H, kTop = 86, kBottom = 714;   // the store's page sits between the two bars
constexpr float kSpotX = .2f, kSpotY = .35f;                            // where the first tap is asked for
static int secs(Clock::time_point t) { return (int)std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - t).count(); }

// ---- pictures and letters --------------------------------------------------------------------------------------------
struct Pic { int w = 0, h = 0; std::vector<uint8_t> px; };
class Art {
public:
    bool load(const std::string& path)
    {
        std::string s; if (!store::readFile(path, s) || s.size() < 12 || s.compare(0, 8, "ECST0001") != 0) return false;
        data_.assign(s.begin(), s.end()); const uint32_t n = u32(8); if (n > 10000 || 12 + (size_t)n * 20 > data_.size()) return false;
        for (uint32_t i = 0; i < n; ++i) { E e; const size_t o = 12 + i * 20; e.off = 12 + n * 20 + u32(o); e.len = u32(o + 4); e.w = (int)u32(o + 8); e.h = (int)u32(o + 12); e.bpp = (int)u32(o + 16); if (e.off + e.len > data_.size()) return false; idx_.push_back(e); }
        return (size_t)kGlyphPixels < idx_.size() && !get(kGlyphTable).px.empty() && !get(kGlyphPixels).px.empty();
    }
    // Unpacked when first shown; the oldest go when there are many (each detail thumbnail is 260 KB).
    const Pic& get(int i)
    {
        auto f = cache_.find(i); if (f != cache_.end()) return f->second;
        if (cache_.size() > 140) for (auto it = cache_.begin(); it != cache_.end();) it = it->first == kGlyphTable || it->first == kGlyphPixels ? std::next(it) : cache_.erase(it);
        const E& e = idx_[(size_t)i]; Pic p; p.w = e.w; p.h = e.h; p.px.resize((size_t)e.w * (size_t)e.h * (size_t)e.bpp);
        unsigned long dl = p.px.size(), sl = e.len; if (puff(p.px.data(), &dl, &data_[e.off], &sl) != 0) p = Pic();
        return cache_[i] = std::move(p);
    }
private:
    struct E { size_t off, len; int w, h, bpp; };
    uint32_t u32(size_t o) const { return data_[o] | data_[o + 1] << 8 | data_[o + 2] << 16 | (uint32_t)data_[o + 3] << 24; }
    std::vector<uint8_t> data_; std::vector<E> idx_; std::map<int, Pic> cache_;
};

struct Canvas {
    std::vector<uint32_t> px = std::vector<uint32_t>(W * H); Art& art; int cx0 = 0, cy0 = 0, cx1 = W, cy1 = H;
    explicit Canvas(Art& a) : art(a) {}
    void clip(int x, int y, int w, int h) { cx0 = std::max(0, x); cy0 = std::max(0, y); cx1 = std::min(W, x + w); cy1 = std::min(H, y + h); }
    void unclip() { clip(0, 0, W, H); }
    void dot(int x, int y, uint32_t c, int a)
    {
        if (x < cx0 || y < cy0 || x >= cx1 || y >= cy1 || a <= 0) return;
        uint32_t& d = px[(size_t)(y * W + x)]; if (a >= 255) { d = c & 0xffffff; return; }
        const uint32_t rb = ((d & 0xff00ff) * (uint32_t)(255 - a) + (c & 0xff00ff) * (uint32_t)a + 0x800080) >> 8, g = ((d & 0xff00) * (uint32_t)(255 - a) + (c & 0xff00) * (uint32_t)a + 0x8000) >> 8;
        d = (rb & 0xff00ff) | (g & 0xff00);
    }
    void rect(int x, int y, int w, int h, uint32_t c, int a = 255) { for (int j = y; j < y + h; ++j) for (int i = x; i < x + w; ++i) dot(i, j, c, a); }
    // filled rounded box, or its outline when line > 0
    void box(int x, int y, int w, int h, float r, uint32_t c, int a, float line = 0)
    {
        for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
            const float qx = std::fabs(i + .5f - w / 2.f) - (w / 2.f - r), qy = std::fabs(j + .5f - h / 2.f) - (h / 2.f - r);
            const float d = std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - r;
            const float in = std::min(1.f, std::max(0.f, .5f - d)), out = line > 0 ? std::min(1.f, std::max(0.f, .5f - (d + line))) : 0.f;
            dot(x + i, y + j, c, (int)((in - out) * (float)a + .5f));
        }
    }
    void pic(int id, int x, int y)
    {
        const Pic& p = art.get(id); if (p.px.empty()) return;
        for (int j = std::max(0, cy0 - y); j < std::min(p.h, cy1 - y); ++j) for (int i = std::max(0, cx0 - x); i < std::min(p.w, cx1 - x); ++i) {
            const uint8_t* s = &p.px[(size_t)(j * p.w + i) * 4]; dot(x + i, y + j, (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2], s[3]);
        }
    }
    struct Glyph { uint32_t off; int16_t l, t, w, h; int32_t adv; };
    static unsigned next(const char*& s)
    {
        const unsigned char c = (unsigned char)*s++; if (c < 0x80) return c;
        int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1; unsigned v = c & (0x3f >> n); while (n-- && (*s & 0xc0) == 0x80) v = v << 6 | (*s++ & 0x3f); return v;
    }
    Glyph glyph(int font, unsigned ch)
    {
        const unsigned *b = kChars, *e = kChars + sizeof kChars / sizeof *kChars, *f = std::find(b, e, ch); if (f == e) f = std::find(b, e, (unsigned)'?');
        Glyph g; std::memcpy(&g, &art.get(kGlyphTable).px[(size_t)(kFonts[font].first + (f - b)) * 16], 16); return g;
    }
    int width(int font, const std::string& s) { int w = 0; for (const char* p = s.c_str(); *p;) w += glyph(font, next(p)).adv; return (w + 32) / 64; }
    // y is the middle of the line
    void text(int font, int x, int y, std::string s, uint32_t c, bool centre = false, int maxW = 0)
    {
        if (maxW && width(font, s) > maxW) { while (!s.empty() && width(font, s + "…") > maxW) { do s.pop_back(); while (!s.empty() && (s.back() & 0xc0) == 0x80); if (!s.empty() && (unsigned char)s.back() >= 0xc0) s.pop_back(); } s += "…"; }
        if (centre) x -= width(font, s) / 2;
        const int top = y - (kFonts[font].ascent + kFonts[font].descent) / 2; int pen = x * 64;
        const int a = c >> 24 ? (int)(c >> 24) : 255;
        for (const char* p = s.c_str(); *p;) {
            const Glyph g = glyph(font, next(p)); const uint8_t* m = &art.get(kGlyphPixels).px[g.off]; const int gx = (pen + 32) / 64 + g.l;
            for (int j = 0; j < g.h; ++j) for (int i = 0; i < g.w; ++i) if (m[j * g.w + i]) dot(gx + i, top + g.t + j, c, m[j * g.w + i] * a / 255);
            pen += g.adv;
        }
    }
};

// ---- where plugins go ------------------------------------------------------------------------------------------------
// The "VST2 Plugins" folder with the most ECHOSCAPE plugins; else any that exists, this launcher's drive first; else a new
// one on this launcher's drive (<drive>/Launchers/<this folder>, or <drive>/MPC Documents/Launchers/<this folder>).
static std::string findVst2(const std::string& self)
{
    auto up = [](const std::string& p) { const size_t s = p.find_last_of('/'); return s == std::string::npos || !s ? std::string("/") : p.substr(0, s); };
    std::string home = up(up(self)); const std::string docs = " Documents"; if (home.size() > docs.size() && home.compare(home.size() - docs.size(), docs.size(), docs) == 0) home = up(home);
    std::vector<std::string> drives{home}; const std::string media = screen::env("ECHOSCAPE_MEDIA", "/media");
    if (DIR* d = opendir(media.c_str())) { while (dirent* e = readdir(d)) if (e->d_name[0] != '.') drives.push_back(media + "/" + e->d_name); closedir(d); }
    if (media == "/media") for (const char* p : {"/data", "/nvme", "/sdcard", "/storage"}) drives.push_back(p);
    std::string best; int most = -1;
    for (auto& r : drives) {
        const std::string v = (r == "/" ? "" : r) + "/VST2 Plugins"; if (!store::isDir(v) || access(v.c_str(), W_OK) != 0) continue;
        int n = 0; if (DIR* d = opendir(v.c_str())) { while (dirent* e = readdir(d)) if (!std::strncmp(e->d_name, "ECHOSCAPE - VST - ", 18) && store::isFile(v + "/" + e->d_name + "/plugin.json")) ++n; closedir(d); }
        if (n > most) { most = n; best = v; }
    }
    return best.empty() ? (home == "/" ? "" : home) + "/VST2 Plugins" : best;
}
static std::string driveName(const std::string& vst2)
{
    const std::string r = vst2.substr(0, vst2.find_last_of('/')); const std::string n = r.substr(r.find_last_of('/') + 1);
    return r == "/data" || n == "az01-internal" ? "the internal drive" : "the drive \"" + n + "\"";
}

// ---- the app ---------------------------------------------------------------------------------------------------------
static volatile sig_atomic_t gStop = 0;
static std::string gRam;

class App {
public:
    App(Art& a, std::string self, std::string ram) : cv_(a), scr_(ram), self_(std::move(self)) {}
    int run()
    {
        if (!touch_.openPanel()) { std::fprintf(stderr, "no touchscreen\n"); return 4; }
        std::fprintf(stderr, "touch: %s, x %d..%d, y %d..%d\n", touch_.name.c_str(), touch_.minX, touch_.maxX, touch_.minY, touch_.maxY);
        std::string c; if (store::readFile(calFile(), c) && !c.empty() && c[0] >= '0' && c[0] <= '7') turn_ = c[0] - '0';
        if (turn_ < 0) { const int r = firstTap(); if (r) return r; }
        const std::string vst2 = findVst2(self_); store::mkdirs(vst2); drive_ = driveName(vst2);
        std::fprintf(stderr, "plugins: %s\n", vst2.c_str());
        store::Ui ui; ui.setValue = [this](int i, float v) { vals_[i] = (int)std::lround(v); dirty_ = true; };
        store::Options opt; opt.cacheFile = self_ + "/catalog-cache.json"; opt.whenShown = "It is in the plugin list when you go back to MPC.";
        opt.skinShown = "It shows when you go back to MPC.";
        opt.scriptShown = "Installed. In MPC, turn on Preferences > Enhancements > Unverified Controller Scripts.";
        opt.hint = "Pick a plugin, then INSTALL. New plugins are in the plugin list when you go back to MPC.";
        // Never destroyed: the program ends with _exit once no file is being written, so a slow server can't hold up MPC's return.
        store::Store* s = store_ = new store::Store; s->start(vst2, "ECHOSCAPE - VST - Plugin Store", ui, opt);
        const int r = loop();
        s->cancel(); message(s->writing() ? "Finishing the install" : "Starting MPC", "One moment...");
        for (int i = 0; s->writing() && i < 1800; ++i) { alarm(60); screen::nap(100); }
        message("Starting MPC", "One moment..."); sync(); scr_.close(); touch_.close();
        return r;
    }
private:
    std::string calFile() const { return self_ + "/touch.cal"; }
    static int idleLimit() { return std::atoi(screen::env("ECHOSCAPE_IDLE", "300").c_str()); }
    bool show() { return scr_.show(cv_.px.data()); }
    bool message(const std::string& big, const std::string& small)
    {
        cv_.unclip(); cv_.rect(0, 0, W, H, 0x07070d); cv_.text(kFontBig, W / 2, H / 2 - 30, big, 0xeef0ff, true); cv_.text(kFontText, W / 2, H / 2 + 30, small, 0x9aa1c7, true); return show();
    }
    // First start only: one tap on a spot tells which way round this model's touchscreen reports.
    int firstTap()
    {
        std::string note = "Only this once: it lines up the touchscreen."; auto since = Clock::now(); bool draw = true;
        const int x = (int)(kSpotX * W), y = (int)(kSpotY * H);
        while (!gStop) {
            alarm(60);
            if (draw) {
                cv_.unclip(); cv_.rect(0, 0, W, H, 0x07070d);
                cv_.box(x - 60, y - 60, 120, 120, 60, 0x3ff2ff, 40); cv_.box(x - 60, y - 60, 120, 120, 60, 0x3ff2ff, 255, 3); cv_.box(x - 10, y - 10, 20, 20, 10, 0xff3fb4, 255);
                cv_.text(kFontBig, 400, y - 24, "Tap the circle", 0xeef0ff); cv_.text(kFontText, 400, y + 30, note, 0x9aa1c7);
                cv_.text(kFontText, 400, y + 64, "Nothing happens? MPC comes back by itself after a minute.", 0x9aa1c7);
                if (!show()) return 3;
                std::fprintf(stderr, "screen: %s\n", scr_.name()); draw = false;
            }
            const auto e = touch_.read(50);
            if (e == Touch::Gone) return 4;
            if (e == Touch::Release) {
                std::fprintf(stderr, "first tap: raw %d,%d\n", touch_.rawX, touch_.rawY); since = Clock::now(); turn_ = touch_.solve(kSpotX, kSpotY);
                if (turn_ >= 0) { const std::string c = std::to_string(turn_) + "\n"; store::writeFileAtomic(calFile(), (const uint8_t*)c.data(), c.size()); return 0; }
                note = "That missed the circle. Try again, on the pink dot."; draw = true;
            }
            if (secs(since) >= std::min(60, idleLimit())) { message("Starting MPC", "No touch was seen."); return 5; }
        }
        return 0;
    }

    enum Bar { bNone, bBack, bTab0, bTab1 };
    struct Hit { Bar bar = bNone; int el = -1; bool operator==(const Hit& o) const { return bar == o.bar && el == o.el; } bool any() const { return bar || el >= 0; } };
    static bool in(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }
    bool shown(const Element& e) const { for (auto& c : e.show) if (c.param >= 0 && (vals_[c.param] < c.lo || vals_[c.param] > c.hi)) return false; return true; }
    Hit find(int x, int y) const
    {
        Hit h;
        if (in(x, y, 1000, 0, 280, kTop)) h.bar = bBack;
        else if (in(x, y, 0, kBottom, 230, H - kBottom)) h.bar = bTab0;
        else if (in(x, y, 230, kBottom, 230, H - kBottom)) h.bar = bTab1;
        else for (int i = kTabs[tab_][1] - 1; i >= kTabs[tab_][0]; --i) { const Element& e = kElements[i]; if ((e.kind == kPush || e.kind == kChoice) && shown(e) && in(x, y, e.x, e.y + kTop, e.w, e.h)) { h.el = i; break; } }
        return h;
    }
    void draw()
    {
        cv_.unclip(); cv_.rect(0, 0, W, kTop, 0x0b0c16); cv_.rect(0, kBottom, W, H - kBottom, 0x0b0c16); cv_.rect(0, kTop, W, kBottom - kTop, 0x07070d);
        const int left = idleLimit() - secs(last_);
        cv_.text(kFontTitle, 20, 30, left <= 30 ? "Going back to MPC in " + std::to_string(std::max(0, left)) + " s. Tap to stay." : "MPC is closed while the store is open", left <= 30 ? 0xff9c3f : 0xeef0ff);
        cv_.text(kFontText, 20, 62, "Plugins go to " + drive_, 0x9aa1c7, false, 940);
        const bool pb = down_.bar == bBack; cv_.box(1010, 12, 254, 62, 14, pb ? 0xff3fb4 : 0x8a5cff, 255); cv_.text(kFontTitle, 1137, 43, "BACK TO MPC", 0xffffff, true);
        static const char* const names[] = {"STORE", "CONTACT"};
        for (int t = 0; t < 2; ++t) { const int x = 16 + t * 222; cv_.box(x, kBottom + 14, 206, 58, 12, tab_ == t ? 0x4f6bff : 0x11131f, tab_ == t ? 150 : 255); cv_.box(x, kBottom + 14, 206, 58, 12, tab_ == t ? 0x3ff2ff : 0x263056, 255, 2); cv_.text(kFontText, x + 103, kBottom + 43, names[t], tab_ == t ? 0xeef0ff : 0x9aa1c7, true); }
        cv_.text(kFontText, 1264 - cv_.width(kFontText, "Version " VERSION), kBottom + 43, "Version " VERSION, 0x5a6088);
        for (int i = kTabs[tab_][0]; i < kTabs[tab_][1]; ++i) {
            const Element& e = kElements[i]; if (!shown(e)) continue;
            const int y = e.y + kTop; cv_.clip(e.x, y, e.w, e.h);
            if (e.kind == kImage) cv_.pic(e.a + (e.n > 1 ? std::min(std::max(0, vals_[e.param].load()), e.n - 1) : 0), e.x, y);
            else if (e.kind == kLabel) {
                std::string s = store_->text(e.param); if (e.upper) s = store::upper(s);
                cv_.text(e.f, e.centre ? e.x + e.w / 2 : e.x, y + e.h / 2, s, e.colour, e.centre, e.w);
            } else {
                const int id = e.kind == kChoice && vals_[e.param] == e.f ? e.a : e.b; const Pic& p = cv_.art.get(id); cv_.pic(id, e.x + (e.w - p.w) / 2, y + (e.h - p.h) / 2);
            }
        }
        cv_.unclip();
        if (down_.el >= 0) { const Element& e = kElements[down_.el]; cv_.box(e.x, e.y + kTop, e.w, e.h, 14, 0xffffff, 36); }
    }
    int loop()
    {
        last_ = Clock::now(); int shownLeft = -1; Clock::time_point drawn{};
        while (!gStop) {
            alarm(60);                                   // stuck for a minute: the program ends and launch.sh brings MPC back
            const auto e = touch_.read(dirty_ ? 5 : 40);
            if (e == Touch::Gone) return 4;
            if (e != Touch::Nothing) {
                last_ = Clock::now(); float fx, fy; touch_.at(turn_, fx, fy); const Hit h = find((int)(fx * W), (int)(fy * H));
                if (e == Touch::Press) { start_ = down_ = h; dirty_ = true; }
                else if (e == Touch::Move) { const Hit d = h == start_ ? h : Hit(); if (!(d == down_)) { down_ = d; dirty_ = true; } }
                else {
                    down_ = Hit(); dirty_ = true;
                    if (h == start_ && h.any()) { ++taps_; if (h.bar == bBack) return 0; tap(h); }
                    else if (!h.any()) ++misses_;
                }
            }
            if (store_->busy()) last_ = std::max(last_, Clock::now() - std::chrono::seconds(std::max(0, idleLimit() - 60)));   // no going back in the middle of a download
            const int left = idleLimit() - secs(last_); if (left <= 30 && left != shownLeft) { shownLeft = left; dirty_ = true; }
            if (left <= 0) { if (!taps_ && misses_ > 2) unlink(calFile().c_str()); return 0; }   // touches that never hit anything: line up again next time
            if (dirty_ && Clock::now() - drawn > std::chrono::milliseconds(60)) { dirty_ = false; draw(); if (!show()) return 3; drawn = Clock::now(); if (!shows_++) std::fprintf(stderr, "screen: %s\n", scr_.name()); }
        }
        return 0;
    }
    void tap(const Hit& h)
    {
        if (h.bar) { tab_ = h.bar == bTab1; return; }
        const Element& e = kElements[h.el];
        if (e.kind == kChoice) { vals_[e.param] = e.f; store_->press(e.param, (float)e.f); } else store_->press(e.param, 1.f);
    }

    Canvas cv_; screen::Screen scr_; Touch touch_; store::Store* store_ = nullptr; std::string self_, drive_;
    std::atomic<int> vals_[store::kNumParams] = {}; std::atomic<bool> dirty_{true};
    int tab_ = 0, turn_ = -1, taps_ = 0, misses_ = 0, shows_ = 0; Hit down_, start_; Clock::time_point last_;
};

int main(int argc, char** argv)
{
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    if (argc < 3) { std::fprintf(stderr, "ECHOSCAPE Store " VERSION ": started by launch.sh\n"); return 2; }
    const std::string self = argv[2]; static Art art;
    // launch.sh copies the program and store.dat to RAM, so the drive can be pulled
    std::string dir = argv[0]; dir = dir.substr(0, dir.find_last_of('/'));
    if (!art.load(dir + "/store.dat")) { std::fprintf(stderr, "store.dat is missing or damaged\n"); return 2; }
    if (!std::strcmp(argv[1], "--check")) {
        Touch t; if (!t.openPanel()) { std::fprintf(stderr, "no touchscreen found\n"); return 4; }
        if (!screen::Screen::haveCtl() && !screen::Screen::haveCard()) { std::fprintf(stderr, "no display found\n"); return 3; }
        std::fprintf(stderr, "check: touch \"%s\", splashctl %d, card %d\n", t.name.c_str(), screen::Screen::haveCtl(), screen::Screen::haveCard()); return 0;
    }
    if (argc < 4) return 2;
    for (int s : {SIGTERM, SIGINT, SIGHUP}) signal(s, [](int) { gStop = 1; });
    signal(SIGPIPE, SIG_IGN);
    static App app(art, self, argv[3]); const int r = app.run();
    std::fprintf(stderr, "end: %d\n", r); _exit(r);
}
