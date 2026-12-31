// store.h - the ECHOSCAPE Plugin Store engine that runs inside the MPC.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 ECHOSCAPE
//
// A worker thread fetches catalog.json from GitHub, reads which ECHOSCAPE plugins are in this drive's
// "VST2 Plugins" folder, and installs / updates / removes plugin folders there (the MPC build of each plugin:
// the catalog's "download" zip holds no desktop builds, and any that turn up are skipped):
//   download (HTTPS, certificate checked) -> SHA-256 must match the catalog -> unzip in memory ->
//   each file written as <name>.part and renamed over the old one (a plugin that is loaded keeps
//   working) -> plugin.json written last.
// The screen is a set of parameters: "text" parameters whose value text is a line on screen, and
// small integer parameters that pick film-strip frames (thumbnails, button colours). The worker
// changes them through the Ui callbacks; the wrapper turns that into host notifications.
// Nothing here runs on the audio thread except Ui::press(), which only sets atomics.

#ifndef ECHOSCAPE_STORE_H
#define ECHOSCAPE_STORE_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "mbedtls/sha256.h"
#include "https.h"
#include <set>
#include "json.h"
#ifdef ECHOSCAPE_THUMBS_H
#include ECHOSCAPE_THUMBS_H   // the launcher (../mpc-launcher) bakes its own, newer set of thumbnails
#else
#include "thumbs.h"           // kThumbIds[], kNumThumbs (frames baked into the skin)
#endif
extern "C" {
#include "puff.h"
}

// Where the catalog and every download come from. Test builds can name another copy (mpc-launcher/build.sh, STORE_BASE).
#ifndef ECHOSCAPE_STORE_BASE
#define ECHOSCAPE_STORE_BASE "https://raw.githubusercontent.com/Echoscape/Echoscape-MPC-plugin-manager/main/"
#endif

namespace store {

// ---------------------------------------------------------------------------------------------
// Parameter map (permanent order)
// ---------------------------------------------------------------------------------------------
constexpr int kRows = 5;
enum : int {
    pView = 0, pPage, pPrev, pNext, pRefresh, pSelect,
    pRowName0 = 6, pRowInfo0 = pRowName0 + kRows, pRowAct0 = pRowInfo0 + kRows, pRowState0 = pRowAct0 + kRows, pRowThumb0 = pRowState0 + kRows,
    pDetThumb = pRowThumb0 + kRows, pDetName, pDetMeta, pDetL1, pDetL2, pDetL3, pDetL4, pDetAct, pDetState, pDetRemove, pDetCanRemove,
    pStatus, pMessage, pPageTxt, pOnline, pUpdTxt, pDetSelected,
    kNumParams
};
// Views (the View parameter)
enum : int { vDiscover = 0, vInstalled, vUpdates, vSkins, vPresets, vControllers, kNumViews };
// Button looks (film-strip frames of the action buttons)
enum : int { stHidden = 0, stInstall, stUpdate, stInstalled, stWorking, stSoon, stGet, kNumStates };

inline bool isTextParam(int i)
{
    return (i >= pRowName0 && i < pRowInfo0 + kRows) || (i >= pDetName && i <= pDetL4) || i == pStatus || i == pMessage || i == pPageTxt || i == pUpdTxt;
}

struct Item {
    std::string id, name, kind, category, version, summary, status, folder, url, sha256, price, buy;
    // skins, preset packs, MIDI controller scripts: type "skin" / "preset" / "controller"; target mode "folder" (located by name),
    // "plugin", "drive" or "devices" (the documents folder on the MPC's internal drive)
    std::string type = "plugin", tMode, tFolder, tPath, tPlugin, instrument, where;   // where: the folder found on this MPC
    std::string factory;                      // skins: the MPC's own folder, when "where" is (or will be) our copy of it on a writable drive
    bool writable = true, hasBackup = false;
    size_t size = 0; int thumb = 1;           // frame in the thumbnail strips (1 = generic ECHOSCAPE tile)
    std::string instVersion; bool installed = false;
    bool available() const { return status == "available" && !url.empty(); }
    bool paid() const { return !price.empty() && price != "free"; }
    bool update() const { return installed && available() && cmpVer(version, instVersion) > 0; }
    static int cmpVer(const std::string& a, const std::string& b)
    {
        int x[4] = {0}, y[4] = {0};
        std::sscanf(a.c_str(), "%d.%d.%d.%d", &x[0], &x[1], &x[2], &x[3]); std::sscanf(b.c_str(), "%d.%d.%d.%d", &y[0], &y[1], &y[2], &y[3]);
        for (int i = 0; i < 4; ++i) if (x[i] != y[i]) return x[i] - y[i];
        return 0;
    }
};

constexpr const char* kScriptPrefs = "In MPC's Preferences > Enhancements, turn on Enable Enhancements and Unverified Controller Scripts.";

// What the wrapper provides: set a parameter's value (and tell the host), and refresh text.
struct Ui {
    std::function<void(int, float)> setValue;        // plain value; the wrapper notifies the host
    std::function<void()> textChanged;               // optional: ask the host to re-read texts
};

// What differs between the plugin (runs inside the MPC) and the launcher (runs while the MPC software is closed).
struct Options {
    std::string cacheFile;                           // where the last catalog is kept; empty: this plugin's Content folder
    std::string whenShown = "Restart the MPC to see it in the plugin list.";
    std::string skinShown = "Restart the MPC to see it.";     // the MPC remembers which skin folder it found until it restarts
    std::string scriptShown = "Restart the MPC to use it. ";
    std::string hint = "Pick a plugin, then INSTALL. New plugins appear after the MPC restarts.";
};

// ---------------------------------------------------------------------------------------------
// Small file helpers
// ---------------------------------------------------------------------------------------------
inline bool readFile(const std::string& p, std::string& out)
{
    FILE* f = std::fopen(p.c_str(), "rb"); if (!f) return false;
    char b[65536]; size_t n; out.clear();
    while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
    std::fclose(f); return true;
}
inline bool mkdirs(const std::string& p)
{
    std::string cur;
    for (size_t i = 0; i <= p.size(); ++i) {
        if (i == p.size() || p[i] == '/') { if (!cur.empty()) { struct stat st; if (stat(cur.c_str(), &st) != 0 && mkdir(cur.c_str(), 0755) != 0) return false; } }
        if (i < p.size()) cur += p[i];
    }
    return true;
}
inline bool writeFileAtomic(const std::string& p, const uint8_t* d, size_t n)
{
    size_t s = p.find_last_of('/'); if (s != std::string::npos && !mkdirs(p.substr(0, s))) return false;
    const std::string tmp = p + ".part";
    FILE* f = std::fopen(tmp.c_str(), "wb"); if (!f) return false;
    bool ok = std::fwrite(d, 1, n, f) == n; ok = (std::fflush(f) == 0) && ok; fsync(fileno(f)); ok = (std::fclose(f) == 0) && ok;
    if (!ok || std::rename(tmp.c_str(), p.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
    return true;
}
inline void removeTree(const std::string& p)
{
    struct stat st; if (lstat(p.c_str(), &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        if (DIR* d = opendir(p.c_str())) {
            while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n != "." && n != "..") removeTree(p + "/" + n); }
            closedir(d);
        }
        rmdir(p.c_str());
    } else std::remove(p.c_str());
}
inline bool copyFile(const std::string& from, const std::string& to)
{
    std::string d; if (!readFile(from, d)) return false;
    return writeFileAtomic(to, (const uint8_t*)d.data(), d.size());
}
inline bool isDir(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
inline bool isFile(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode); }
inline std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
inline std::string jsonEsc(const std::string& s) { std::string o; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o; }
constexpr const char* kBackup = "Plugin Skins - factory backup";
constexpr const char* kCopyMark = ".echoscape-copy.json";   // in every folder this store made as a copy of a read-only one
inline std::string dirName(const std::string& p) { size_t s = p.find_last_of('/'); return s == std::string::npos ? "" : p.substr(0, s); }
inline std::string baseName(const std::string& p) { return p.substr(p.find_last_of('/') + 1); }
// Every file below a folder, as relative paths.
inline void listTree(const std::string& root, const std::string& rel, std::vector<std::string>& out, int depth = 0)
{
    DIR* d = opendir((root + "/" + rel).c_str()); if (!d) return;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name; if (n == "." || n == "..") continue;
        const std::string r = rel.empty() ? n : rel + "/" + n;
        if (isDir(root + "/" + r)) { if (depth < 8) listTree(root, r, out, depth + 1); } else out.push_back(r);
    }
    closedir(d);
}

inline std::string hex(const uint8_t* d, size_t n) { static const char* h = "0123456789abcdef"; std::string s; for (size_t i = 0; i < n; ++i) { s += h[d[i] >> 4]; s += h[d[i] & 15]; } return s; }
inline std::string fmtSize(size_t b) { char t[32]; if (b >= 1000000) std::snprintf(t, sizeof t, "%.1f MB", b / 1e6); else std::snprintf(t, sizeof t, "%zu KB", std::max<size_t>(1, b / 1000)); return t; }
inline std::string upper(std::string s) { for (auto& c : s) c = (char)std::toupper((unsigned char)c); return s; }

// ---------------------------------------------------------------------------------------------
// Zip (central directory + puff inflate)
// ---------------------------------------------------------------------------------------------
struct ZipEntry { std::string name; int method; size_t csize, size, dataOff; };
inline bool readZip(const std::vector<uint8_t>& z, std::vector<ZipEntry>& out, std::string& err)
{
    auto u16 = [&](size_t o) { return (unsigned)z[o] | (unsigned)z[o + 1] << 8; };
    auto u32 = [&](size_t o) { return (size_t)u16(o) | (size_t)u16(o + 2) << 16; };
    if (z.size() < 22) { err = "Not a zip"; return false; }
    size_t e = std::string::npos;
    for (size_t i = z.size() - 22 + 1; i-- > (z.size() > 65557 ? z.size() - 65557 : 0);) if (u32(i) == 0x06054b50) { e = i; break; }
    if (e == std::string::npos) { err = "Not a zip"; return false; }
    size_t n = u16(e + 10), p = u32(e + 16);
    for (size_t k = 0; k < n; ++k) {
        if (p + 46 > z.size() || u32(p) != 0x02014b50) { err = "Damaged zip"; return false; }
        ZipEntry ze; ze.method = (int)u16(p + 10); ze.csize = u32(p + 20); ze.size = u32(p + 24);
        size_t nl = u16(p + 28), xl = u16(p + 30), cl = u16(p + 32), lho = u32(p + 42);
        ze.name.assign((const char*)&z[p + 46], nl);
        if (lho + 30 > z.size()) { err = "Damaged zip"; return false; }
        ze.dataOff = lho + 30 + u16(lho + 26) + u16(lho + 28);
        if (ze.dataOff + ze.csize > z.size()) { err = "Damaged zip"; return false; }
        out.push_back(ze); p += 46 + nl + xl + cl;
    }
    return true;
}
inline bool unzipEntry(const std::vector<uint8_t>& z, const ZipEntry& e, std::vector<uint8_t>& out)
{
    out.assign(e.size, 0);
    if (e.method == 0) { if (e.csize != e.size) return false; std::memcpy(out.data(), &z[e.dataOff], e.size); return true; }
    if (e.method != 8) return false;
    unsigned long dl = e.size, sl = e.csize;
    return puff(out.data(), &dl, &z[e.dataOff], &sl) == 0 && dl == e.size;
}

// ---------------------------------------------------------------------------------------------
// The store
// ---------------------------------------------------------------------------------------------
class Store {
public:
    // vst2Dir: the "VST2 Plugins" folder; ownFolder: this plugin's folder name inside it.
    void start(const std::string& vst2Dir, const std::string& ownFolder, Ui ui, Options opt = Options())
    {
        opt_ = std::move(opt);
        vst2_ = vst2Dir; own_ = ownFolder; ui_ = std::move(ui);
        const char* u = std::getenv("ECHOSCAPE_STORE_URL");
        base_ = u && *u ? u : ECHOSCAPE_STORE_BASE;
        if (base_.back() != '/') base_ += '/';
        run_ = true; thread_ = std::thread([this] { loop(); });
    }
    void stop() { { std::lock_guard<std::mutex> lk(m_); run_ = false; } cv_.notify_all(); if (thread_.joinable()) thread_.join(); if (job_.joinable()) job_.join(); }
    ~Store() { stop(); }
    // The launcher leaves with these: cancel() ends a download and lets no new file work begin; after that,
    // once writing() is false nothing on the drive is half done.
    void cancel() { run_ = false; cv_.notify_all(); }
    bool writing() const { return writing_.load() > 0; }
    bool busy() const { return jobBusy_.load() || writing(); }

    // Audio / UI thread: a parameter moved. Only atomics here.
    void press(int i, float v)
    {
        if (i == pView) view_.store((int)std::lround(v));
        else if (i == pPage) page_.store((int)std::lround(v));
        else if (i == pSelect) sel_.store((int)std::lround(v));
        else if ((i == pPrev || i == pNext || i == pRefresh || i == pDetAct || i == pDetRemove || (i >= pRowAct0 && i < pRowAct0 + kRows)) && v >= 0.5f) {
            int expected = -1; pending_.compare_exchange_strong(expected, i);
        } else return;
        dirty_.store(true); cv_.notify_all();
    }
    // The button that is waiting for a second tap to confirm, or -1.
    int armedBy() const { return armedBy_.load(); }
    // UI thread: the value text of a text parameter.
    std::string text(int i)
    {
        std::lock_guard<std::mutex> lk(tm_);
        return i >= 0 && i < kNumParams ? texts_[i] : std::string();
    }

private:
    // ---- texts and values the screen shows ----------------------------------------------
    void setText(int i, const std::string& s)
    {
        { std::lock_guard<std::mutex> lk(tm_); if (texts_[i] == s) return; texts_[i] = s; }
        flip_[i] = !flip_[i];
        if (ui_.setValue) ui_.setValue(i, flip_[i] ? 1.f : 0.f);   // a new value makes the MPC re-read the text
    }
    void setVal(int i, float v) { if (vals_[i] == v) return; vals_[i] = v; if (ui_.setValue) ui_.setValue(i, v); }

    // ---- catalog and drive ---------------------------------------------------------------
    bool loadCatalogText(const std::string& txt)
    {
        J cat; if (!parseJson(txt, cat) || cat["plugins"].t != J::Arr) return false;
        std::vector<Item> items;
        for (auto& p : cat["plugins"].a) {
            Item it; it.id = p["id"].str(); it.name = p["name"].str(it.id); it.kind = p["kind"].str("plugin"); it.category = p["category"].str();
            it.version = p["version"].str("1.0.0"); it.summary = p["summary"].str(); it.status = p["status"].str("available");
            it.folder = p["folder"].str(); it.url = p["download"]["url"].str(); it.sha256 = p["download"]["sha256"].str();
            it.size = (size_t)p["download"]["size"].num(); it.price = p["price"].str("free"); it.buy = p["buy"].str();
            if (it.folder.empty()) it.folder = "ECHOSCAPE - VST - " + it.name;
            // only MPC hardware builds are useful here
            bool hw = p["builds"].t != J::Arr; for (auto& b : p["builds"].a) if (b.str().compare(0, 4, "mpc-") == 0) hw = true;
            if (!hw && it.status == "available") continue;
            for (int k = 0; k < kNumThumbs; ++k) if (it.id == kThumbIds[k]) it.thumb = k + 2;
            items.push_back(it);
        }
        for (const char* key : { "skins", "presetPacks" }) {
            if (cat[key].t != J::Arr) continue;
            for (auto& p : cat[key].a) {
                Item it; it.id = p["id"].str(); it.name = p["name"].str(it.id); it.type = p["type"].str(std::string(key) == "skins" ? "skin" : "preset");
                it.kind = it.type == "skin" ? "skin" : "presets"; it.instrument = p["instrument"].str(it.name); it.category = p["vendor"].str(p["for"].str());
                it.version = p["version"].str("1.0.0"); it.summary = p["summary"].str(); it.status = p["status"].str("available");
                it.url = p["download"]["url"].str(); it.sha256 = p["download"]["sha256"].str(); it.size = (size_t)p["download"]["size"].num();
                it.tMode = p["target"]["mode"].str("folder"); it.tFolder = p["target"]["folder"].str(); it.tPath = p["target"]["path"].str();
                it.tPlugin = p["target"]["plugin"].str(); it.price = p["price"].str("free");
                for (int k = 0; k < kNumThumbs; ++k) if (it.id == kThumbIds[k]) it.thumb = k + 2;
                // one thumbnail per device: a preset pack without its own frame shows its instrument's skin thumbnail
                if (it.thumb == 1 && it.id.compare(0, 8, "presets-") == 0) {
                    const std::string skinId = "skin-" + it.id.substr(8);
                    for (int k = 0; k < kNumThumbs; ++k) if (skinId == kThumbIds[k]) it.thumb = k + 2;
                }
                items.push_back(it);
            }
        }
        if (cat["controllers"].t == J::Arr) for (auto& p : cat["controllers"].a) {
            Item it; it.id = p["id"].str(); it.name = p["name"].str(it.id); it.type = it.kind = "controller"; it.tMode = "devices";
            it.version = p["version"].str("1.0.0"); it.summary = p["summary"].str(); it.status = p["status"].str("available");
            it.url = p["download"]["url"].str(); it.sha256 = p["download"]["sha256"].str(); it.size = (size_t)p["download"]["size"].num();
            it.category = cmpBeta(it.version) ? "Beta" : "";
            for (int k = 0; k < kNumThumbs; ++k) if (it.id == kThumbIds[k]) it.thumb = k + 2;
            items.push_back(it);
        }
        if (items.empty()) return false;
        std::lock_guard<std::mutex> lk(dm_); items_ = std::move(items); return true;
    }
    void scanDrive()
    {
        { std::lock_guard<std::mutex> lk(fm_); dirs_.clear(); walked_ = false; }   // folders may have come or gone
        std::vector<std::pair<std::string, std::string>> found;   // folder, version
        std::vector<std::pair<std::string, std::string>> names;   // folder, name
        if (DIR* d = opendir(vst2_.c_str())) {
            while (dirent* e = readdir(d)) {
                std::string n = e->d_name; if (n.empty() || n[0] == '.') continue;
                std::string pj; if (!readFile(vst2_ + "/" + n + "/plugin.json", pj)) continue;
                J j; if (!parseJson(pj, j)) continue;
                if (upper(j["manufacturer"].str()) != "ECHOSCAPE" && n.compare(0, 18, "ECHOSCAPE - VST - ") != 0) continue;
                found.push_back({n, j["version"].str("0")}); names.push_back({n, j["name"].str(n)});
            }
            closedir(d);
        }
        std::vector<Item> packs; { std::lock_guard<std::mutex> lk(dm_); for (auto& it : items_) if (it.type != "plugin") packs.push_back(it); }
        for (auto& it : packs) locatePack(it);          // file system work outside the lock
        writeReport(packs);
        std::lock_guard<std::mutex> lk(dm_);
        for (auto& it : items_) {
            if (it.type != "plugin") { for (auto& pk : packs) if (pk.id == it.id) { it.where = pk.where; it.factory = pk.factory; it.writable = pk.writable; it.hasBackup = pk.hasBackup; it.installed = pk.installed; it.instVersion = pk.instVersion; } continue; }
            it.installed = false; it.instVersion.clear(); for (auto& f : found) if (f.first == it.folder) { it.installed = true; it.instVersion = f.second; }
        }
        // ECHOSCAPE folders that the catalog no longer lists still show under INSTALLED
        for (size_t k = 0; k < found.size(); ++k) {
            bool known = false; for (auto& it : items_) if (it.folder == found[k].first) known = true;
            if (known) continue;
            Item it; it.id = found[k].first; it.name = names[k].second; it.folder = found[k].first; it.status = "local";
            it.installed = true; it.instVersion = found[k].second; it.version = found[k].second; it.summary = "Installed on this drive.";
            items_.push_back(it);
        }
    }
    // ---- skins and preset packs -----------------------------------------------------------
    // Where to look for an instrument's folder: this drive's top folder, every mounted drive, the MPC's own
    // content folders, plus ECHOSCAPE_STORE_SEARCH (":"-separated, for tests).
    std::vector<std::string> searchRoots()
    {
        std::vector<std::string> r;
        auto add = [&](const std::string& p) { if (isDir(p) && std::find(r.begin(), r.end(), p) == r.end()) r.push_back(p); };
        if (const char* e = std::getenv("ECHOSCAPE_STORE_SEARCH")) { std::string s = e, cur; for (char c : s + ":") { if (c == ':') { if (!cur.empty()) add(cur); cur.clear(); } else cur += c; } }
        add(vst2_.substr(0, vst2_.find_last_of('/')));
        const char* tm = std::getenv("ECHOSCAPE_MEDIA");   // tests: one folder in place of the real mounts
        for (const std::string m : tm ? std::vector<std::string>{ tm } : std::vector<std::string>{ "/media", "/mnt", "/run/media" })
            if (DIR* d = opendir(m.c_str())) { while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n[0] != '.') add(m + "/" + n); } closedir(d); }
        // Second-generation MPCs: /nvme (Live III) or /storage (One, Key 37) is the internal user drive, /synths is
        // Akai's own read-only drive with the factory instruments. First generation: /sdcard.
        if (!tm) for (const char* m : { "/nvme", "/storage", "/sdcard", "/content", "/synths" }) add(m);
        for (const char* m : { "/usr/share/Akai", "/opt/Akai", "/Akai" }) add(m);
        return r;
    }
    // One walk over the drives serves every pack of a scan: dirs_ keeps every folder seen with each name. The places
    // where the MPC keeps instruments are read first, so a drive full of samples can't use up the budget before them.
    std::vector<std::string> findAll(const std::string& name)
    {
        std::lock_guard<std::mutex> lk(fm_);
        if (!walked_) {
            walked_ = true; roots_ = searchRoots(); std::set<std::string> seen;
            auto walk = [&](std::vector<std::pair<std::string, int>> q, int maxDepth, int budget) {
                for (size_t i = 0; i < q.size() && budget > 0 && run_; ++i) {
                    const std::string at = q[i].first; const int depth = q[i].second;
                    DIR* d = opendir(at.c_str()); if (!d) continue;
                    while (dirent* e = readdir(d)) {
                        std::string n = e->d_name; if (n.empty() || n[0] == '.' || --budget <= 0) continue;
                        const std::string p = at + "/" + n;
                        if (!isDir(p)) continue;
                        if (seen.insert(p).second) dirs_[lower(n)].push_back(p);
                        if (depth < maxDepth && n != "Plugin Skins" && n != kBackup) q.push_back({ p, depth + 1 });
                    }
                    closedir(d);
                }
            };
            std::vector<std::pair<std::string, int>> own, all;
            for (auto& r : roots_) { all.push_back({ r, 0 }); for (const char* k : { "/Synths", "/Content/Synths", "/MPC Documents/Synths", "/Force Documents/Synths", "/VST2 Plugins" }) own.push_back({ r + k, 0 }); }
            walk(own, 1, 20000); walk(all, 5, 30000);
        }
        auto hit = dirs_.find(lower(name)); std::vector<std::string> v;
        if (hit != dirs_.end()) for (auto& p : hit->second) if (isDir(p)) v.push_back(p);
        return v;
    }
    std::string findFolder(const std::string& name)   // preset packs: a writable folder if there is one; never our skin copies
    {
        std::string first;
        for (auto& p : findAll(name)) { if (isFile(p + "/" + kCopyMark)) continue; if (access(p.c_str(), W_OK) == 0) return p; if (first.empty()) first = p; }
        return first;
    }
    // Where the MPC looks for skins (mpc-sdk, skin-locations.md): it uses the FIRST "Plugin Skins" folder it finds and never
    // merges two. It goes through the "Synths" folders in order of their path, then the "VST2 Plugins" folders. Inside one,
    // <type>/<folder> comes before <folder>. Returns the rank (0 Synths, 1 VST2 Plugins, 2 the MPC does not look there).
    int skinRank(const std::string& p, std::string& location)
    {
        location = dirName(p); const std::string t = baseName(location);
        if (t == "Instruments" || t == "Insert Effects") location = dirName(location);
        const std::string kind = baseName(location), root = dirName(location), up = dirName(root), rb = baseName(root);
        auto isRoot = [&](const std::string& r) { return std::find(roots_.begin(), roots_.end(), r) != roots_.end(); };
        if (kind == "Synths" && (isRoot(root) || (isRoot(up) && (rb == "Content" || rb == "MPC Documents" || rb == "Force Documents")))) return 0;
        return kind == "VST2 Plugins" && isRoot(root) ? 1 : 2;
    }
    // Finds the skin folder the MPC reads. If that one is on a read-only drive, "where" becomes the place for a copy that
    // the MPC finds before it: the same folder in the Synths folder of a writable drive.
    void locateSkin(Item& it)
    {
        it.where.clear(); it.factory.clear(); it.writable = true;
        struct Place { int rank; std::string loc, p; bool ours, rw; };
        std::vector<Place> v;
        for (auto& p : findAll(it.tFolder)) {
            if (!isDir(p + "/" + it.tPath)) continue;
            Place c; c.p = p; { std::lock_guard<std::mutex> lk(fm_); c.rank = skinRank(p, c.loc); }
            c.ours = isFile(p + "/" + kCopyMark); c.rw = access(p.c_str(), W_OK) == 0; v.push_back(c);
        }
        std::stable_sort(v.begin(), v.end(), [](const Place& a, const Place& b) {
            return a.rank != b.rank ? a.rank < b.rank : a.loc != b.loc ? a.loc < b.loc : a.p.size() > b.p.size(); });
        const Place* real = nullptr; for (auto& c : v) if (!c.ours) { real = &c; break; }
        if (!real) return;                                                    // not on this MPC (or its drive is unplugged)
        const Place& now = v[0];
        if (now.ours) { it.where = now.p; it.factory = real->p; it.writable = now.rw; return; }
        it.where = now.p; it.writable = now.rw;
        if (now.rw || now.rank > 1) return;
        const std::string t = baseName(dirName(now.p)), sub = t == "Synths" || t == "VST2 Plugins" ? "" : t + "/";
        const std::string mine = dirName(vst2_); std::vector<std::string> roots; { std::lock_guard<std::mutex> lk(fm_); roots = roots_; }
        auto good = [&](const std::string& r) { return access(r.c_str(), W_OK) == 0 && (now.rank == 1 || r + "/Synths" < now.loc); };
        std::string to;                                                       // a Synths folder that exists already is best
        if (isDir(mine + "/Synths") && good(mine)) to = mine;
        for (auto& r : roots) if (to.empty() && isDir(r + "/Synths") && access((r + "/Synths").c_str(), W_OK) == 0 && good(r)) to = r;
        if (to.empty() && good(mine)) to = mine;
        if (to.empty()) return;                                               // stays READ-ONLY
        it.factory = now.p; it.where = to + "/Synths/" + sub + baseName(now.p); it.writable = true;
    }
    // Layouts can use files of shared folders next to the instrument's own ("../../Generic/..."): the copy needs them too.
    std::string copyShared(const std::string& from, const std::string& skins, const std::string& to)
    {
        std::vector<std::string> files, names; listTree(skins, "", files);
        for (auto& f : files) {
            if (f.size() < 5 || lower(f.substr(f.size() - 5)) != ".json") continue;
            std::string t; if (!readFile(skins + "/" + f, t)) continue;
            for (size_t p = 0; (p = t.find("\"../../", p)) != std::string::npos; ) {
                p += 7; const size_t e = t.find_first_of("/\"", p); if (e == std::string::npos || t[e] != '/') continue;
                const std::string n = t.substr(p, e - p);
                if (!n.empty() && n[0] != '.' && std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
            }
        }
        for (auto& n : names) {
            const std::string a = dirName(from) + "/" + n, b = dirName(to) + "/" + n;
            if (!isDir(a) || a == b) continue;
            std::vector<std::string> fs; listTree(a, "", fs);
            const bool fresh = !isDir(b);
            for (auto& f : fs) if (!isFile(b + "/" + f) && !copyFile(a + "/" + f, b + "/" + f)) return "Could not copy the shared files (is the drive full?)";
            if (fresh) { const std::string m = "{\"by\":\"ECHOSCAPE Plugin Store (MPC)\",\"shared\":true}"; writeFileAtomic(b + "/" + kCopyMark, (const uint8_t*)m.data(), m.size()); }
        }
        return "";
    }
    // Builds a complete copy of the factory skin next to the place it goes to. The skin is written into it, then finishCopy puts it in place.
    std::string startCopy(const Item& it, std::string& dest, size_t extra)
    {
        const std::string from = it.factory + "/" + it.tPath; std::vector<std::string> files; listTree(from, "", files);
        if (files.empty()) return "The factory skin of " + it.instrument + " can't be read.";
        double need = (double)extra + 8e6; struct stat st; for (auto& f : files) if (stat((from + "/" + f).c_str(), &st) == 0) need += (double)st.st_size + 32768;
        if (!mkdirs(it.where)) return "Could not make a folder in " + dirName(it.where) + ".";
        struct statvfs fsv; if (statvfs(it.where.c_str(), &fsv) == 0 && (double)fsv.f_bavail * (double)fsv.f_frsize < need) { rmdir(it.where.c_str()); return "Not enough space: " + it.instrument + " needs " + fmtSize((size_t)need) + " free."; }
        dest = it.where + "/" + it.tPath + ".new"; removeTree(dest);
        for (auto& f : files) if (!copyFile(from + "/" + f, dest + "/" + f)) { dropNew(it, dest); return "Could not copy the factory skin of " + it.instrument + " (is the drive full?)"; }
        const std::string e = copyShared(it.factory, from, it.where); if (!e.empty()) dropNew(it, dest);
        return e;
    }
    // A folder with only a few images hides the complete factory skin, because the MPC never merges two folders. Add what is missing.
    std::string fillGaps(const Item& it, const std::string& dest)
    {
        if (isFile(dest + "/TUI.json")) return "";
        for (auto& p : findAll(it.tFolder)) {
            const std::string from = p + "/" + it.tPath; if (p == it.where || isFile(p + "/" + kCopyMark) || !isFile(from + "/TUI.json")) continue;
            std::vector<std::string> files; listTree(from, "", files);
            for (auto& f : files) if (!isFile(dest + "/" + f) && !copyFile(from + "/" + f, dest + "/" + f)) return "Could not copy the factory skin (is the drive full?)";
            return copyShared(p, from, it.where);
        }
        return "";
    }
    void dropNew(const Item& it, const std::string& dest) { removeTree(dest); rmdir(it.where.c_str()); }
    std::string finishCopy(const Item& it, const std::string& dest, const std::string& mark)
    {
        const std::string now = it.where + "/" + it.tPath;
        if (!writeFileAtomic(it.where + "/" + kCopyMark, (const uint8_t*)mark.data(), mark.size())) { dropNew(it, dest); return "Could not write to the drive."; }
        removeTree(now);
        return std::rename(dest.c_str(), now.c_str()) == 0 ? "" : "Could not put the new skin in place.";
    }
    // RESTORE of a copy: without it the MPC reads its own factory folder again. Shared folders go with the last copy.
    std::string dropCopy(const Item& it)
    {
        removeTree(it.where + "/" + it.tPath); if (isDir(it.where + "/" + it.tPath)) return "Could not remove the skin's copy.";
        std::remove((it.where + "/" + kCopyMark).c_str()); rmdir(it.where.c_str());
        const std::string dir = dirName(it.where); std::vector<std::string> shared; bool more = false;
        if (DIR* d = opendir(dir.c_str())) {
            while (dirent* e = readdir(d)) {
                const std::string p = dir + "/" + e->d_name; std::string m; J j;
                if (e->d_name[0] == '.' || !readFile(p + "/" + kCopyMark, m) || !parseJson(m, j)) continue;
                if (j["shared"].t != J::Null) shared.push_back(p); else more = true;
            }
            closedir(d);
        }
        if (!more) for (auto& p : shared) removeTree(p);
        return "";
    }
    // A text file next to the catalog cache that says where each instrument's skin was found: for finding faults on an MPC.
    void writeReport(const std::vector<Item>& packs)
    {
        std::string o = "ECHOSCAPE Plugin Store: where skins go on this MPC\n\nThis store: " + vst2_ + "\nDrives searched:\n";
        { std::lock_guard<std::mutex> lk(fm_); for (auto& r : roots_) o += "  " + r + (access(r.c_str(), W_OK) == 0 ? "" : "  (read-only)") + (isDir(r + "/Synths") ? "  has Synths" : "") + "\n"; }
        std::set<std::string> done;
        for (auto& it : packs) if (it.type == "skin" && done.insert(it.tFolder).second) {
            o += "\n" + it.tFolder + "\n";
            for (auto& p : findAll(it.tFolder)) o += "  found: " + p + (access(p.c_str(), W_OK) == 0 ? "" : "  (read-only)") + (isFile(p + "/" + kCopyMark) ? "  (store's copy)" : "") + (isFile(p + "/Plugin Skins/TUI.json") ? "" : "  (no TUI.json)") + "\n";
            o += it.where.empty() ? "  -> not found\n" : "  -> skins go to: " + it.where + (it.writable ? "\n" : "  (read-only)\n");
        }
        { const std::string d = documents(); o += "\nMIDI controller scripts\n  " + (d.empty() ? std::string("-> no MPC Documents folder found on the internal drive") : "-> go to: " + d + "/Devices") + "\n"; }
        const std::string f = (opt_.cacheFile.empty() ? vst2_ + "/" + own_ + "/Content" : dirName(opt_.cacheFile)) + "/skins-report.txt";
        std::string old; if (!readFile(f, old) || old != o) writeFileAtomic(f, (const uint8_t*)o.data(), o.size());
    }
    static bool cmpBeta(const std::string& version) { return Item::cmpVer(version, "1.0.0") < 0; }
    // MPC reads controller scripts only from Devices in the documents folder on its INTERNAL drive, never from an SD card or USB
    // drive. The internal drive is /nvme on the Live III and XL, /storage on the One+, One G2 and Key 37 G2, and below /data or
    // /sdcard on others. ECHOSCAPE_INTERNAL (":"-separated) replaces the list in tests.
    std::string documents()
    {
        std::vector<std::string> roots; const char* e = std::getenv("ECHOSCAPE_INTERNAL");
        if (e) { std::string s = e, cur; for (char c : s + ":") { if (c == ':') { if (!cur.empty()) roots.push_back(cur); cur.clear(); } else cur += c; } }
        else if (!std::getenv("ECHOSCAPE_MEDIA")) roots = { "/nvme", "/storage", "/data/UserData", "/data", "/sdcard" };
        std::string first;
        for (auto& r : roots) for (const char* n : { "/MPC Documents", "/Force Documents" }) {
            const std::string p = r + n; if (!isDir(p)) continue;
            const std::string d = p + "/Devices";
            if (access((isDir(d) ? d : p).c_str(), W_OK) == 0) return p;
            if (first.empty()) first = p;
        }
        return first;
    }
    // the folder a pack's files go into
    std::string packDest(const Item& it)
    {
        if (it.tMode == "folder") return it.where.empty() ? "" : it.where + (it.tPath.empty() ? "" : "/" + it.tPath);
        if (it.tMode == "devices") return it.where;
        if (it.tMode == "plugin") {
            std::string folder; { std::lock_guard<std::mutex> lk(dm_); for (auto& p : items_) if (p.id == it.tPlugin) folder = p.folder; }
            return folder.empty() ? "" : vst2_ + "/" + folder + (it.tPath.empty() ? "" : "/" + it.tPath);
        }
        return vst2_.substr(0, vst2_.find_last_of('/')) + (it.tPath.empty() ? "" : "/" + it.tPath);
    }
    std::string markerOf(const Item& it)
    {
        if (it.type == "skin") return it.where + "/" + (it.factory.empty() ? std::string(kBackup) + "/skin.json" : std::string(kCopyMark));
        const std::string d = packDest(it); if (d.empty()) return "";
        return d + (it.type == "controller" ? "/Devices/ECHOSCAPE/" + it.id : std::string()) + "/.echoscape-" + it.id + ".json";
    }
    void locatePack(Item& it)
    {
        it.installed = false; it.instVersion.clear(); it.hasBackup = false; it.writable = true;
        if (it.type == "skin" && it.tMode == "folder") locateSkin(it);
        else if (it.type == "controller") {
            it.where = documents(); const std::string d = it.where + "/Devices";
            it.writable = access((isDir(d) ? d : it.where).c_str(), W_OK) == 0;
        }
        else { it.where = it.tMode == "folder" ? findFolder(it.tFolder) : packDest(it); it.writable = access(it.where.c_str(), W_OK) == 0; }
        if (it.where.empty()) return;
        if (it.type == "skin") it.hasBackup = isFile(it.where + "/" + (it.factory.empty() ? std::string(kBackup) + "/backup.json" : std::string(kCopyMark)));
        std::string m; J j;
        if (readFile(markerOf(it), m) && parseJson(m, j) && j["id"].str() == it.id) { it.installed = true; it.instVersion = j["version"].str("0"); }
    }
    // Puts the factory files of a backup (backup.json) back and deletes the files the skin added.
    std::string putFactoryBack(const Item& it, J& j)
    {
        const std::string dest = it.where + "/" + (j["folder"].str().empty() ? std::string("Plugin Skins") : j["folder"].str());
        for (auto& r : j["saved"].a) if (!copyFile(it.where + "/" + kBackup + "/" + r.str(), dest + "/" + r.str())) return "Could not restore " + r.str();
        for (auto& r : j["added"].a) std::remove((dest + "/" + r.str()).c_str());
        std::remove((it.where + "/" + kBackup + "/skin.json").c_str());
        return "";
    }
    // Before a skin is written: if another skin is on now, put the factory files back first, so nothing of it stays
    // behind. Then save every factory file the new skin replaces. A file already listed in the backup is never saved
    // again (it may hold a skin by now); files an earlier skin did not touch are added to the backup.
    std::string keepFactoryFiles(const Item& it, const std::string& dest, const std::vector<std::string>& rels)
    {
        const std::string dir = it.where + "/" + kBackup;
        std::string bj, m; J j, mj; std::vector<std::string> saved, added; std::set<std::string> known;
        const bool had = isFile(dir + "/backup.json");
        if (had) {
            if (!readFile(dir + "/backup.json", bj) || !parseJson(bj, j) || j["saved"].t != J::Arr) return "The factory backup of " + it.instrument + " can't be read. Install this skin from a computer.";
            for (auto& r : j["saved"].a) { saved.push_back(r.str()); known.insert(r.str()); }
            for (auto& r : j["added"].a) { added.push_back(r.str()); known.insert(r.str()); }
            if (isFile(dir + "/skin.json") && !(readFile(dir + "/skin.json", m) && parseJson(m, mj) && mj["id"].str() == it.id)) {
                const std::string e = putFactoryBack(it, j); if (!e.empty()) return e;
            }
        }
        bool fresh = !had;
        for (auto& r : rels) {
            if (known.count(r)) continue;
            fresh = true;
            const std::string f = dest + "/" + r;
            if (!isFile(f)) { added.push_back(r); continue; }
            if (!copyFile(f, dir + "/" + r)) return "Could not back up " + r + " (is the drive full or read-only?)";
            saved.push_back(r);
        }
        if (!fresh) return "";
        auto arr = [](const std::vector<std::string>& v) { std::string o; for (auto& r : v) o += std::string(o.empty() ? "" : ",") + "\"" + jsonEsc(r) + "\""; return "[" + o + "]"; };
        const std::string out = "{\"by\":\"ECHOSCAPE Plugin Store (MPC)\",\"folder\":\"" + jsonEsc(it.tPath) + "\",\"saved\":" + arr(saved) + ",\"added\":" + arr(added) + "}";
        return writeFileAtomic(dir + "/backup.json", (const uint8_t*)out.data(), out.size()) ? "" : "Could not write the backup.";
    }
    std::string writePack(const Item& it, const std::vector<uint8_t>& zip)
    {
        std::vector<ZipEntry> es; std::string err;
        if (!readZip(zip, es, err)) return err;
        const bool skin = it.type == "skin", ctl = it.type == "controller";
        const std::string mine = "Devices/ECHOSCAPE/" + it.id + "/";
        if (ctl) {   // INSTALL.txt is for people who copy the files by hand
            es.erase(std::remove_if(es.begin(), es.end(), [](const ZipEntry& e) { return e.name == "INSTALL.txt"; }), es.end());
            if (es.empty()) return "The zip was empty.";
        }
        const std::string prefix = skin ? "Plugin Skins/" : ""; std::string dest = packDest(it);
        const bool copy = skin && !it.factory.empty();
        if (dest.empty()) return "Could not find where this goes.";
        std::vector<std::string> rels;
        for (auto& e : es) {
            if (e.name.back() == '/') continue;
            if (e.name.compare(0, prefix.size(), prefix) != 0) return "Unexpected file in the zip: " + e.name;
            std::string rel = e.name.substr(prefix.size());
            if (rel.find("..") != std::string::npos || rel.empty() || rel[0] == '/' || rel.find('\\') != std::string::npos) return "Unsafe path in the zip.";
            if (ctl && rel.compare(0, mine.size(), mine) != 0) return "Unexpected file in the zip: " + rel;
            rels.push_back(rel);
        }
        if (copy) { size_t extra = 0; for (auto& e : es) extra += e.size; const std::string e = startCopy(it, dest, extra); if (!e.empty()) return e; }
        else if (skin) { std::string e = fillGaps(it, dest); if (e.empty()) e = keepFactoryFiles(it, dest, rels); if (!e.empty()) return e; }
        std::vector<uint8_t> data; size_t k = 0; std::string list;
        for (auto& e : es) {
            if (e.name.back() == '/') continue;
            const std::string& rel = rels[k++];
            if (!unzipEntry(zip, e, data)) { if (copy) dropNew(it, dest); return "Could not unpack " + rel; }
            if (ctl && rel.size() > 4 && rel.compare(rel.size() - 4, 4, ".ini") == 0) {   // people edit the port name in the .ini: keep theirs
                std::string had; const std::string f = dest + "/" + rel;
                if (readFile(f, had) && had != std::string(data.begin(), data.end())) { if (!copyFile(f, f + ".old")) return "Could not write to the drive (is it full?)"; list += std::string(list.empty() ? "" : ",") + "\"" + jsonEsc(rel + ".old") + "\""; }
            }
            if (!writeFileAtomic(dest + "/" + rel, data.data(), data.size())) { if (copy) dropNew(it, dest); return "Could not write to " + (skin ? it.instrument : std::string("the drive")) + " (is it full or read-only?)"; }
            if (!skin) list += std::string(list.empty() ? "" : ",") + "\"" + jsonEsc(rel) + "\"";
        }
        const std::string mk = "{\"id\":\"" + jsonEsc(it.id) + "\",\"version\":\"" + jsonEsc(it.version) + "\",\"files\":[" + list + "]}";
        if (copy) { const std::string e = finishCopy(it, dest, mk); if (!e.empty()) return e; }
        else if (!writeFileAtomic(markerOf(it), (const uint8_t*)mk.data(), mk.size()) && ctl) return "Could not write to the drive (is it full?)";
        sync();
        return "";
    }
    // skins: put the factory files back; preset packs: delete the pack's files
    std::string undoPack(const Item& it)
    {
        if (it.type == "skin" && !it.factory.empty()) {
            const std::string e = dropCopy(it); if (!e.empty()) return e;
        } else if (it.type == "skin") {
            std::string bj; J j;
            if (!readFile(it.where + "/" + kBackup + "/backup.json", bj) || !parseJson(bj, j)) return "No factory backup in " + it.instrument + "'s folder.";
            const std::string e = putFactoryBack(it, j); if (!e.empty()) return e;
        } else {
            std::string m; J j; const std::string d = packDest(it);
            if (!readFile(markerOf(it), m) || !parseJson(m, j)) return "This pack is not on the drive.";
            for (auto& r : j["files"].a) std::remove((d + "/" + r.str()).c_str());
            std::remove(markerOf(it).c_str());
            if (it.type == "controller") { rmdir((d + "/Devices/ECHOSCAPE/" + it.id).c_str()); rmdir((d + "/Devices/ECHOSCAPE").c_str()); }   // only if empty
        }
        sync(); return "";
    }

    bool refreshCatalog()
    {
        { std::lock_guard<std::recursive_mutex> rl(rm_); setText(pStatus, "CONNECTING..."); setVal(pOnline, 0); }
        HttpResult r = httpsGet(base_ + "catalog.json");
        bool ok = r.error.empty() && loadCatalogText(std::string(r.body.begin(), r.body.end()));
        const std::string cache = opt_.cacheFile.empty() ? vst2_ + "/" + own_ + "/Content/catalog-cache.json" : opt_.cacheFile;
        if (ok) { writeFileAtomic(cache, r.body.data(), r.body.size()); online_ = true; }
        else {
            online_ = false; std::string txt;
            if (readFile(cache, txt) && loadCatalogText(txt)) note_ = "Offline: showing the last catalog. " + r.error;
            else note_ = r.error.empty() ? "The catalog could not be read." : r.error;
        }
        scanDrive();
        return ok;
    }

    // ---- views ----------------------------------------------------------------------------
    std::vector<Item> visible()
    {
        std::lock_guard<std::mutex> lk(dm_); std::vector<Item> v;
        const int view = view_.load();
        for (auto& it : items_) {
            if (view == vDiscover && it.type != "plugin") continue;
            if (view == vSkins && it.type != "skin") continue;
            if (view == vPresets && it.type != "preset") continue;
            if (view == vControllers && it.type != "controller") continue;
            if (view == vInstalled && !it.installed) continue;
            if (view == vUpdates && !it.update()) continue;
            if (it.id == "plugin-store" && view == vDiscover && it.installed && !it.update()) continue;   // don't sell the store to itself
            v.push_back(it);
        }
        std::stable_sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return (a.status == "coming-soon") < (b.status == "coming-soon"); });
        // skins: instruments and effects found on this MPC first, all styles of one next to each other
        if (view == vSkins) std::stable_sort(v.begin(), v.end(), [](const Item& a, const Item& b) {
            const int na = a.where.empty() ? 2 : a.writable ? 0 : 1, nb = b.where.empty() ? 2 : b.writable ? 0 : 1;
            return na != nb ? na < nb : lower(a.instrument) < lower(b.instrument); });
        return v;
    }
    int stateOf(const Item& it)
    {
        if (busyId_ == it.id) return stWorking;
        if (it.status == "coming-soon") return stSoon;
        if (it.type != "plugin" && (it.where.empty() || !it.writable)) return stSoon;   // instrument / plugin not found here
        if (it.update()) return stUpdate;
        if (it.installed) return stInstalled;
        if (it.paid()) return stGet;
        return it.available() ? stInstall : stSoon;
    }
    std::string caption(const Item& it, int st)
    {
        switch (st) {
            case stWorking: return busyText_;
            case stSoon: return it.type == "plugin" || it.status == "coming-soon" ? "SOON" : (it.where.empty() ? "NOT FOUND" : "READ-ONLY");
            case stUpdate: return "UPDATE " + it.version;
            case stInstalled: return it.type == "plugin" ? "INSTALLED" : "REINSTALL";
            case stGet: return "GET IT";
            default: return armId_ == it.id ? "TAP AGAIN" : "INSTALL";
        }
    }
    static std::vector<std::string> wrap(const std::string& s, size_t width, size_t lines)
    {
        std::vector<std::string> out; std::string cur, word;
        auto flush = [&]() { if (!word.empty()) { if (!cur.empty() && cur.size() + 1 + word.size() > width) { out.push_back(cur); cur.clear(); } cur += (cur.empty() ? "" : " ") + word; word.clear(); } };
        for (char c : s) { if (c == ' ' || c == '\n') flush(); else word += c; }
        flush(); if (!cur.empty()) out.push_back(cur);
        if (out.size() > lines) { out.resize(lines); std::string& l = out.back(); if (l.size() > width - 1) l.resize(width - 1); l += "..."; }
        while (out.size() < lines) out.push_back("");
        return out;
    }
    void render()
    {
        std::lock_guard<std::recursive_mutex> rl(rm_);
        std::vector<Item> v = visible();
        const int pages = std::max(1, (int)((v.size() + kRows - 1) / kRows));
        int page = std::min(std::max(0, page_.load()), pages - 1);
        if (page != page_.load()) { page_.store(page); setVal(pPage, (float)page); }
        char b[96];
        std::snprintf(b, sizeof b, "%d / %d", page + 1, pages); setText(pPageTxt, b);
        int updates = 0; { std::lock_guard<std::mutex> lk(dm_); for (auto& it : items_) if (it.update()) ++updates; }
        setText(pUpdTxt, updates ? std::to_string(updates) : "");
        int avail = 0, nsk = 0, npk = 0, nct = 0; { std::lock_guard<std::mutex> lk(dm_); for (auto& it : items_) if (it.available()) { if (it.type == "skin") ++nsk; else if (it.type == "preset") ++npk; else if (it.type == "controller") ++nct; else ++avail; } }
        const int vw = view_.load();
        if (vw == vSkins) std::snprintf(b, sizeof b, "%s · %d SKINS", online_ ? "ONLINE" : "OFFLINE", nsk);
        else if (vw == vPresets) std::snprintf(b, sizeof b, "%s · %d PACKS", online_ ? "ONLINE" : "OFFLINE", npk);
        else if (vw == vControllers) std::snprintf(b, sizeof b, "%s · %d SCRIPTS", online_ ? "ONLINE" : "OFFLINE", nct);
        else std::snprintf(b, sizeof b, "%s · %d PLUGINS", online_ ? "ONLINE" : "OFFLINE", avail);
        setText(pStatus, b);
        setVal(pOnline, online_ ? 1.f : 0.f);
        for (int r = 0; r < kRows; ++r) {
            const size_t k = (size_t)(page * kRows + r);
            if (k >= v.size()) { setVal(pRowState0 + r, stHidden); setVal(pRowThumb0 + r, 0); setText(pRowName0 + r, " "); setText(pRowInfo0 + r, " "); setText(pRowAct0 + r, " "); continue; }
            const Item& it = v[k]; const int st = stateOf(it);
            std::string kind = it.kind.empty() ? "" : (char)std::toupper((unsigned char)it.kind[0]) + it.kind.substr(1);
            std::string info = kind + "  ·  v" + (it.installed && it.update() ? it.instVersion + " > " + it.version : it.version);
            if (it.size) info += "  ·  " + fmtSize(it.size);
            if ((it.type == "plugin" || it.type == "controller") && !it.category.empty() && upper(it.category) != upper(it.kind)) info += "  ·  " + it.category;
            setText(pRowName0 + r, it.name); setText(pRowInfo0 + r, info); setText(pRowAct0 + r, caption(it, st));
            setVal(pRowState0 + r, (float)st); setVal(pRowThumb0 + r, (float)it.thumb);
        }
        // detail panel: the selected row (or the first one)
        int sel = std::min(std::max(0, sel_.load()), kRows - 1);
        size_t k = (size_t)(page * kRows + sel); if (k >= v.size()) k = (size_t)page * kRows;
        if (k < v.size()) {
            const Item& it = v[k]; const int st = stateOf(it);
            detId_ = it.id;
            setVal(pDetThumb, (float)it.thumb); setText(pDetName, it.name);
            std::string meta = it.installed ? "On this drive: v" + it.instVersion : "Not on this drive";
            if (it.available()) meta += "   ·   Latest: v" + it.version;
            std::string sum = it.summary;
            if (it.type == "skin") {
                meta = it.where.empty() ? it.instrument + " not found on this MPC" : !it.writable ? it.instrument + " is read-only here"
                     : (it.installed ? "Skin v" + it.instVersion + " on " + it.instrument : "Found " + it.instrument) + (it.hasBackup && it.factory.empty() ? " · backup kept" : "");
                sum = it.where.empty() ? "Install " + it.instrument + " first, or install this skin from a computer with the ECHOSCAPE store."
                    : !it.factory.empty() ? "The factory skin is on a locked drive and stays as it is. The skin goes on a copy, and RESTORE removes it. Restart the MPC to see changes."
                    : "! Only install if your factory " + it.instrument + " skin is backed up. Replaced files are also saved in '" + kBackup + "'.";
            } else if (it.type == "controller") {
                meta = it.where.empty() ? "MPC's internal drive was not found" : !it.writable ? "MPC's internal drive is read-only"
                     : it.installed ? "On this MPC: v" + it.instVersion + "   ·   Latest: v" + it.version : "Goes on MPC's internal drive";
            } else if (it.type == "preset") {
                if (it.where.empty()) meta = "Needs " + (it.tPlugin.empty() ? std::string("its plugin") : it.tPlugin) + " on this drive";
            }
            setText(pDetMeta, meta);
            auto lines = wrap(sum, 36, 4);
            for (int i = 0; i < 4; ++i) setText(pDetL1 + i, lines[(size_t)i].empty() ? " " : lines[(size_t)i]);
            setText(pDetAct, caption(it, st)); setVal(pDetState, (float)st);
            const std::string undo = it.type == "skin" ? "RESTORE" : "REMOVE";
            setText(pDetRemove, removeArm_ == it.id ? "TAP AGAIN" : undo);
            const bool canUndo = it.type == "skin" ? it.hasBackup && it.writable : it.installed && it.id != "plugin-store";
            setVal(pDetCanRemove, canUndo && busyId_.empty() ? 1.f : 0.f);
            setVal(pDetSelected, (float)(k - (size_t)page * kRows));
        } else {
            const int vw2 = view_.load();
            detId_.clear(); setVal(pDetThumb, 0); setText(pDetName, vw2 == vUpdates ? "Everything is up to date" : vw2 == vPresets ? "Preset packs: coming soon" : "Nothing here yet");
            setText(pDetMeta, " "); for (int i = 0; i < 4; ++i) setText(pDetL1 + i, " ");
            setText(pDetAct, " "); setVal(pDetState, stHidden); setVal(pDetCanRemove, 0);
        }
        const int vw3 = view_.load();
        setText(pMessage, !note_.empty() ? note_ : vw3 == vSkins ? std::string("Back up an instrument's factory skin before installing one. RESTORE puts the factory files back.")
                          : vw3 == vControllers ? std::string(kScriptPrefs)
                          : opt_.hint);
    }

    // ---- actions --------------------------------------------------------------------------
    bool findItem(const std::string& id, Item& out) { std::lock_guard<std::mutex> lk(dm_); for (auto& it : items_) if (it.id == id) { out = it; return true; } return false; }
    void act(const Item& it)
    {
        int st = stateOf(it);
        if ((it.type == "skin" || it.type == "controller") && st == stInstalled) st = stInstall;               // REINSTALL
        if (it.type != "plugin" && (st == stInstall || st == stUpdate) && it.type == "skin" && !(armId_ == it.id && std::chrono::steady_clock::now() - armTime_ < std::chrono::seconds(8))) {
            armId_ = it.id; armTime_ = std::chrono::steady_clock::now();
            note_ = !it.factory.empty() ? "Tap again to install. The factory " + it.instrument + " skin stays as it is, RESTORE brings it back."
                  : "Only install if your factory " + it.instrument + " skin is backed up! Tap again to install (replaced files are also saved).";
            return;
        }
        armId_.clear();
        if (st == stInstall || st == stUpdate) {
            if (jobBusy_.load()) { note_ = "One at a time: wait for " + busyName_ + " to finish."; return; }
            if (job_.joinable()) job_.join();
            jobBusy_ = true; busyName_ = it.name;
            job_ = std::thread([this, it] { install(it); jobBusy_ = false; dirty_ = true; cv_.notify_all(); });
        }
        else if (st == stGet) note_ = it.name + " is paid: buy it at " + (it.buy.empty() ? "ko-fi.com/jamiestarrmusic" : it.buy) + ", then copy its folder to VST2 Plugins.";
        else if (st == stSoon && it.type == "skin") note_ = it.where.empty() ? "Could not find the " + it.instrument + " folder (" + it.tFolder + ") on this MPC." : it.instrument + "'s folder is read-only, and no writable drive was found for a copy.";
        else if (st == stSoon && it.type == "controller") note_ = it.where.empty() ? "Could not find the MPC Documents folder on MPC's internal drive." : "MPC's internal drive is read-only.";
        else if (st == stSoon && it.type == "preset") note_ = "Install what " + it.name + " is for first.";
        else if (st == stSoon) note_ = it.name + " is still in the lab. Check back soon!";
        else if (st == stInstalled) note_ = it.name + " " + it.instVersion + " is installed and up to date.";
    }
    void install(const Item& it)
    {
        { std::lock_guard<std::recursive_mutex> rl(rm_); busyId_ = it.id; busyText_ = "DOWNLOADING"; note_ = "Downloading " + it.name + " " + it.version + "..."; }
        render();
        auto lastDraw = std::chrono::steady_clock::now();
        HttpResult r = httpsGet(base_ + it.url, [&](size_t got, size_t total) {
            auto now = std::chrono::steady_clock::now();
            if (now - lastDraw > std::chrono::milliseconds(250)) {
                lastDraw = now; char b[48];
                std::snprintf(b, sizeof b, "%d%%", total ? (int)(100.0 * got / total) : 0);
                { std::lock_guard<std::recursive_mutex> rl(rm_); busyText_ = b; note_ = "Downloading " + it.name + "  " + fmtSize(got) + " of " + fmtSize(total ? total : it.size); }
                render();
            }
            return run_.load();
        });
        std::string err = r.error;
        if (err.empty() && !it.sha256.empty()) {
            uint8_t h[32]; mbedtls_sha256(r.body.data(), r.body.size(), h, 0);
            if (hex(h, 32) != it.sha256) err = "The download was damaged (checksum mismatch). Try again.";
        }
        if (err.empty()) { { std::lock_guard<std::recursive_mutex> rl(rm_); busyText_ = "INSTALLING"; note_ = "Installing " + it.name + "..."; } render(); Writing w(writing_); err = !run_ ? "Cancelled" : it.type == "plugin" ? writePlugin(r.body, it.folder) : writePack(it, r.body); }
        if (err.empty()) scanDrive();
        std::lock_guard<std::recursive_mutex> rl(rm_);
        busyId_.clear();
        if (!err.empty()) note_ = it.name + ": " + err;
        else if (it.type == "skin") note_ = it.name + " skin installed. " + opt_.skinShown + " RESTORE puts the factory skin back.";
        else if (it.type == "preset") note_ = it.name + " installed.";
        else if (it.type == "controller") note_ = "Installed. " + opt_.scriptShown + "In MPC, turn on Preferences > Enhancements > Unverified Controller Scripts.";
        else note_ = it.name + " " + it.version + " installed. " + opt_.whenShown;
    }
    std::string writePlugin(const std::vector<uint8_t>& zip, const std::string& folder)
    {
        std::vector<ZipEntry> es; std::string err;
        if (!readZip(zip, es, err)) return err;
        std::string prefix;
        for (auto& e : es) {
            const std::string tail = "/plugin.json"; size_t p = e.name.find(" - VST - ");
            if (p != std::string::npos && e.name.size() > tail.size() && e.name.compare(e.name.size() - tail.size(), tail.size(), tail) == 0
                && e.name.find('/', p) == e.name.size() - tail.size()) { prefix = e.name.substr(0, e.name.size() - tail.size() + 1); break; }
        }
        if (prefix.empty()) return "The zip has no plugin folder.";
        std::string zfolder = prefix.substr(0, prefix.size() - 1); zfolder = zfolder.substr(zfolder.find_last_of('/') + 1);
        if (zfolder != folder) return "Unexpected folder in the zip: " + zfolder;
        const std::string dest = vst2_ + "/" + folder;
        std::vector<uint8_t> data, pluginJson; int files = 0;
        for (auto& e : es) {
            if (e.name.compare(0, prefix.size(), prefix) != 0 || e.name.back() == '/') continue;
            std::string rel = e.name.substr(prefix.size());
            if (rel.find("..") != std::string::npos || rel[0] == '/' || rel.find('\\') != std::string::npos) return "Unsafe path in the zip.";
            if (rel.compare(0, 10, "VST/macOS-") == 0 || rel.compare(0, 12, "VST/windows-") == 0) continue;   // desktop builds: not needed on the MPC
            if (!unzipEntry(zip, e, data)) return "Could not unpack " + rel;
            if (rel == "plugin.json") { pluginJson = data; continue; }   // last, so a half-written install never looks complete
            if (!writeFileAtomic(dest + "/" + rel, data.data(), data.size())) return "Could not write to the drive (is it full or read-only?)";
            ++files;
        }
        if (pluginJson.empty() || !writeFileAtomic(dest + "/plugin.json", pluginJson.data(), pluginJson.size())) return "Could not write plugin.json.";
        sync();
        return files ? "" : "The zip was empty.";
    }
    void remove(const Item& it)
    {
        const std::string dest = vst2_ + "/" + it.folder;
        if (DIR* d = opendir(dest.c_str())) {
            std::vector<std::string> names;
            while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n != "." && n != ".." && n != "Content") names.push_back(n); }
            closedir(d);
            for (auto& n : names) removeTree(dest + "/" + n);
        }
        rmdir(dest.c_str());   // only goes if nothing (no Content) is left
        sync(); scanDrive();
        note_ = it.name + " removed" + (access(dest.c_str(), F_OK) == 0 ? " (your files in its Content folder were kept)." : ".");
    }

    void handlePress(int i)
    {
        if (i == pPrev) { page_.store(std::max(0, page_.load() - 1)); setVal(pPage, (float)page_.load()); }
        else if (i == pNext) { page_.store(page_.load() + 1); setVal(pPage, (float)page_.load()); }
        else if (i == pRefresh) { note_ = refreshCatalog() ? "Catalog updated." : note_; }
        else if (i >= pRowAct0 && i < pRowAct0 + kRows) {
            auto v = visible(); size_t k = (size_t)(page_.load() * kRows + (i - pRowAct0));
            sel_.store(i - pRowAct0); setVal(pSelect, (float)(i - pRowAct0));
            if (k < v.size()) act(v[k]);
        } else if (i == pDetAct) { Item it; if (findItem(detId_, it)) act(it); }
        else if (i == pDetRemove) {
            Item it;
            if (findItem(detId_, it) && (it.installed || (it.type == "skin" && it.hasBackup))) {
                if (removeArm_ == it.id && std::chrono::steady_clock::now() - armTime_ < std::chrono::seconds(6)) {
                    removeArm_.clear();
                    Writing w(writing_); if (!run_) return;
                    if (it.type == "plugin") remove(it);
                    else { const std::string e = undoPack(it); scanDrive(); note_ = !e.empty() ? it.name + ": " + e : it.type == "skin" ? "Factory " + it.instrument + " skin restored. " + opt_.skinShown : it.name + " removed."; }
                }
                else { removeArm_ = it.id; armTime_ = std::chrono::steady_clock::now(); note_ = it.type == "skin" ? "Tap RESTORE again to put the factory " + it.instrument + " skin back." : "Tap REMOVE again to delete " + it.name + " from this drive."; }
            }
        }
        if (i != pDetRemove) removeArm_.clear();
        if (i != pDetAct && !(i >= pRowAct0 && i < pRowAct0 + kRows)) armId_.clear();
        armedBy_ = removeArm_.empty() && armId_.empty() ? -1 : i;
        // release the button
        if (ui_.setValue) ui_.setValue(i, 0.f);
    }

    void loop()
    {
        refreshCatalog(); render();
        int lastView = view_.load();
        while (run_) {
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait_for(lk, std::chrono::seconds(online_ ? 600 : 20), [this] { return !run_ || dirty_.load(); });
            }
            if (!run_) break;
            const bool wasDirty = dirty_.exchange(false);
            if (view_.load() != lastView) { lastView = view_.load(); page_.store(0); setVal(pPage, 0); sel_.store(0); setVal(pSelect, 0); }
            int p = pending_.exchange(-1);
            if (p >= 0) { std::lock_guard<std::recursive_mutex> rl(rm_); handlePress(p); }
            else if (!wasDirty && !online_) refreshCatalog();   // came back from a timeout while offline: try again
            render();
        }
    }

    struct Writing { std::atomic<int>& n; explicit Writing(std::atomic<int>& c) : n(c) { ++n; } ~Writing() { --n; } };
    std::atomic<int> writing_{0};
    std::string vst2_, own_, base_; Ui ui_; Options opt_;
    std::thread thread_, job_; std::atomic<bool> jobBusy_{false}; std::string busyName_; std::recursive_mutex rm_; std::mutex m_; std::condition_variable cv_; std::atomic<bool> run_{false}, dirty_{false};
    std::atomic<int> view_{0}, page_{0}, sel_{0}, pending_{-1}, armedBy_{-1};
    std::mutex dm_; std::vector<Item> items_;
    std::mutex tm_; std::string texts_[kNumParams]; bool flip_[kNumParams] = {}; float vals_[kNumParams] = {};
    std::mutex fm_; std::map<std::string, std::vector<std::string>> dirs_; std::vector<std::string> roots_; bool walked_ = false;   // fm_ guards these
    bool online_ = false; std::string note_, busyId_, busyText_, detId_, removeArm_, armId_; std::chrono::steady_clock::time_point armTime_;
};

} // namespace store
#endif
