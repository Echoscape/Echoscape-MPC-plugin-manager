// store_host.cpp - drives the Plugin Store like the MPC would: reads every parameter's value text, presses
// buttons (set to 1, then back to 0 like ResetOnGestureEnd), counts host notifications, and writes
// screen snapshots (JSON) that skin/preview.py turns into pictures of the touch screen.
#include "mpc_vst2_abi.h"
#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <unistd.h>
namespace store { static bool readFile(const std::string& p, std::string& out) { out.clear(); FILE* f = std::fopen(p.c_str(), "rb"); if (!f) return false; char b[65536]; size_t n; while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n); std::fclose(f); return true; } }
#include <vector>

static std::atomic<int> gAutomate{0}, gUpdate{0};
static VstIntPtr hostCb(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterAutomate) gAutomate++;
    if (op == audioMasterUpdateDisplay) gUpdate++;
    return 0;
}
static AEffect* fx;
static VstIntPtr D(VstInt32 op, VstInt32 idx = 0, VstIntPtr val = 0, void* ptr = nullptr, float opt = 0) { return fx->dispatcher(fx, op, idx, val, ptr, opt); }
static std::string disp(int i) { char b[256] = {0}; D(effGetParamDisplay, i, 0, b); return b; }
static std::string name(int i) { char b[256] = {0}; D(effGetParamName, i, 0, b); return b; }
static void snapshot(const char* path)
{
    FILE* f = std::fopen(path, "w"); std::fprintf(f, "{\"params\":[");
    for (int i = 0; i < fx->numParams; ++i) {
        std::string t = disp(i), e; for (char c : t) { if (c == '"' || c == '\\') e += '\\'; e += c; }
        std::fprintf(f, "%s{\"i\":%d,\"name\":\"%s\",\"norm\":%.6f,\"text\":\"%s\"}", i ? "," : "", i, name(i).c_str(), fx->getParameter(fx, i), e.c_str());
    }
    std::fprintf(f, "]}\n"); std::fclose(f);
}
static void press(int i) { fx->setParameter(fx, i, 1.f); std::this_thread::sleep_for(std::chrono::milliseconds(60)); fx->setParameter(fx, i, 0.f); }
static bool waitText(int i, const char* needle, int ms)
{
    for (int t = 0; t < ms; t += 50) { if (disp(i).find(needle) != std::string::npos) return true; std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    return false;
}
// parameter indices (store.h)
enum { pView = 0, pPage, pPrev, pNext, pRefresh, pSelect, pRowName0 = 6, pRowInfo0 = 11, pRowAct0 = 16, pRowState0 = 21, pRowThumb0 = 26,
       pDetThumb = 31, pDetName, pDetMeta, pDetL1, pDetL2, pDetL3, pDetL4, pDetAct, pDetState, pDetRemove, pDetCanRemove, pStatus, pMessage, pPageTxt, pOnline, pUpdTxt, pDetSelected };
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL: " __VA_ARGS__); std::printf("\n"); ++fails; } } while (0)

int main(int, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    void* lib = dlopen(argv[1], RTLD_NOW); if (!lib) { std::printf("%s\n", dlerror()); return 1; }
    fx = ((AEffect * (*)(audioMasterCallback)) dlsym(lib, "VSTPluginMain"))(hostCb);
    D(effOpen); char b[64] = {0}; D(effGetEffectName, 0, 0, b); std::printf("plugin: %s, %d params, synth=%d\n", b, fx->numParams, !!(fx->flags & effFlagsIsSynth));
    D(effSetSampleRate, 0, 0, nullptr, 48000); D(effSetBlockSize, 0, 256); D(effMainsChanged, 0, 1);
    // audio passes through untouched
    std::vector<float> in(256, 0.25f), out(256, 0.f); float* ins[2] = {in.data(), in.data()}; float* outs[2] = {out.data(), out.data()};
    fx->processReplacing(fx, ins, outs, 256); CHECK(out[100] == 0.25f, "pass-through");
    CHECK(waitText(pStatus, "ONLINE", 15000), "catalog online (status: %s, message: %s)", disp(pStatus).c_str(), disp(pMessage).c_str());
    std::printf("status: %s | page %s | message: %s\n", disp(pStatus).c_str(), disp(pPageTxt).c_str(), disp(pMessage).c_str());
    for (int r = 0; r < 5; ++r) std::printf("  row %d: %-14s | %-44s | [%s] state %.0f thumb %.0f\n", r, disp(pRowName0 + r).c_str(), disp(pRowInfo0 + r).c_str(), disp(pRowAct0 + r).c_str(),
                                            fx->getParameter(fx, pRowState0 + r) * 6, fx->getParameter(fx, pRowThumb0 + r) * 16);
    std::printf("detail: %s | %s | %s / %s / %s / %s | [%s]\n", disp(pDetName).c_str(), disp(pDetMeta).c_str(), disp(pDetL1).c_str(), disp(pDetL2).c_str(), disp(pDetL3).c_str(), disp(pDetL4).c_str(), disp(pDetAct).c_str());
    snapshot("/tmp/storetest/snap_discover.json");
    // UPDATES view shows Glaze 0.9.0 -> 1.0.0
    fx->setParameter(fx, pView, 2 / 5.0f); std::this_thread::sleep_for(std::chrono::milliseconds(300));
    std::printf("UPDATES view: row0=%s [%s] badge=%s\n", disp(pRowName0).c_str(), disp(pRowAct0).c_str(), disp(pUpdTxt).c_str());
    CHECK(disp(pRowName0) == "Glaze" && disp(pRowAct0).find("UPDATE") == 0, "Glaze update listed");
    snapshot("/tmp/storetest/snap_updates.json");
    press(pRowAct0);                                       // update Glaze from the row button
    CHECK(waitText(pMessage, "installed", 30000), "update finished (message: %s)", disp(pMessage).c_str());
    std::printf("after update: %s\n", disp(pMessage).c_str());
    // DISCOVER, page 2, install Chop Lab (first card) from the detail panel
    fx->setParameter(fx, pView, 0.f); std::this_thread::sleep_for(std::chrono::milliseconds(300));
    press(pNext); std::this_thread::sleep_for(std::chrono::milliseconds(300)); std::printf("page: %s first=%s\n", disp(pPageTxt).c_str(), disp(pRowName0).c_str());
    CHECK(disp(pPageTxt).rfind("2 /", 0) == 0, "next page");
    press(pPrev); std::this_thread::sleep_for(std::chrono::milliseconds(300));
    fx->setParameter(fx, pSelect, 0.f); std::this_thread::sleep_for(std::chrono::milliseconds(300));
    std::printf("selected: %s [%s]\n", disp(pDetName).c_str(), disp(pDetAct).c_str());
    press(pDetAct);
    bool sawProgress = false;
    for (int t = 0; t < 30000 && disp(pMessage).find("installed") == std::string::npos; t += 20) {
        if (disp(pDetAct).find('%') != std::string::npos || disp(pDetAct) == "INSTALLING") { if (!sawProgress) snapshot("/tmp/storetest/snap_progress.json"); sawProgress = true; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("install: %s (progress shown: %s)\n", disp(pMessage).c_str(), sawProgress ? "yes" : "no");
    CHECK(disp(pMessage).find("Chop Lab 2.7.0 installed") != std::string::npos, "Chop Lab installed");
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); snapshot("/tmp/storetest/snap_installed.json");
    // CONTACT tab is static; remove needs two taps
    press(pDetRemove); std::this_thread::sleep_for(std::chrono::milliseconds(300)); std::printf("remove 1: %s [%s]\n", disp(pMessage).c_str(), disp(pDetRemove).c_str());
    press(pDetRemove); std::this_thread::sleep_for(std::chrono::milliseconds(600)); std::printf("remove 2: %s\n", disp(pMessage).c_str());
    CHECK(disp(pMessage).find("removed") != std::string::npos, "removed");
    // ---- SKINS: Jura's folder is found by name, the factory files are kept, restore puts them back
    {
        const std::string jura = "/tmp/storetest/mpcint/Synths/AIR Music Technology - MPC - Jura";
        fx->setParameter(fx, pView, 3 / 5.0f); std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        std::printf("SKINS view: status=%s rows=%s, %s, %s\n", disp(pStatus).c_str(), disp(pRowName0).c_str(), disp(pRowName0 + 1).c_str(), disp(pRowName0 + 2).c_str());
        int row = -1; for (int r = 0; r < 5; ++r) if (disp(pRowName0 + r) == "Jura") row = r;
        CHECK(row >= 0, "Jura listed in SKINS");
        CHECK(disp(pRowAct0) == "NOT FOUND", "Hype is not on this MPC (got %s)", disp(pRowAct0).c_str());
        fx->setParameter(fx, pSelect, row / 4.0f); std::this_thread::sleep_for(std::chrono::milliseconds(400));
        std::printf("detail: %s | %s | %s %s\n", disp(pDetName).c_str(), disp(pDetMeta).c_str(), disp(pDetL1).c_str(), disp(pDetL2).c_str());
        CHECK(disp(pDetL1).find("backed up") != std::string::npos || disp(pDetL2).find("backed up") != std::string::npos, "backup warning in the detail panel");
        press(pDetAct); std::this_thread::sleep_for(std::chrono::milliseconds(400));
        std::printf("tap 1: %s\n", disp(pMessage).c_str());
        CHECK(disp(pMessage).find("backed up") != std::string::npos, "first tap only warns");
        press(pDetAct);
        CHECK(waitText(pMessage, "skin installed", 60000), "skin installed (message: %s)", disp(pMessage).c_str());
        std::string f;
        store::readFile(jura + "/Plugin Skins - factory backup/jura_popout_images/bg_classic.png", f); CHECK(f == "FACTORY", "factory file backed up (%zu bytes)", f.size());
        store::readFile(jura + "/Plugin Skins/jura_popout_images/bg_classic.png", f); CHECK(f.size() > 1000, "skin file written");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::printf("after install: [%s] %s\n", disp(pDetRemove).c_str(), disp(pDetMeta).c_str());
        snapshot("/tmp/storetest/snap_skins.json");
        press(pDetRemove); std::this_thread::sleep_for(std::chrono::milliseconds(300));
        press(pDetRemove); std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        std::printf("restore: %s\n", disp(pMessage).c_str());
        store::readFile(jura + "/Plugin Skins/jura_popout_images/bg_classic.png", f); CHECK(f == "FACTORY", "factory file restored");
        CHECK(access((jura + "/Plugin Skins/jura_popout_images/bg_delay.png").c_str(), F_OK) != 0, "files the skin added are gone");
        fx->setParameter(fx, pView, 4 / 5.0f); std::this_thread::sleep_for(std::chrono::milliseconds(400));
        std::printf("PRESETS view: %s / %s\n", disp(pDetName).c_str(), disp(pStatus).c_str());
        snapshot("/tmp/storetest/snap_presets.json");
        press(pNext); std::this_thread::sleep_for(std::chrono::milliseconds(300)); snapshot("/tmp/storetest/snap_presets2.json"); press(pPrev);
    }
    std::printf("host notifications: %d automate, %d display updates\n", gAutomate.load(), gUpdate.load());
    D(effMainsChanged, 0, 0); D(effClose);
    std::printf(fails ? "FAILURES %d\n" : "ALL OK\n", fails); return fails;
}
