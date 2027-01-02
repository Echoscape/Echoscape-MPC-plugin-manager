// controllers_host.cpp - installs and removes a controller script in the plugin, and writes the store's screen pictures. Drives it like the MPC would: reads every parameter's value text, presses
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
// one tap as the MPC sends it: finger down, then lift, both as a press
static void press(int i) { for (int n = 0; n < 2; ++n) { fx->setParameter(fx, i, 1.f); std::this_thread::sleep_for(std::chrono::milliseconds(60)); fx->setParameter(fx, i, 0.f); } }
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

// usage: controllers_host <plugin .so in its folder in "VST2 Plugins"> <"MPC Documents" folder> <folder for snapshots>
// env: ECHOSCAPE_INTERNAL = the folder above "MPC Documents", ECHOSCAPE_STORE_URL = the store to read
int main(int, char** argv)
{
    void* lib = dlopen(argv[1], RTLD_NOW); if (!lib) { std::printf("%s\n", dlerror()); return 1; }
    const std::string docs = argv[2], out = argv[3];
    fx = ((AEffect * (*)(audioMasterCallback)) dlsym(lib, "VSTPluginMain"))(hostCb);
    D(effOpen); D(effMainsChanged, 0, 1);
    CHECK(waitText(pStatus, "ONLINE", 20000), "catalog online (%s)", disp(pMessage).c_str());
    auto view = [&](int v, const char* file) { fx->setParameter(fx, pView, v / 5.0f); std::this_thread::sleep_for(std::chrono::milliseconds(700)); if (file) snapshot((out + "/" + file).c_str()); };
    view(0, "discover.json"); view(1, "installed.json"); view(2, "updates.json"); view(3, "skins.json");
    view(5, nullptr);
    CHECK(disp(pRowName0).find("Nektar") == 0 && disp(pRowAct0) == "INSTALL", "controllers listed (%s [%s])", disp(pRowName0).c_str(), disp(pRowAct0).c_str());
    press(pRowAct0); CHECK(waitText(pMessage, "Installed.", 20000), "installs (%s)", disp(pMessage).c_str()); std::printf("%s\n", disp(pMessage).c_str());
    std::this_thread::sleep_for(std::chrono::milliseconds(400)); snapshot((out + "/controllers.json").c_str());
    const std::string ini = docs + "/Devices/ECHOSCAPE/nektar-impact-lx/echoNektarLx.ini"; CHECK(access(ini.c_str(), F_OK) == 0, "the script is on the internal drive");
    press(pDetRemove); std::this_thread::sleep_for(std::chrono::milliseconds(900));
    CHECK(access(ini.c_str(), F_OK) == 0, "one tap does not remove");
    press(pDetRemove); CHECK(waitText(pMessage, "removed", 5000), "removes (%s)", disp(pMessage).c_str()); CHECK(access(ini.c_str(), F_OK) != 0, "the script is gone");
    D(effMainsChanged, 0, 0); D(effClose);
    std::printf(fails ? "FAILURES %d\n" : "ALL OK\n", fails); return fails;
}
