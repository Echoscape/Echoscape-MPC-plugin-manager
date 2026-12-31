// PluginStore.cpp - ECHOSCAPE Plugin Store: browse and install ECHOSCAPE plugins on the MPC itself.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 ECHOSCAPE
//
// Load it on any track like an effect (it passes audio through untouched). Its touch screen lists the
// ECHOSCAPE catalog; INSTALL downloads a plugin over the MPC's Wi-Fi into the same "VST2 Plugins"
// folder this plugin sits in. New plugins show up after the MPC restarts.
// The CONTACT page has a QR code for feedback, ideas and bug reports by email.
//
// All network and file work is in store.h on a worker thread. This file maps the MPC framework's
// parameters to it: names, value texts and the host notifications that make the screen redraw.

#include "mpc_plugin.h"
#include "store.h"

class PluginStore : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Plugin Store";
        i.vendor = "ECHOSCAPE";
        i.uniqueId = MPC_FOURCC('E', 'c', 'P', 'S');   // == "uid" in plugin.json
        i.version = 1120;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        return i;
    }

    PluginStore() : mpc::Plugin(makeInfo())
    {
        using namespace store;
        for (int i = 0; i < kNumParams; ++i) addParam(makeParam(i));
        // Our folder is <...>/VST2 Plugins/ECHOSCAPE - VST - Plugin Store
        std::string own = mpc::pluginFolder(), vst2 = own;
        size_t s = vst2.find_last_of("/\\");
        std::string ownName = s == std::string::npos ? own : own.substr(s + 1);
        vst2 = s == std::string::npos ? "." : vst2.substr(0, s);
        if (const char* t = std::getenv("ECHOSCAPE_STORE_VST2")) vst2 = t;   // tests
        Ui ui;
        ui.setValue = [this](int i, float v) {
            fromStore() = true;
            set(i, v);
            fromStore() = false;                     // stores and calls parameterChanged (ignored for screen parameters)
            notifyHostParameterChanged(i); // the MPC redraws what is bound to it and re-reads its value text
        };
        store_.start(vst2, ownName, ui);
    }
    ~PluginStore() override { store_.stop(); }

    void parameterChanged(int index, float plain) override
    {
        if (fromStore() || (isButton(index) && plain >= 0.5f && isLift(index))) return;
        store_.press(index, plain);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        // an effect that changes nothing
        for (int c = 0; c < ctx.numOutputs; ++c) {
            float* out = ctx.outputs[c];
            const float* in = c < ctx.numInputs ? ctx.inputs[c] : nullptr;
            if (in && in != out) std::copy(in, in + ctx.numFrames, out);
            else if (!in) std::fill(out, out + ctx.numFrames, 0.f);
        }
    }

    bool formatValue(int index, float v, std::string& out) override
    {
        using namespace store;
        if (isTextParam(index) || (index >= pRowAct0 && index < pRowAct0 + kRows) || index == pDetAct || index == pDetRemove) {
            out = store_.text(index);
            if (out.empty()) out = " ";
            return true;
        }
        (void)v;
        return false;
    }

private:
    static bool& fromStore() { static thread_local bool f = false; return f; }   // a change the store made itself

    static bool isButton(int i)
    {
        using namespace store;
        return i == pPrev || i == pNext || i == pRefresh || i == pDetAct || i == pDetRemove || (i >= pRowAct0 && i < pRowAct0 + kRows);
    }
    // The MPC sends one tap on a drawn button as two presses with no release between: the finger going down, then
    // lifting (30-140 ms apart on a Live III, longer when the finger rests). So the press after one that counted is
    // its lift. While a button waits for its second tap ("TAP AGAIN"), that holds however long the finger rests:
    // one tap must never confirm itself.
    bool isLift(int i)
    {
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const long long down = downAt_[i].exchange(0);
        if (down && now - down < (store_.armedBy() == i ? 8000 : 800)) return true;
        downAt_[i].store(now);
        return false;
    }
    std::atomic<long long> downAt_[store::kNumParams] = {};   // when the press that counted came; 0 = none open

    static mpc::Param makeParam(int i)
    {
        using namespace store;
        char id[24], nm[24];
        auto row = [&](const char* base, int first) { std::snprintf(id, sizeof id, "%s%d", base, i - first + 1); std::snprintf(nm, sizeof nm, "%s %d", base, i - first + 1); };
        switch (i) {
            case pView: return mpc::choiceParam("view", "View", {"DISCOVER", "INSTALLED", "UPDATES", "SKINS", "PRESETS", "CONTROLLERS"}, 0);
            case pPage: return mpc::intParam("page", "Page", 0, 31, 0, "");
            case pPrev: return mpc::boolParam("prev", "Prev", false);
            case pNext: return mpc::boolParam("next", "Next", false);
            case pRefresh: return mpc::boolParam("refresh", "Refresh", false);
            case pSelect: return mpc::choiceParam("select", "Select", {"1", "2", "3", "4", "5"}, 0);
            case pDetThumb: return mpc::intParam("dthumb", "Det Thumb", 0, kNumThumbs + 1, 0, "");
            case pDetAct: return mpc::boolParam("dact", "Det Action", false);
            case pDetState: return mpc::intParam("dstate", "Det State", 0, kNumStates - 1, 0, "");
            case pDetRemove: return mpc::boolParam("dremove", "Remove", false);
            case pDetCanRemove: return mpc::boolParam("dcanrm", "Can Remove", false);
            case pOnline: return mpc::boolParam("online", "Online", false);
            case pDetSelected: return mpc::choiceParam("dsel", "Det Row", {"1", "2", "3", "4", "5"}, 0);
            default: break;
        }
        if (i >= pRowAct0 && i < pRowAct0 + kRows) { row("act", pRowAct0); return mpc::boolParam(id, nm, false); }
        if (i >= pRowState0 && i < pRowState0 + kRows) { row("state", pRowState0); return mpc::intParam(id, nm, 0, kNumStates - 1, 0, ""); }
        if (i >= pRowThumb0 && i < pRowThumb0 + kRows) { row("thumb", pRowThumb0); return mpc::intParam(id, nm, 0, kNumThumbs + 1, 0, ""); }
        // text lines: the value only flips to make the MPC re-read the text
        static const char* const names[] = {"Status", "Message", "Page Text", "Updates"};
        if (i >= pRowName0 && i < pRowName0 + kRows) row("name", pRowName0);
        else if (i >= pRowInfo0 && i < pRowInfo0 + kRows) row("info", pRowInfo0);
        else if (i >= pDetName && i <= pDetL4) { static const char* const d[] = {"dname", "dmeta", "dl1", "dl2", "dl3", "dl4"}; std::snprintf(id, sizeof id, "%s", d[i - pDetName]); std::snprintf(nm, sizeof nm, "Detail %d", i - pDetName + 1); }
        else { int k = i == pStatus ? 0 : i == pMessage ? 1 : i == pPageTxt ? 2 : 3; std::snprintf(id, sizeof id, "txt%d", k); std::snprintf(nm, sizeof nm, "%s", names[k]); }
        return mpc::floatParam(id, nm, 0.f, 1.f, 0.f, "", 0);
    }

    store::Store store_;
};

MPC_PLUGIN_ENTRY(PluginStore)
