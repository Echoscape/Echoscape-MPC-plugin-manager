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
enum : int { vDiscover = 0, vInstalled, vUpdates, vSkins, vPresets, kNumViews };
// Button looks (film-strip frames of the action buttons)
enum : int { stHidden = 0, stInstall, stUpdate, stInstalled, stWorking, stSoon, stGet, kNumStates };

inline bool isTextParam(int i)
{
    return (i >= pRowName0 && i < pRowInfo0 + kRows) || (i >= pDetName && i <= pDetL4) || i == pStatus || i == pMessage || i == pPageTxt || i == pUpdTxt;
}

struct Item {
    std::string id, name, kind, category, version, summary, status, folder, url, sha256, price, buy;
    // skins and preset packs: type "skin" / "preset"; target mode "folder" (located by name), "plugin" or "drive"
    std::string type = "plugin", tMode, tFolder, tPath, tPlugin, instrument, where;   // where: the folder found on this MPC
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

// What the wrapper provides: set a parameter's value (and tell the host), and refresh text.
struct Ui {
    std::function<void(int, float)> setValue;        // plain value; the wrapper notifies the host
    std::function<void()> textChanged;               // optional: ask the host to re-read texts
};

// What differs between the plugin (runs inside the MPC) and the launcher (runs while the MPC software is closed).
struct Options {
    std::string cacheFile;                           // where the last catalog is kept; empty: this plugin's Content folder
    std::string whenShown = "Restart the MPC to see it in the plugin list.";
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
        base_ = u && *u ? u : "https://raw.githubusercontent.com/Echoscape/Echoscape-MPC-plugin-manager/main/";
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
        std::lock_guard<std::mutex> lk(dm_);
        for (auto& it : items_) {
            if (it.type != "plugin") { for (auto& pk : packs) if (pk.id == it.id) { it.where = pk.where; it.writable = pk.writable; it.hasBackup = pk.hasBackup; it.installed = pk.installed; it.instVersion = pk.instVersion; } continue; }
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
        for (const char* m : { "/usr/share/Akai", "/opt/Akai", "/Akai" }) add(m);
        return r;
    }
    // One walk over the drives serves every pack of a scan: dirs_ keeps the first folder seen with each name.
    std::string findFolder(const std::string& name)
    {
        std::lock_guard<std::mutex> lk(fm_);
        const std::string want = lower(name);
        auto hit = found_.find(want);
        if (hit != found_.end() && isDir(hit->second)) return hit->second;
        if (!walked_) {
            walked_ = true; int budget = 30000;
            std::vector<std::pair<std::string, int>> q;
            for (auto& r : searchRoots()) q.push_back({ r, 0 });
            for (size_t i = 0; i < q.size() && budget > 0 && run_; ++i) {
                const std::string at = q[i].first; const int depth = q[i].second;
                DIR* d = opendir(at.c_str()); if (!d) continue;
                while (dirent* e = readdir(d)) {
                    std::string n = e->d_name; if (n.empty() || n[0] == '.' || --budget <= 0) continue;
                    const std::string p = at + "/" + n;
                    if (!isDir(p)) continue;
                    dirs_.emplace(lower(n), p);
                    if (depth < 5 && n != "Plugin Skins" && n != kBackup) q.push_back({ p, depth + 1 });
                }
                closedir(d);
            }
        }
        hit = dirs_.find(want); if (hit == dirs_.end() || !isDir(hit->second)) return "";
        return found_[want] = hit->second;
    }
    // the folder a pack's files go into
    std::string packDest(const Item& it)
    {
        if (it.tMode == "folder") return it.where.empty() ? "" : it.where + (it.tPath.empty() ? "" : "/" + it.tPath);
        if (it.tMode == "plugin") {
            std::string folder; { std::lock_guard<std::mutex> lk(dm_); for (auto& p : items_) if (p.id == it.tPlugin) folder = p.folder; }
            return folder.empty() ? "" : vst2_ + "/" + folder + (it.tPath.empty() ? "" : "/" + it.tPath);
        }
        return vst2_.substr(0, vst2_.find_last_of('/')) + (it.tPath.empty() ? "" : "/" + it.tPath);
    }
    std::string markerOf(const Item& it)
    {
        if (it.type == "skin") return it.where + "/" + kBackup + "/skin.json";
        const std::string d = packDest(it); return d.empty() ? "" : d + "/.echoscape-" + it.id + ".json";
    }
    void locatePack(Item& it)
    {
        it.installed = false; it.instVersion.clear(); it.hasBackup = false; it.writable = true;
        if (it.tMode == "folder") it.where = findFolder(it.tFolder);
        else it.where = packDest(it);
        if (it.where.empty()) return;
        it.writable = access(it.where.c_str(), W_OK) == 0;
        if (it.type == "skin") it.hasBackup = isFile(it.where + "/" + kBackup + "/backup.json");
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
        const bool skin = it.type == "skin";
        const std::string prefix = skin ? "Plugin Skins/" : "", dest = packDest(it);
        if (dest.empty()) return "Could not find where this goes.";
        std::vector<std::string> rels;
        for (auto& e : es) {
            if (e.name.back() == '/') continue;
            if (e.name.compare(0, prefix.size(), prefix) != 0) return "Unexpected file in the zip: " + e.name;
            std::string rel = e.name.substr(prefix.size());
            if (rel.find("..") != std::string::npos || rel.empty() || rel[0] == '/' || rel.find('\\') != std::string::npos) return "Unsafe path in the zip.";
            rels.push_back(rel);
        }
        if (skin) { const std::string e = keepFactoryFiles(it, dest, rels); if (!e.empty()) return e; }
        std::vector<uint8_t> data; size_t k = 0; std::string list;
        for (auto& e : es) {
            if (e.name.back() == '/') continue;
            const std::string& rel = rels[k++];
            if (!unzipEntry(zip, e, data)) return "Could not unpack " + rel;
            if (!writeFileAtomic(dest + "/" + rel, data.data(), data.size())) return "Could not write to " + (skin ? it.instrument : std::string("the drive")) + " (is it full or read-only?)";
            if (!skin) list += std::string(list.empty() ? "" : ",") + "\"" + jsonEsc(rel) + "\"";
        }
        const std::string mk = "{\"id\":\"" + jsonEsc(it.id) + "\",\"version\":\"" + jsonEsc(it.version) + "\",\"files\":[" + list + "]}";
        writeFileAtomic(markerOf(it), (const uint8_t*)mk.data(), mk.size());
        sync();
        return "";
    }
    // skins: put the factory files back; preset packs: delete the pack's files
    std::string undoPack(const Item& it)
    {
        if (it.type == "skin") {
            std::string bj; J j;
            if (!readFile(it.where + "/" + kBackup + "/backup.json", bj) || !parseJson(bj, j)) return "No factory backup in " + it.instrument + "'s folder.";
            const std::string e = putFactoryBack(it, j); if (!e.empty()) return e;
        } else {
            std::string m; J j; const std::string d = packDest(it);
            if (!readFile(markerOf(it), m) || !parseJson(m, j)) return "This pack is not on the drive.";
            for (auto& r : j["files"].a) std::remove((d + "/" + r.str()).c_str());
            std::remove(markerOf(it).c_str());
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
        int avail = 0, nsk = 0, npk = 0; { std::lock_guard<std::mutex> lk(dm_); for (auto& it : items_) if (it.available()) { if (it.type == "skin") ++nsk; else if (it.type == "preset") ++npk; else ++avail; } }
        const int vw = view_.load();
        if (vw == vSkins) std::snprintf(b, sizeof b, "%s · %d SKINS", online_ ? "ONLINE" : "OFFLINE", nsk);
        else if (vw == vPresets) std::snprintf(b, sizeof b, "%s · %d PACKS", online_ ? "ONLINE" : "OFFLINE", npk);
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
            if (it.type == "plugin" && !it.category.empty() && upper(it.category) != upper(it.kind)) info += "  ·  " + it.category;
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
                     : (it.installed ? "Skin v" + it.instVersion + " on " + it.instrument : "Found " + it.instrument) + (it.hasBackup ? " · backup kept" : "");
                sum = it.where.empty() ? "Install " + it.instrument + " first, or install this skin from a computer with the ECHOSCAPE store."
                    : "! Only install if your factory " + it.instrument + " skin is backed up. Replaced files are also saved in '" + kBackup + "'.";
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
                          : opt_.hint);
    }

    // ---- actions --------------------------------------------------------------------------
    bool findItem(const std::string& id, Item& out) { std::lock_guard<std::mutex> lk(dm_); for (auto& it : items_) if (it.id == id) { out = it; return true; } return false; }
    void act(const Item& it)
    {
        int st = stateOf(it);
        if (it.type == "skin" && st == stInstalled) st = stInstall;               // REINSTALL
        if (it.type != "plugin" && (st == stInstall || st == stUpdate) && it.type == "skin" && !(armId_ == it.id && std::chrono::steady_clock::now() - armTime_ < std::chrono::seconds(8))) {
            armId_ = it.id; armTime_ = std::chrono::steady_clock::now();
            note_ = "Only install if your factory " + it.instrument + " skin is backed up! Tap again to install (replaced files are also saved).";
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
        else if (st == stSoon && it.type == "skin") note_ = it.where.empty() ? "Could not find the " + it.instrument + " folder (" + it.tFolder + ") on this MPC." : it.instrument + "'s folder is read-only on the MPC: install this skin from a computer.";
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
        else if (it.type == "skin") note_ = it.name + " skin installed. Reload " + it.instrument + " to see it. RESTORE puts the factory skin back.";
        else if (it.type == "preset") note_ = it.name + " installed.";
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
                    else { const std::string e = undoPack(it); scanDrive(); note_ = !e.empty() ? it.name + ": " + e : it.type == "skin" ? "Factory " + it.instrument + " skin restored. Reload the instrument." : it.name + " removed."; }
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
    std::mutex fm_; std::map<std::string, std::string> dirs_; bool walked_ = false;   // fm_ guards these and found_
    std::map<std::string, std::string> found_;          // instrument folder name (lower case) -> where it is
    bool online_ = false; std::string note_, busyId_, busyText_, detId_, removeArm_, armId_; std::chrono::steady_clock::time_point armTime_;
};

} // namespace store
#endif
