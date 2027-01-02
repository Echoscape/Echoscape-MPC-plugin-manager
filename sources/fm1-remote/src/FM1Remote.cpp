// FM1 Remote - an MPC instrument plugin by ECHOSCAPE
// SPDX-License-Identifier: GPL-3.0-only
//
// Runs FM-1 firmwares (.rfm1 files: a firmware's host build compiled to WebAssembly, the files RemoteFM1's apps
// and remotefm1.com play) on the MPC itself, as an instrument.
//
// Signal flow
//   MPC MIDI (pads, keys, an FM-1 or SMK-37 played as a USB or Bluetooth MIDI keyboard)
//     -> the FM-1's 27 keys (F3..G5; notes outside fold in by octaves), and/or the firmware's own MIDI input
//   Q-Links / screen controls -> the FM-1's 7 encoders, MASTER pot and 14 buttons
//   firmware (wasm3, on the audio thread, 44.1 kHz in 128-frame blocks)
//     -> resampled to the MPC's rate (cubic) -> Volume -> stereo out
//
// The firmwares live in Content/firmware/*.rfm1 inside the plugin folder; the Firmware parameter picks one by its
// place in that list (sorted by file name). Loading happens on a loader thread, never on the audio thread: the new
// engine is handed over through an atomic pointer, and the old one goes back to the loader thread to be freed.
//
// The firmware's flash (its saved patches and settings) is kept in the MPC project with the plugin's state, and
// restored when the project loads.
//
// What it cannot do on a standalone MPC (the SDK's limits, docs/host-contract.md and faq-and-legal.md): draw the
// FM-1's 240x240 screen (plugin screens are JSON skins, no drawing from code), or send MIDI to an FM-1 (the MPC
// discards plugin MIDI output). Knob names and values the firmware publishes show as the encoders' value text.

#include "mpc_plugin.h"
#include "mpc_resources.h"
#include "rfm1_engine.h"
#if defined(__linux__)
#define FM1R_SCREEN 1
#include "screen/screens_ovl.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

// Parameter order is permanent: projects store values by index. Append new ones at the end.
enum ParamIndex
{
    kVolume = 0,      // dB, applied after the firmware (parameter 0: harmless when the host nudges it)
    kFirmware,        // 1..the number of firmwares, the place in Content/firmware's sorted list
    kMidiMode,        // Keys / Firmware MIDI / Both
    kEnc0,            // 7 encoders, matrix order (default roles SELECT ALGO KNOB1..4 PRESETS)
    kEnc6 = kEnc0 + 6,
    kMaster,          // MASTER pot, 0..100 %
    kBtn0,            // 14 buttons, matrix order: OCT- OCT+ FX SEL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC
    kBtn13 = kBtn0 + 13,
    kNumParams
};

constexpr int kMaxFirmwares = 999;  // only a guard: the Firmware knob's range is the number of files found
constexpr int kEncRange = 256;      // detents of travel each encoder parameter offers (it starts in the middle)
constexpr int kFirstKeyNote = 53;   // F3: FM-1 key 0
constexpr uint32_t kBootMs = 600;   // device time before the keys reach a newly started firmware

const char* const kEncNames[rfm1::kNumEnc] = {"Select", "Algo", "Knob 1", "Knob 2", "Knob 3", "Knob 4", "Presets"};
const char* const kEncIds[rfm1::kNumEnc] = {"enc_select", "enc_algo", "enc_knob1", "enc_knob2", "enc_knob3",
                                             "enc_knob4", "enc_presets"};
// each encoder's live label: FM1CORE_LBL_* knob order is SELECT ALGO PRESETS KNOB1..4 MASTER
const int kEncLabel[rfm1::kNumEnc] = {0, 1, 3, 4, 5, 6, 2};
const char* const kBtnNames[rfm1::kNumButtons] = {"Oct -", "Oct +", "FX", "Sel", "Env", "LFO", "Edit",
                                                   "Glo", "Home", "Save", "Arp", "Seq", "Play", "Rec"};
const char* const kBtnIds[rfm1::kNumButtons] = {"btn_octdown", "btn_octup", "btn_fx", "btn_sel", "btn_env",
                                                 "btn_lfo", "btn_edit", "btn_glo", "btn_home", "btn_save",
                                                 "btn_arp", "btn_seq", "btn_play", "btn_rec"};

// Firmware files in Content/firmware, sorted by name. Read once, in the constructor.
std::vector<std::string> scanFirmwares()
{
    std::vector<std::string> files;
    const std::string dir = mpc::contentPath("firmware");
    if (DIR* d = opendir(dir.c_str()))
    {
        while (dirent* e = readdir(d))
        {
            std::string n = e->d_name;
            if (n.size() > 5 && n.compare(n.size() - 5, 5, ".rfm1") == 0 && n[0] != '.') files.push_back(n);
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end());
    if ((int)files.size() > kMaxFirmwares) files.resize(kMaxFirmwares);
    return files;
}

// Content/preset-order.txt: the firmware files to list first in the MPC's preset list, one name per line. The shipped
// list holds the ones that sound when a pad is played; sequencers, games and heavy ones follow by file name.
std::vector<std::string> readPresetOrder()
{
    std::vector<std::string> names;
    std::string text, line;
    if (!mpc::readTextFile(mpc::contentPath("preset-order.txt"), text)) return names;
    text += '\n';
    for (char c : text)
    {
        if (c == '\r') continue;
        if (c != '\n') { line += c; continue; }
        if (!line.empty() && line[0] != '#') names.push_back(line);
        line.clear();
    }
    return names;
}

// A firmware file name without ".rfm1" and its version: "felucca-1.8.4.rfm1" -> "felucca 1.8.4"
std::string displayName(const std::string& file)
{
    std::string s = file.substr(0, file.size() - 5);
    std::replace(s.begin(), s.end(), '_', ' ');
    std::replace(s.begin(), s.end(), '-', ' ');
    return s;
}

} // namespace

class FM1Remote : public mpc::Plugin
{
public:
    FM1Remote() : mpc::Plugin(makeInfo())
    {
        firmwares_ = scanFirmwares();
        // Felucca is the default when it is there (a DX7-style synth that plays from the first key).
        int def = 1;
        for (size_t i = 0; i < firmwares_.size(); ++i)
            if (firmwares_[i].rfind("felucca-", 0) == 0) { def = (int)i + 1; break; }

        addParam(mpc::floatParam("volume", "Volume", -40.0f, 6.0f, 0.0f, "dB", 1));
        addParam(mpc::intParam("firmware", "Firmware", 1, std::max(2, (int)firmwares_.size()), def, ""));
        addParam(mpc::choiceParam("midi_mode", "MIDI To", {"Keys", "Firmware", "Both"}, 0));
        for (int i = 0; i < rfm1::kNumEnc; ++i)
            addParam(mpc::intParam(kEncIds[i], kEncNames[i], 0, kEncRange, kEncRange / 2, ""));
        addParam(mpc::floatParam("master", "Master", 0.0f, 100.0f, 75.0f, "%", 0));
        for (int i = 0; i < rfm1::kNumButtons; ++i)
            addParam(mpc::boolParam(kBtnIds[i], kBtnNames[i], false));

        addFirmwarePresets(def);

        for (int i = 0; i < rfm1::kNumEnc; ++i) encLast_[i] = kEncRange / 2;
        for (int i = 0; i < rfm1::kNumButtons; ++i) btnLast_[i] = false;

        requestedSlot_.store(def);
        load(def, {}, 0);   // the UI thread: the first firmware is ready before the first block
        loader_ = std::thread([this] { loaderLoop(); });
        startScreen();
    }

    ~FM1Remote() override
    {
#if FM1R_SCREEN
        screens_stop(&ovl_);   // first: the screen thread reads lcd_
#endif
        {
            std::lock_guard<std::mutex> lock(loaderMutex_);
            quit_ = true;
        }
        loaderWake_.notify_all();
        if (loader_.joinable()) loader_.join();
        delete active_;
        delete pending_.exchange(nullptr);
        delete retired_.exchange(nullptr);
    }

    void prepare(double sampleRate, int maxBlockSize) override
    {
        (void)maxBlockSize;
        hostRate_ = sampleRate > 1000.0 ? sampleRate : 44100.0;
        step_ = (double)rfm1::kFs / hostRate_;
        reset();
    }

    void reset() override
    {
        gain_ = dbToGain(get(kVolume));
        keysHeld_ = 0;
        keysTapped_ = 0;
        std::fill(std::begin(keyVel_), std::end(keyVel_), 0);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        adoptPendingEngine();

        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        const int n = ctx.numFrames;
        const int midiMode = getInt(kMidiMode);

        rfm1::Engine* e = active_;
        if (!e || e->dead())
        {
            // no firmware (none found, still loading, or it stopped): silence
            return;
        }

        // the panel, from the parameters
        for (int i = 0; i < rfm1::kNumEnc; ++i)
        {
            int v = getInt(kEnc0 + i);
            if (v != encLast_[i]) { e->turn(i, v - encLast_[i]); encLast_[i] = v; }
        }
        e->setMaster((int)std::lround(get(kMaster) * 10.23f));
        uint32_t tapped = 0;
        for (int i = 0; i < rfm1::kNumButtons; ++i)
        {
            bool b = getBool(kBtn0 + i);
            if (b != btnLast_[i]) { tapped |= 1u << i; btnLast_[i] = b; }   // every change is one press
        }
        e->setButtons(0, tapped);

        // MIDI: to the keys and / or the firmware's MIDI input
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            const mpc::MidiEvent& m = ctx.midi[i];
            if (midiMode != 1) midiToKeys(m);
            if (midiMode != 0) queueMidi(m);
        }
        // Firmwares ignore the keys while they start up (Felucca shows its splash for about half a second), so a
        // key held from the first block would be lost: hold the keys back until then, and press the held ones as
        // the firmware is ready.
        if (e->deviceMs() >= kBootMs)
        {
            if (!keysLive_) { keysTapped_ |= keysHeld_; keysLive_ = true; }
            e->setKeys(keysHeld_, keysTapped_, keyVel_);
            keysTapped_ = 0;
        }
        flushMidi(e);

        // render, resampling 44.1 kHz to the host rate (cubic Hermite)
        const float target = dbToGain(get(kVolume));
        for (int i = 0; i < n; ++i)
        {
            while (pos_ >= 1.0)
            {
                pos_ -= 1.0;
                pushFrame(e);
            }
            const float t = (float)pos_;
            const float l = hermite(histL_, t), r = hermite(histR_, t);
            gain_ += 0.002f * (target - gain_);
            outL[i] = l * gain_;
            if (outR) outR[i] = r * gain_;
            pos_ += step_;
        }

        e->pollLabels();
        // the opt-in screen: a copy of the firmware's screen for the screen thread, about 30 times a second
        if (screenOn_)
        {
            samplesSinceLcd_ += n;
            if (samplesSinceLcd_ >= hostRate_ / 30 && lcdMutex_.try_lock())   // never waits on the screen thread
            {
                samplesSinceLcd_ = 0;
                e->copyLcd(lcd_);
                ++lcdSeq_;
                lcdMutex_.unlock();
            }
        }
        // the flash: snapshot it for the project when the firmware saved something (looked at every 2 s)
        samplesSinceFlash_ += n;
        if (samplesSinceFlash_ >= hostRate_ * 2 && e->flashSize)
        {
            samplesSinceFlash_ = 0;
            const int next = 1 - e->snapCur.load(std::memory_order_acquire);
            std::vector<uint8_t>& dst = e->snap[next];
            if (dst.size() == e->flashSize && e->flashChanged(dst.data()))
                e->snapCur.store(next, std::memory_order_release);
        }
    }

    void parameterChanged(int index, float plainValue) override
    {
        if (index == kFirmware)
        {
            int slot = (int)std::lround(plainValue);
            if (slot != requestedSlot_.load()) requestLoad(slot, {});
        }
    }

    bool formatValue(int index, float plainValue, std::string& out) override
    {
        if (index == kFirmware)
        {
            int slot = (int)std::lround(plainValue);
            if (firmwares_.empty()) { out = "None found"; return true; }
            if (slot < 1 || slot > (int)firmwares_.size()) { out = "-"; return true; }
            out = displayName(firmwares_[(size_t)slot - 1]);
            std::lock_guard<std::mutex> lock(statusMutex_);
            if (slot == statusSlot_ && !status_.empty()) out += " (" + status_ + ")";
            return true;
        }
        std::lock_guard<std::mutex> lock(engineMutex_);
        rfm1::Engine* shown = shown_.load(std::memory_order_acquire);
        if (index >= kEnc0 && index <= kEnc6 && shown)
        {
            std::string label;
            if (shown->labels.read(kEncLabel[index - kEnc0], label) && !label.empty()) { out = label; return true; }
        }
        if (index >= kBtn0 && index <= kBtn13 && shown)
        {
            std::string label;
            const int b = index - kBtn0;
            if (shown->labels.read(8 + b, label) && !label.empty()) { out = label; return true; }
            if (!shown->buttonNames[b].empty()) { out = shown->buttonNames[b]; return true; }
        }
        return false;
    }

    // State: the firmware's file name and its flash, so the project reopens with the same patches.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        // The chosen firmware, which may still be loading: the one running is then not the one to save.
        const int slot = requestedSlot_.load();
        std::string file;
        if (slot >= 1 && slot <= (int)firmwares_.size()) file = firmwares_[(size_t)slot - 1];
        std::vector<uint8_t> flash;
        {
            std::lock_guard<std::mutex> lock(engineMutex_);
            rfm1::Engine* e = shown_.load(std::memory_order_acquire);
            if (e && (file.empty() || e->file == file))
            {
                file = e->file;
                flash = e->snap[e->snapCur.load(std::memory_order_acquire)];
            }
            else if (file == restoredFile_) flash = restoredFlash_;   // restored, not yet taken by the audio thread
        }
        auto put32 = [&out](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(v >> (8 * i))); };
        out.insert(out.end(), {'F', 'M', '1', 'R'});
        put32(1);   // state version
        put32((uint32_t)file.size());
        out.insert(out.end(), file.begin(), file.end());
        const bool haveFlash = !flash.empty();
        put32(haveFlash ? (uint32_t)flash.size() : 0u);
        if (haveFlash) out.insert(out.end(), flash.begin(), flash.end());
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        size_t at = 0;
        auto get32 = [&](uint32_t& v) {
            if (at + 4 > size) return false;
            v = (uint32_t)data[at] | (uint32_t)data[at + 1] << 8 | (uint32_t)data[at + 2] << 16 |
                (uint32_t)data[at + 3] << 24;
            at += 4;
            return true;
        };
        if (size < 8 || std::memcmp(data, "FM1R", 4) != 0) return;
        at = 4;
        uint32_t version = 0, nameLen = 0, flashLen = 0;
        if (!get32(version) || version != 1 || !get32(nameLen) || at + nameLen > size) return;
        std::string file((const char*)data + at, nameLen);
        at += nameLen;
        if (!get32(flashLen) || at + flashLen > size) return;
        std::vector<uint8_t> flash(data + at, data + at + flashLen);

        // find the firmware by name: its place in the list may have moved since the project was saved
        int slot = getInt(kFirmware);
        for (size_t i = 0; i < firmwares_.size(); ++i)
            if (firmwares_[i] == file) { slot = (int)i + 1; break; }
        // the UI thread may block: load now, so the project plays as soon as it is open
        // First drop any load the restored parameters asked for: it has no flash, and must not replace this one.
        uint64_t serial;
        {
            std::lock_guard<std::mutex> lock(loaderMutex_);
            serial = ++wantSerial_;
            doneSerial_ = serial;
            latestSerial_.store(serial);
        }
        requestedSlot_.store(slot);
        if (getInt(kFirmware) != slot) set(kFirmware, (float)slot);   // the knob follows the file when its place in the list has moved
        {
            std::lock_guard<std::mutex> lock(engineMutex_);
            restoredFile_ = file;
            restoredFlash_ = flash;
        }
        load(slot, flash, serial);
    }

private:
    // One preset per firmware, so they can be picked by name. Preset 0 is the default firmware: the MPC selects it
    // when it loads the plugin.
    void addFirmwarePresets(int def)
    {
        if (firmwares_.empty()) return;
        std::vector<int> order{def};
        auto add = [&order](int slot) {
            if (std::find(order.begin(), order.end(), slot) == order.end()) order.push_back(slot);
        };
        for (const std::string& name : readPresetOrder())
        {
            auto it = std::find(firmwares_.begin(), firmwares_.end(), name);
            if (it != firmwares_.end()) add((int)(it - firmwares_.begin()) + 1);
        }
        for (int slot = 1; slot <= (int)firmwares_.size(); ++slot) add(slot);

        std::vector<float> values;
        for (int i = 0; i < numParams(); ++i) values.push_back(param(i).def);
        for (int slot : order)
        {
            values[kFirmware] = (float)slot;
            addProgram(displayName(firmwares_[(size_t)slot - 1]).c_str(), values);
        }
    }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "FM1 Remote";
        info.vendor = "ECHOSCAPE";   // must match plugin.json "manufacturer"
        info.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);
        info.version = 1000;
        info.isInstrument = true;
        info.numInputs = 0;
        info.numOutputs = 2;
        info.tailSamples = 0;
        return info;
    }

    static constexpr char kUid[5] = "E4JL";

    static float dbToGain(float dB) { return std::pow(10.0f, dB / 20.0f); }

    static float hermite(const float* h, float t)
    {
        // h[0..3] = x[-1], x[0], x[1], x[2]; t in [0, 1) between x[0] and x[1]
        const float c1 = 0.5f * (h[2] - h[0]);
        const float c2 = h[0] - 2.5f * h[1] + 2.0f * h[2] - 0.5f * h[3];
        const float c3 = 0.5f * (h[3] - h[0]) + 1.5f * (h[1] - h[2]);
        return ((c3 * t + c2) * t + c1) * t + h[1];
    }

    void pushFrame(rfm1::Engine* e)
    {
        if (blockPos_ >= rfm1::kBlock)
        {
            e->renderBlock(block_);
            blockPos_ = 0;
        }
        const float l = block_[2 * blockPos_] * (1.0f / 32768.0f);
        const float r = block_[2 * blockPos_ + 1] * (1.0f / 32768.0f);
        ++blockPos_;
        for (int k = 0; k < 3; ++k) { histL_[k] = histL_[k + 1]; histR_[k] = histR_[k + 1]; }
        histL_[3] = l;
        histR_[3] = r;
    }

    // MIDI notes -> the FM-1's keys (F3..G5); notes outside fold in by octaves.
    void midiToKeys(const mpc::MidiEvent& m)
    {
        if (m.isNoteOn() || m.isNoteOff())
        {
            int k = m.note() - kFirstKeyNote;
            while (k < 0) k += 12;
            while (k >= rfm1::kNumKeys) k -= 12;
            const uint32_t bit = 1u << k;
            if (m.isNoteOn())
            {
                keyVel_[k] = (uint8_t)std::max(1, m.velocity());
                if (keysHeld_ & bit) keysTapped_ |= bit;   // struck again while held
                keysHeld_ |= bit;
            }
            else keysHeld_ &= ~bit;
        }
        else if (m.isAllNotesOff()) keysHeld_ = 0;
    }

    // MIDI -> USB-MIDI packets for the firmware's own MIDI input (cable 0)
    void queueMidi(const mpc::MidiEvent& m)
    {
        if (m.size == 0 || m.data[0] < 0x80 || m.data[0] >= 0xF0) return;
        const uint32_t packet = (uint32_t)(m.data[0] >> 4) | (uint32_t)m.data[0] << 8 |
                                (uint32_t)(m.size > 1 ? m.data[1] : 0) << 16 |
                                (uint32_t)(m.size > 2 ? m.data[2] : 0) << 24;
        const int next = (midiTail_ + 1) % kMidiQueue;
        if (next == midiHead_) return;   // full: drop
        midiQueue_[midiTail_] = packet;
        midiTail_ = next;
    }
    void flushMidi(rfm1::Engine* e)
    {
        while (midiHead_ != midiTail_)
        {
            if (!e->midiIn(midiQueue_[midiHead_])) break;   // the firmware's queue is full: next block
            midiHead_ = (midiHead_ + 1) % kMidiQueue;
        }
    }

    // ---- engines: built on the loader thread, swapped in on the audio thread -----------------------------

    void requestLoad(int slot, std::vector<uint8_t> flash)
    {
        {
            std::lock_guard<std::mutex> lock(loaderMutex_);
            wantSlot_ = slot;
            wantFlash_ = std::move(flash);
            latestSerial_.store(++wantSerial_);
        }
        requestedSlot_.store(slot);
        loaderWake_.notify_all();
    }

    // Audio thread: take a newly loaded engine, hand the old one back to be freed.
    void adoptPendingEngine()
    {
        // the loader has not freed the previous one yet: take the new engine next block
        if (retired_.load(std::memory_order_acquire) != nullptr) return;
        rfm1::Engine* fresh = pending_.exchange(nullptr, std::memory_order_acq_rel);
        if (!fresh) return;
        rfm1::Engine* old = active_;
        active_ = fresh;
        shown_.store(fresh, std::memory_order_release);
        blockPos_ = rfm1::kBlock;
        pos_ = 1.0;
        std::fill(std::begin(histL_), std::end(histL_), 0.0f);
        std::fill(std::begin(histR_), std::end(histR_), 0.0f);
        for (int i = 0; i < rfm1::kNumEnc; ++i) encLast_[i] = getInt(kEnc0 + i);
        for (int i = 0; i < rfm1::kNumButtons; ++i) btnLast_[i] = getBool(kBtn0 + i);
        midiHead_ = midiTail_ = 0;
        keysLive_ = false;
        if (old) retired_.store(old, std::memory_order_release);   // the loader thread frees it
    }

    void loaderLoop()
    {
        std::unique_lock<std::mutex> lock(loaderMutex_);
        while (!quit_)
        {
            loaderWake_.wait_for(lock, std::chrono::milliseconds(100));
            if (quit_) break;
            if (rfm1::Engine* old = retired_.exchange(nullptr))
            {
                std::lock_guard<std::mutex> engineLock(engineMutex_);
                delete old;
            }
            if (wantSerial_ == doneSerial_) continue;
            const uint64_t serial = doneSerial_ = wantSerial_;
            const int slot = wantSlot_;
            std::vector<uint8_t> flash = std::move(wantFlash_);
            lock.unlock();
            load(slot, flash, serial);
            lock.lock();
        }
    }

    // serial: which request this is. One that a newer request has overtaken is dropped.
    void load(int slot, const std::vector<uint8_t>& flash, uint64_t serial)
    {
        std::lock_guard<std::mutex> one(loadMutex_);
        if (serial != latestSerial_.load()) return;
        setStatus(slot, "loading");
        if (slot < 1 || slot > (int)firmwares_.size()) { setStatus(slot, "not found"); return; }
        const std::string file = firmwares_[(size_t)slot - 1];
        std::vector<uint8_t> bytes;
        if (!mpc::readFile(mpc::contentPath("firmware/" + file), bytes)) { setStatus(slot, "cannot read"); return; }
        std::unique_ptr<rfm1::Engine> e(new rfm1::Engine());
        if (!e->load(std::move(bytes)) || !e->boot(flash))
        {
            setStatus(slot, "error: " + e->error);
            return;
        }
        // flash snapshots for the project, sized for this firmware
        std::vector<uint8_t> first;
        if (e->copyFlash(first))
        {
            e->snap[1].assign(first.size(), 0);
            e->snap[0] = std::move(first);
        }
        e->file = file;
        if (serial != latestSerial_.load()) return;
        setStatus(slot, "");
        // a newer engine replaces one the audio thread has not taken yet
        if (rfm1::Engine* stale = pending_.exchange(e.release(), std::memory_order_acq_rel))
        {
            std::lock_guard<std::mutex> engineLock(engineMutex_);
            delete stale;
        }
    }

    void setStatus(int slot, const std::string& s)
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        statusSlot_ = slot;
        status_ = s;
    }

    // The firmware's screen on the MPC's display, off unless Content/screen-on.txt exists. It is not part of the
    // MPC Plugin SDK: it finds MPC's display inside MPC's own process and paints into its picture (FM1EXXL's code, in
    // src/screen/), which Akai neither supports nor promises to keep working. README "The screen (opt-in)".
    void startScreen()
    {
#if FM1R_SCREEN
        const std::string dir = mpc::contentFolder();
        if (dir.empty()) return;
        FILE* on = std::fopen((dir + "/screen-on.txt").c_str(), "rb");
        if (!on) return;
        std::fclose(on);
        for (uint16_t& px : lcd_) px = 0x0841;   // near black until the first copy
        screenOn_ = true;
        ovl_source_t src = {};
        src.ctx = this;
        src.fetch = [](void* ctx, int, uint16_t* dst) -> unsigned {
            FM1Remote* self = (FM1Remote*)ctx;
            std::lock_guard<std::mutex> lock(self->lcdMutex_);
            std::memcpy(dst, self->lcd_, sizeof self->lcd_);
            return self->lcdSeq_;
        };
        src.selected = [](void*) { return 0; };
        screens_start(&ovl_, dir.c_str(), src);
#endif
    }

    std::vector<std::string> firmwares_;

    // the opt-in screen
    bool screenOn_ = false;
    double samplesSinceLcd_ = 0;
    std::mutex lcdMutex_;
    uint16_t lcd_[rfm1::Engine::kLcdPx] = {};
    unsigned lcdSeq_ = 1;
#if FM1R_SCREEN
    overlay_t ovl_ = {};
#endif

    // audio thread
    rfm1::Engine* active_ = nullptr;
    int16_t block_[rfm1::kBlock * 2] = {};
    int blockPos_ = rfm1::kBlock;
    double pos_ = 1.0, step_ = 1.0, hostRate_ = 44100.0, samplesSinceFlash_ = 0;
    float histL_[4] = {}, histR_[4] = {};
    float gain_ = 1.0f;
    int encLast_[rfm1::kNumEnc] = {};
    bool btnLast_[rfm1::kNumButtons] = {};
    uint32_t keysHeld_ = 0, keysTapped_ = 0;
    bool keysLive_ = false;
    uint8_t keyVel_[rfm1::kNumKeys] = {};
    static constexpr int kMidiQueue = 256;
    uint32_t midiQueue_[kMidiQueue] = {};
    int midiHead_ = 0, midiTail_ = 0;

    // shared
    std::atomic<rfm1::Engine*> pending_{nullptr}, retired_{nullptr}, shown_{nullptr};
    std::atomic<int> requestedSlot_{0};
    std::mutex engineMutex_;   // the UI thread's reads of shown_ against the loader freeing an engine
    std::string restoredFile_;              // the last project state: saved again if no audio has run since
    std::vector<uint8_t> restoredFlash_;   // (both guarded by engineMutex_)
    std::mutex loadMutex_;     // one load() at a time (UI thread and loader thread)

    // loader thread
    std::thread loader_;
    std::mutex loaderMutex_;
    std::condition_variable loaderWake_;
    bool quit_ = false;
    int wantSlot_ = 0;
    std::vector<uint8_t> wantFlash_;
    uint64_t wantSerial_ = 0, doneSerial_ = 0;   // guarded by loaderMutex_
    std::atomic<uint64_t> latestSerial_{0};

    std::mutex statusMutex_;
    int statusSlot_ = 0;
    std::string status_;
};

MPC_PLUGIN_ENTRY(FM1Remote)
