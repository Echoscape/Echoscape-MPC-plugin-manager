// rfm1_engine.h - runs one .rfm1 firmware (an FM-1 firmware's host build compiled to WebAssembly) with wasm3.
//
// A port of RemoteFM1's browser engine (remotefm1 web/engines/rfm1/engine.js, GPL-3.0-only, by Quixotic7) to C++:
// the same checks on the module, the same boot sequence and the same clock (FM1VST's engine/device.cpp run_ms):
// tick(ms) once per device millisecond, frame() at ms 0 and every 15 ms or idle() otherwise, then audio() for every
// 128-frame block due at 44100 Hz.
//
// Threads: load() and boot() run on the plugin's loader thread, before the engine is handed to the audio thread.
// After that every call is made on the audio thread only, except the label and flash snapshots, which are copied
// out through small seqlocks for the UI thread.
//
// Not supported here (the browser engine has them): the Fantasy CFW file API ("fs1"), live audio input ("ain1")
// and skins. A module that needs "fs1" fails to link its imports and is refused.

#pragma once

#include "../third_party/wasm3/wasm3.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace rfm1 {

constexpr int kFs = 44100;          // the FM-1's audio rate
constexpr int kBlock = 128;         // frames per rfm1_audio call
constexpr int kNumKeys = 27;        // F3..G5
constexpr int kNumEnc = 7;
constexpr int kNumButtons = 14;
constexpr int kNumLabels = 49;      // FM1CORE_LBL_*: 0..7 knobs by role, 8..21 buttons, 22..48 keys
constexpr int kLabelLen = 12;       // 10 printable characters + NUL, rounded up
constexpr int kAbi = 6;

// fm1panel_t as wasm32 lays it out (core-api/fm1core.h): rfm1_layout 0..16
namespace P {
constexpr uint32_t size = 115384, keys = 0, buttons = 4, keys_tap = 8, buttons_tap = 12, enc = 16, master = 44,
                   key_vel = 48, key_lean = 75, led = 102, led_play_green = 146, lcd = 148, lcd_writes = 115348,
                   btn_id = 115352, enc_id = 115366, enc_dir = 115373, ready = 115380;
}
// fm1core_t (ABI 6), every pointer 32 bits: rfm1_layout 17..33
namespace C {
constexpr uint32_t size = 192, abi_version = 0, id = 4, name = 8, version = 12, source_url = 16, family = 20,
                   license = 24, gated = 28, flash_size = 32, button_names = 36, params = 92, nparams = 96,
                   panel = 100, keymap = 104, options = 108, boot_options = 112, midi_in = 136, midi_out_take = 140,
                   shutdown = 156, halted = 160, flash_stage = 164, flash = 168, flash_dirty = 172,
                   flash_sync = 176, credits = 188;
}
constexpr int32_t kLayout[] = {
    (int32_t)P::size, P::keys, P::buttons, P::keys_tap, P::buttons_tap, P::enc, P::master, P::key_vel, P::key_lean,
    P::led, P::led_play_green, P::lcd, P::lcd_writes, P::btn_id, P::enc_id, P::enc_dir, P::ready,
    C::size, C::abi_version, C::id, C::name, C::version, C::source_url, C::family, C::license, C::gated,
    C::flash_size, C::button_names, C::params, C::nparams, C::panel, C::keymap, C::options, C::credits};

constexpr uint32_t kStrCap = 1024, kWords = 16, kScratch = kStrCap + kWords + kBlock * 4 + 16;

// What the UI thread may read: copied out by the audio thread under a seqlock.
struct Labels
{
    std::atomic<uint32_t> seq{0};
    char text[kNumLabels][kLabelLen] = {};

    void write(int i, const char* s)
    {
        std::strncpy(text[i], s, kLabelLen - 1);
        text[i][kLabelLen - 1] = 0;
    }
    // Copies entry i into out; false when no label was ever given.
    bool read(int i, std::string& out) const
    {
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            uint32_t a = seq.load(std::memory_order_acquire);
            if (a == 0) return false;
            if (a & 1) continue;
            char tmp[kLabelLen];
            std::memcpy(tmp, text[i], kLabelLen);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq.load(std::memory_order_relaxed) == a)
            {
                tmp[kLabelLen - 1] = 0;
                out = tmp;
                return true;
            }
        }
        return false;
    }
};

class Engine
{
public:
    std::string error;          // why load() or boot() failed
    std::string id, name, version, license;
    std::string file;           // the .rfm1 file it came from (the plugin sets it)
    std::string buttonNames[kNumButtons];
    uint32_t flashSize = 0;
    bool hasMidiIn = false;
    Labels labels;
    // Flash snapshots for the project: the audio thread fills snap[1 - cur] and then flips cur; the UI thread
    // copies snap[cur]. Sized on the loader thread, never on the audio thread.
    std::vector<uint8_t> snap[2];
    std::atomic<int> snapCur{0};

    ~Engine()
    {
        if (runtime_) m3_FreeRuntime(runtime_);
        if (env_) m3_FreeEnvironment(env_);
    }

    // Parses and instantiates the module and checks it against fm1core ABI 6. Loader thread.
    bool load(std::vector<uint8_t>&& bytes)
    {
        wasm_ = std::move(bytes);   // wasm3 keeps pointers into the bytes: they live as long as the engine
        env_ = m3_NewEnvironment();
        if (!env_) return fail("out of memory");
        runtime_ = m3_NewRuntime(env_, 64 * 1024, this);
        if (!runtime_) return fail("out of memory");
        IM3Module module = nullptr;
        M3Result r = m3_ParseModule(env_, &module, wasm_.data(), (uint32_t)wasm_.size());
        if (r) return fail(std::string("not a WebAssembly module: ") + r);
        r = m3_LoadModule(runtime_, module);
        if (r) { m3_FreeModule(module); return fail(std::string("cannot load: ") + r); }
        module_ = module;
        if (!linkWasi()) return false;
        m3_SetModuleName(module_, "rfm1");

        if (!find("rfm1_version", fVersion_) || !find("rfm1_get", fGet_) || !find("rfm1_layout", fLayout_) ||
            !find("rfm1_alloc", fAlloc_) || !find("rfm1_free", fFree_) || !find("rfm1_options", fOptions_) ||
            !find("rfm1_boot_options", fBootOptions_) || !find("rfm1_init", fInit_) || !find("rfm1_tick", fTick_) ||
            !find("rfm1_frame", fFrame_) || !find("rfm1_idle", fIdle_) || !find("rfm1_audio", fAudio_) ||
            !find("rfm1_midi_in", fMidiIn_) || !find("rfm1_halted", fHalted_) ||
            !find("rfm1_flash_stage", fFlashStage_) || !find("rfm1_flash", fFlash_) ||
            !find("rfm1_flash_dirty", fFlashDirty_) || !find("rfm1_flash_sync", fFlashSync_))
            return false;
        // optional live panel labels (FM1VST docs/DYNAMIC-LABELS.md)
        if (m3_FindFunction(&fLabelsEpoch_, runtime_, "rfm1_labels_epoch") ||
            m3_FindFunction(&fLabel_, runtime_, "rfm1_label"))
            fLabelsEpoch_ = fLabel_ = nullptr;

        IM3Function init = nullptr;
        if (!m3_FindFunction(&init, runtime_, "_initialize") && !callV(init)) return fail("_initialize trapped");

        uint32_t v = 0;
        if (!call0(fVersion_, v) || v != 1) return fail("rfm1_version() is not 1");
        uint32_t d = 0;
        if (!call1(fGet_, kAbi, d) || d == 0) return fail("the module doesn't speak fm1core ABI 6");
        for (int i = 0; i <= (int)(sizeof(kLayout) / sizeof(kLayout[0])); ++i)
        {
            uint32_t got = 0;
            int32_t want = i < (int)(sizeof(kLayout) / sizeof(kLayout[0])) ? kLayout[i] : -1;
            if (!call1(fLayout_, (uint32_t)i, got) || (int32_t)got != want)
                return fail("rfm1_layout(" + std::to_string(i) + ") differs: built against another fm1core.h");
        }
        if (!inMem(d, C::size)) return fail("its descriptor is outside its memory");
        if (word(d + C::abi_version) != (uint32_t)kAbi) return fail("its descriptor's ABI is not 6");
        id = cstr(word(d + C::id));
        name = cstr(word(d + C::name));
        version = cstr(word(d + C::version));
        license = cstr(word(d + C::license));
        for (int i = 0; i < kNumButtons; ++i) buttonNames[i] = cstr(word(d + C::button_names + 4 * (uint32_t)i));
        hasMidiIn = word(d + C::midi_in) != 0;
        hasFlashStage_ = word(d + C::flash_stage) != 0;
        hasFlash_ = word(d + C::flash) != 0;
        hasFlashDirty_ = word(d + C::flash_dirty) != 0;
        hasFlashSync_ = word(d + C::flash_sync) != 0;
        hasHalted_ = word(d + C::halted) != 0;
        flashSize = hasFlash_ ? word(d + C::flash_size) : 0;
        panel_ = word(d + C::panel);
        if (!inMem(panel_, P::size)) return fail("its panel is outside its memory");

        uint32_t s = 0;
        if (!call1(fAlloc_, kScratch, s) || !inMem(s, kScratch)) return fail("rfm1_alloc failed");
        sStr_ = s;
        sWords_ = s + kStrCap;
        sAudio_ = (sWords_ + kWords + 3) & ~3u;
        return true;
    }

    // Power-on, from a saved flash image or none (an erased flash). Loader thread.
    bool boot(const std::vector<uint8_t>& flash)
    {
        if (hasFlashStage_)
        {
            if (!flash.empty())
            {
                uint32_t p = 0;
                if (!call1(fAlloc_, (uint32_t)flash.size(), p) || !inMem(p, (uint32_t)flash.size()))
                    return fail("no room for the saved flash");
                std::memcpy(mem() + p, flash.data(), flash.size());
                if (!callV(fFlashStage_, p, (uint32_t)flash.size())) return fail("rfm1_flash_stage trapped");
                callV(fFree_, p);
            }
            else if (!callV(fFlashStage_, 0u, 0u)) return fail("rfm1_flash_stage trapped");
        }
        std::strcpy((char*)mem() + sStr_, "fm1core:staged");
        if (!callV(fOptions_, sStr_, 0u, 0u, 1u)) return fail("rfm1_options trapped");
        if (!callV(fBootOptions_, (uint32_t)-1, 0u, (uint32_t)-1)) return fail("rfm1_boot_options trapped");
        mem()[panel_ + P::ready] = 2;
        if (!callV(fInit_, 0u)) return fail("the firmware stopped during its power-on");
        if (flashSize)
        {
            uint32_t p = 0;
            if (call0(fFlash_, p) && inMem(p, flashSize)) flashAt_ = p;
        }
        return true;
    }

    bool dead() const { return dead_; }
    uint32_t deviceMs() const { return ms_; }

    // ---- audio thread from here on -------------------------------------------------------------------------

    // The panel: keys and buttons held (bit masks), presses since the last call, encoder detents, MASTER.
    void setKeys(uint32_t held, uint32_t tapped, const uint8_t* vel)
    {
        if (dead_) return;
        uint8_t* m = mem() + panel_;
        const uint32_t mask = (1u << kNumKeys) - 1;
        held &= mask;
        tapped &= mask;
        for (int k = 0; k < kNumKeys; ++k) m[P::key_vel + k] = vel[k] > 127 ? 127 : vel[k];
        uint32_t old = rd32(m + P::keys);
        wr32(m + P::keys_tap, rd32(m + P::keys_tap) | (held & ~old) | tapped);
        wr32(m + P::keys, held);
    }
    void setButtons(uint32_t held, uint32_t tapped)
    {
        if (dead_) return;
        uint8_t* m = mem() + panel_;
        held &= 0x3fff;
        tapped &= 0x3fff;
        uint32_t old = rd32(m + P::buttons);
        wr32(m + P::buttons_tap, rd32(m + P::buttons_tap) | (held & ~old) | tapped);
        wr32(m + P::buttons, held);
    }
    void turn(int enc, int detents)
    {
        if (dead_ || enc < 0 || enc >= kNumEnc || detents == 0) return;
        uint8_t* m = mem() + panel_ + P::enc + 4 * enc;
        wr32(m, (uint32_t)((int32_t)rd32(m) + detents));
    }
    void setMaster(int value)
    {
        if (dead_) return;
        value = value < 0 ? 0 : value > 1023 ? 1023 : value;
        wr32(mem() + panel_ + P::master, (uint32_t)value);
    }

    // One USB-MIDI packet (cable 0): CIN | byte0 << 8 | byte1 << 16 | byte2 << 24. False when the firmware's
    // queue is full (try again next block).
    bool midiIn(uint32_t packet)
    {
        if (dead_ || !hasMidiIn) return true;
        uint32_t ok = 0;
        if (!call1(fMidiIn_, packet, ok)) return true;
        return ok != 0;
    }

    // The screen: 240 x 240 RGB565, stored big-endian by the firmware. Audio thread (it reads the firmware's memory).
    static constexpr int kLcdPx = 240 * 240;
    void copyLcd(uint16_t* out)
    {
        if (dead_) return;
        const uint8_t* p = mem() + panel_ + P::lcd;
        for (int i = 0; i < kLcdPx; ++i) out[i] = (uint16_t)(p[i * 2] << 8 | p[i * 2 + 1]);
    }

    // Renders one 128-frame block at 44100 Hz into out (interleaved int16 stereo), running the device clock as
    // far as it takes. Silence once the firmware has stopped.
    void renderBlock(int16_t* out)
    {
        while (!dead_ && !haveBlock_) runMs();
        if (dead_ || !haveBlock_) { std::memset(out, 0, kBlock * 4); return; }
        std::memcpy(out, mem() + sAudio_, kBlock * 4);
        haveBlock_ = false;
    }

    // Copies the live labels out for the UI thread when the firmware's epoch moved. Cheap when it did not.
    void pollLabels()
    {
        if (dead_ || !fLabelsEpoch_) return;
        uint32_t epoch = 0;
        if (!call0(fLabelsEpoch_, epoch) || epoch == 0 || epoch == labelsEpoch_) return;
        labelsEpoch_ = epoch;
        uint32_t s = labels.seq.load(std::memory_order_relaxed);
        labels.seq.store(s | 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (int i = 0; i < kNumLabels; ++i)
        {
            uint32_t p = 0;
            char tmp[kLabelLen] = {};
            if (call1(fLabel_, (uint32_t)i, p) && p && inMem(p, 1))
            {
                const uint8_t* src = mem() + p;
                uint32_t len = memSize_ - p;
                int n = 0;
                for (uint32_t j = 0; j < len && n < kLabelLen - 1 && src[j]; ++j)
                    if (src[j] >= 32 && src[j] < 127) tmp[n++] = (char)src[j];
            }
            labels.write(i, tmp);
        }
        labels.seq.store((s | 1) + 1, std::memory_order_release);
    }

    // True when the firmware changed its flash since the last snapshot. Then copies it into dst (flashSize
    // bytes), after asking the firmware to sync its writes.
    bool flashChanged(uint8_t* dst)
    {
        if (dead_ || !flashAt_ || !hasFlashDirty_) return false;
        uint32_t dirty = 0;
        if (!call0(fFlashDirty_, dirty) || !dirty) return false;
        if (hasFlashSync_) { uint32_t ignored = 0; call0(fFlashSync_, ignored); }
        std::memcpy(dst, mem() + flashAt_, flashSize);
        return true;
    }
    // The flash as it is now (for a copy made before the audio thread owns the engine).
    bool copyFlash(std::vector<uint8_t>& out)
    {
        if (!flashAt_ || dead_) return false;
        out.assign(mem() + flashAt_, mem() + flashAt_ + flashSize);
        return true;
    }

private:
    std::vector<uint8_t> wasm_;
    IM3Environment env_ = nullptr;
    IM3Runtime runtime_ = nullptr;
    IM3Module module_ = nullptr;
    IM3Function fVersion_ = nullptr, fGet_ = nullptr, fLayout_ = nullptr, fAlloc_ = nullptr, fFree_ = nullptr,
                fOptions_ = nullptr, fBootOptions_ = nullptr, fInit_ = nullptr, fTick_ = nullptr,
                fFrame_ = nullptr, fIdle_ = nullptr, fAudio_ = nullptr, fMidiIn_ = nullptr, fHalted_ = nullptr,
                fFlashStage_ = nullptr, fFlash_ = nullptr, fFlashDirty_ = nullptr, fFlashSync_ = nullptr,
                fLabelsEpoch_ = nullptr, fLabel_ = nullptr;
    bool hasFlashStage_ = false, hasFlash_ = false, hasFlashDirty_ = false, hasFlashSync_ = false,
         hasHalted_ = false;
    uint32_t panel_ = 0, sStr_ = 0, sWords_ = 0, sAudio_ = 0, flashAt_ = 0;
    uint32_t memSize_ = 0;
    uint8_t* memBase_ = nullptr;
    bool dead_ = false, haveBlock_ = false;
    uint32_t ms_ = 0, lastFrame_ = 0;
    uint64_t framesDone_ = 0;
    uint32_t labelsEpoch_ = 0;

    bool fail(const std::string& why)
    {
        if (error.empty()) error = why;
        dead_ = true;
        return false;
    }

    bool find(const char* fn, IM3Function& f)
    {
        if (m3_FindFunction(&f, runtime_, fn)) return fail(std::string("it has no export ") + fn);
        return true;
    }

    // The memory never moves (the format requires a fixed size), but ask wasm3 each time it may have been
    // created, and cache it once it exists.
    uint8_t* mem()
    {
        if (!memBase_)
        {
            size_t size = 0;
            memBase_ = m3_GetMemory(module_, &size, 0);
            memSize_ = (uint32_t)size;
        }
        return memBase_;
    }
    bool inMem(uint32_t p, uint32_t n)
    {
        mem();
        return p != 0 && memBase_ && (uint64_t)p + n <= memSize_;
    }
    uint32_t word(uint32_t p) { return inMem(p, 4) ? rd32(mem() + p) : 0; }
    std::string cstr(uint32_t p)
    {
        if (!inMem(p, 1)) return std::string();
        std::string s;
        const uint8_t* m = mem();
        for (uint32_t i = p; i < memSize_ && i < p + 256 && m[i]; ++i) s += (char)m[i];
        return s;
    }
    static uint32_t rd32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
    static void wr32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }

    template <typename... A>
    bool callV(IM3Function f, A... args)
    {
        if (dead_ || !f) return false;
        if (m3_CallV(f, args...)) { dead_ = true; return false; }
        return true;
    }
    bool call0(IM3Function f, uint32_t& out)
    {
        if (!callV(f)) return false;
        return !m3_GetResultsV(f, &out);
    }
    bool call1(IM3Function f, uint32_t a, uint32_t& out)
    {
        if (!callV(f, a)) return false;
        return !m3_GetResultsV(f, &out);
    }

    // one device millisecond
    void runMs()
    {
        const uint32_t ms = ms_++;
        const bool frame = ms == 0 || ms - lastFrame_ >= 15;
        if (!callV(fTick_, ms)) return;
        if (frame) { lastFrame_ = ms; if (!callV(fFrame_)) return; }
        else if (!callV(fIdle_)) return;
        if (framesDone_ + kBlock <= (uint64_t)ms * kFs / 1000)
        {
            if (!callV(fAudio_, sAudio_, (uint32_t)kBlock)) return;
            framesDone_ += kBlock;
            haveBlock_ = true;
        }
    }

    // ---- WASI: fd_write is accepted and dropped, the rest answer EBADF, the clock is 0 (the firmware's time
    // is tick's), proc_exit ends the instance.
    static m3ApiRawFunction(wasiFdWrite)
    {
        (void)runtime; (void)_ctx; (void)_mem;
        m3ApiReturnType(int32_t);
        m3ApiGetArg(int32_t, fd);
        m3ApiGetArgMem(uint32_t*, iovs);
        m3ApiGetArg(int32_t, n);
        m3ApiGetArgMem(uint32_t*, nwritten);
        (void)fd;
        m3ApiCheckMem(iovs, (size_t)(n < 0 ? 0 : n) * 8);
        m3ApiCheckMem(nwritten, 4);
        uint32_t total = 0;
        for (int i = 0; i < n; ++i) { uint32_t len; std::memcpy(&len, (uint8_t*)iovs + 8 * i + 4, 4); total += len; }
        std::memcpy(nwritten, &total, 4);
        m3ApiReturn(0);
    }
    static m3ApiRawFunction(wasiBadf)
    {
        (void)runtime; (void)_ctx; (void)_mem;
        m3ApiReturnType(int32_t);
        m3ApiReturn(8);
    }
    static m3ApiRawFunction(wasiClock)
    {
        (void)runtime; (void)_ctx; (void)_mem;
        m3ApiReturnType(int32_t);
        m3ApiGetArg(int32_t, clockId);
        m3ApiGetArg(int64_t, precision);
        m3ApiGetArgMem(uint64_t*, out);
        (void)clockId; (void)precision;
        m3ApiCheckMem(out, 8);
        uint64_t zero = 0;
        std::memcpy(out, &zero, 8);
        m3ApiReturn(0);
    }
    static m3ApiRawFunction(wasiExit)
    {
        (void)runtime; (void)_ctx; (void)_mem;
        m3ApiGetArg(int32_t, code);
        (void)code;
        m3ApiTrap(m3Err_trapExit);
    }

    bool linkWasi()
    {
        const char* W = "wasi_snapshot_preview1";
        struct L { const char* name; const char* sig; M3RawCall fn; } links[] = {
            {"fd_write", "i(iiii)", wasiFdWrite}, {"fd_read", "i(iiii)", wasiBadf}, {"fd_close", "i(i)", wasiBadf},
            {"fd_seek", "i(iIii)", wasiBadf}, {"clock_time_get", "i(iIi)", wasiClock}, {"proc_exit", "v(i)", wasiExit}};
        for (const L& l : links)
        {
            M3Result r = m3_LinkRawFunction(module_, W, l.name, l.sig, l.fn);
            if (r && r != m3Err_functionLookupFailed) return fail(std::string("cannot link ") + l.name + ": " + r);
        }
        return true;
    }
};

} // namespace rfm1
