// presets_thumbs_host.cpp - checks the PRESETS view: every preset pack shows a thumbnail, a pack for an instrument
// with a skin shows that skin's frame (one thumbnail per device), and packs without a skin have their own frame.
#include "mpc_vst2_abi.h"
#include "thumbs.h"
#include <dlfcn.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <thread>
static VstIntPtr hostCb(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float) { return op == audioMasterVersion ? 2400 : 0; }
static AEffect* fx;
static VstIntPtr D(VstInt32 op, VstInt32 idx = 0, VstIntPtr val = 0, void* ptr = nullptr, float opt = 0) { return fx->dispatcher(fx, op, idx, val, ptr, opt); }
static std::string disp(int i) { char b[256] = {0}; D(effGetParamDisplay, i, 0, b); return b; }
enum { kRows = 5, pView = 0, pPage, pPrev, pNext, pRefresh, pSelect, pRowName0 = 6, pRowThumb0 = pRowName0 + 4 * kRows, pStatus = -1 };
static int frameOf(const char* id) { for (int k = 0; k < kNumThumbs; ++k) if (std::string(id) == kThumbIds[k]) return k + 2; return -1; }
int main(int, char** argv)
{
    void* lib = dlopen(argv[1], RTLD_NOW); if (!lib) { std::printf("%s\n", dlerror()); return 1; }
    fx = ((AEffect * (*)(audioMasterCallback)) dlsym(lib, "VSTPluginMain"))(hostCb);
    D(effOpen); D(effSetSampleRate, 0, 0, nullptr, 48000); D(effSetBlockSize, 0, 256); D(effMainsChanged, 0, 1);
    const std::map<std::string, std::string> skinOf = {{"Hype Banks", "skin-hype"}, {"Iona Banks", "skin-iona"}, {"Jura Banks", "skin-jura"},
        {"Odyssey Banks", "skin-odyssey"}, {"Sub Factory Banks", "skin-sub-factory"}, {"Vintage Andromeda Banks", "skin-vintage-andromeda"},
        {"Vintage CS Banks", "skin-vintage-cs"}, {"Vintage Jup Banks", "skin-vintage-jup"}, {"Vintage Matrix Banks", "skin-vintage-matrix"},
        {"Vintage Memorymoog Banks", "skin-vintage-memorymoog"}, {"Vintage Pro Banks", "skin-vintage-pro"},
        {"Sprite Banks", "presets-sprite"}, {"Flavor Pro Banks", "presets-flavor-pro"},
        {"Ether Banks", "presets-ether"}, {"Flex Beat Banks", "presets-flex-beat"}};
    // wait for the catalog: DISCOVER rows filled
    for (int t = 0; t < 20000 && disp(pRowName0).size() < 2; t += 100) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    fx->setParameter(fx, pView, 4.f / 4.f);   // PRESETS
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    int fails = 0; std::set<std::string> names;
    for (int page = 0; page < 4; ++page) {
        for (int r = 0; r < kRows; ++r) {
            std::string n = disp(pRowName0 + r); if (n.size() < 2 || !names.insert(n).second) continue;
            int th = (int)std::lround(fx->getParameter(fx, pRowThumb0 + r) * (kNumThumbs + 1));
            auto it = skinOf.find(n); int want = it == skinOf.end() ? -1 : frameOf(it->second.c_str());
            bool ok = want > 1 && th == want; fails += !ok;
            std::printf("%s %-26s thumb frame %2d (%s, want %d)\n", ok ? "PASS" : "FAIL", n.c_str(), th, it == skinOf.end() ? "?" : it->second.c_str(), want);
        }
        fx->setParameter(fx, pNext, 1.f); std::this_thread::sleep_for(std::chrono::milliseconds(60)); fx->setParameter(fx, pNext, 0.f);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    const int seen = (int)names.size();
    std::printf("\n%d packs seen, %d failures -> %s\n", seen, fails, (seen == 15 && !fails) ? "PASS" : "FAIL");
    D(effMainsChanged, 0, 0); D(effClose);
    return (seen == 15 && !fails) ? 0 : 1;
}
