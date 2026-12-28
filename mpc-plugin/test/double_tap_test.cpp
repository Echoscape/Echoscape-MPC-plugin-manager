// double_tap_test.cpp - taps the Plugin Store's buttons the way an MPC does: two presses per tap (finger down,
// finger up) with no release between, and reported values echoed back. Works offline on a throwaway folder.
//   double_tap_test <empty folder>        (exit code 0 = all passed)
#include "../src/PluginStore.cpp"
#include <cstdio>

static int fails = 0;
static void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what.c_str()); if (!ok) ++fails; }
static void rest(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static VstIntPtr host(AEffect* e, VstInt32 op, VstInt32 i, VstIntPtr, void*, float v)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterAutomate) e->setParameter(e, i, v);
    return 0;
}
static AEffect* fx;
static void tap(int i, int held = 90) { fx->setParameter(fx, i, 1.f); rest(held); fx->setParameter(fx, i, 1.f); }
static std::string text(int i) { char b[256] = {}; fx->dispatcher(fx, effGetParamDisplay, i, 0, b, 0); return b; }

int main(int argc, char** argv)
{
    using namespace store;
    if (argc < 2) return 2;
    const std::string root = argv[1], vst2 = root + "/VST2 Plugins";
    std::string cat = "{\"plugins\":[";
    for (int k = 0; k < 30; ++k) {
        const std::string n = "Test " + std::to_string(k), f = "ECHOSCAPE - VST - " + n;
        cat += std::string(k ? "," : "") + "{\"id\":\"t" + std::to_string(k) + "\",\"name\":\"" + n + "\",\"folder\":\"" + f + "\",\"version\":\"1.0.0\",\"download\":{\"url\":\"x.zip\",\"size\":1}}";
        const std::string pj = "{\"name\":\"" + n + "\",\"manufacturer\":\"ECHOSCAPE\",\"version\":\"1.0.0\"}";
        writeFileAtomic(vst2 + "/" + f + "/plugin.json", (const uint8_t*)pj.data(), pj.size());
    }
    cat += "]}";
    setenv("ECHOSCAPE_STORE_VST2", vst2.c_str(), 1);
    setenv("ECHOSCAPE_STORE_URL", "https://127.0.0.1:9/", 1);       // offline: the store reads its cached catalog
    unsetenv("HTTPS_PROXY"); unsetenv("https_proxy");
    std::string own = mpc::pluginFolder(); own = own.substr(own.find_last_of('/') + 1);
    writeFileAtomic(vst2 + "/" + own + "/Content/catalog-cache.json", (const uint8_t*)cat.data(), cat.size());

    fx = VSTPluginMain(host);
    for (int t = 0; t < 100 && text(pPageTxt).size() < 3; ++t) rest(100);
    rest(300);
    auto there = [&](int k) { std::string s; return readFile(vst2 + "/ECHOSCAPE - VST - Test " + std::to_string(k) + "/plugin.json", s); };
    check(text(pPageTxt) == "1 / 6", "30 plugins on 6 pages: " + text(pPageTxt));

    tap(pNext); rest(200); check(text(pPageTxt) == "2 / 6", "one tap on NEXT turns one page: " + text(pPageTxt));
    tap(pNext, 500); rest(200); check(text(pPageTxt) == "3 / 6", "a slow tap turns one page: " + text(pPageTxt));
    tap(pNext); rest(110); tap(pNext); rest(200); check(text(pPageTxt) == "5 / 6", "two quick taps turn two pages: " + text(pPageTxt));
    tap(pPrev); rest(200); tap(pPrev); rest(200); tap(pPrev); rest(200); tap(pPrev); rest(200);
    check(text(pPageTxt) == "1 / 6", "four taps on PREV go back to the first page: " + text(pPageTxt));

    tap(pDetRemove); rest(400);
    check(there(0) && text(pDetRemove) == "TAP AGAIN", "one tap on REMOVE only asks: " + text(pDetRemove));
    tap(pDetRemove); rest(500); check(!there(0), "the second tap removes it");
    check(there(1), "and nothing else");

    fx->setParameter(fx, pSelect, 0.25f); rest(200);
    tap(pDetRemove, 2500); rest(400); check(there(1), "a finger resting on REMOVE for 2.5 s does not confirm it");
    tap(pDetRemove); rest(500); check(!there(1), "the next tap does");

    tap(pDetRemove); rest(300); tap(pNext); rest(300); tap(pPrev); rest(300);
    tap(pDetRemove); rest(400); check(there(2), "turning the page in between cancels the question");
    fx->dispatcher(fx, effClose, 0, 0, nullptr, 0);
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
