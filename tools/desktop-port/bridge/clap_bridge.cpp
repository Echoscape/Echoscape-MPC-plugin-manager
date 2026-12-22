// ECHOSCAPE desktop bridge: runs an MPC Plugin Builder SDK plugin as a CLAP plugin.
//
// The plugin's own source (the same file that is built for the MPC) is compiled into this
// library unchanged. Its VST2-style entry point (VSTPluginMain) creates the instance and this
// bridge drives it through that ABI: audio, MIDI, transport and saved state go through exactly
// the paths the MPC uses, so a sound made on the MPC plays the same on the desktop.
// clap-wrapper turns the resulting CLAP into a VST3.
//
// Configured by compile definitions (see desktop/CMakeLists.txt):
//   ECHO_CLAP_ID, ECHO_NAME, ECHO_VENDOR, ECHO_URL, ECHO_VERSION, ECHO_DESCRIPTION,
//   ECHO_IS_INSTRUMENT (0/1), ECHO_FEATURES ("a;b;c"), ECHO_CONTENT_DIRS ("Content/x;Content/y")
//
// SPDX-License-Identifier: MIT

#include <clap/clap.h>

#include "mpc_plugin.h"
#include "echo_config.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
  #include <windows.h>
  #include <shlobj.h>
#else
  #include <sys/stat.h>
  #include <unistd.h>
#endif

extern "C" AEffect* VSTPluginMain(audioMasterCallback host);

#include "clap_bridge_entry.h"

// ---------------------------------------------------------------------------------------------
// Desktop folder: Documents/ECHOSCAPE/<Name>  (Content/ inside it, like the MPC plugin folder)
// ---------------------------------------------------------------------------------------------
namespace {

std::vector<std::string> splitList(const char* s)
{
    std::vector<std::string> out;
    std::string cur;
    for (const char* p = s; *p; ++p)
    {
        if (*p == ',' || *p == ';') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += *p;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool makeDir(const std::string& path)
{
#if defined(_WIN32)
    return CreateDirectoryA(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
#else
    return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
#endif
}

void makeDirs(const std::string& path)   // mkdir -p
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/')
        {
            const std::string part = path.substr(0, i);
            if (part.size() > 2 || (part.size() == 2 && part[1] != ':')) makeDir(part);
        }
}

std::string documentsFolder()
{
#if defined(_WIN32)
    std::string out;
    PWSTR w = nullptr;
    if (SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &w) == S_OK && w != nullptr)
    {
        // The plugin code opens files with the C library (ANSI code page), so hand it that.
        const int n = WideCharToMultiByte(CP_ACP, 0, w, -1, nullptr, 0, nullptr, nullptr);
        if (n > 1) { out.resize((size_t)n - 1); WideCharToMultiByte(CP_ACP, 0, w, -1, &out[0], n, nullptr, nullptr); }
        CoTaskMemFree(w);
    }
    if (out.empty()) if (const char* up = std::getenv("USERPROFILE")) out = std::string(up) + "\\Documents";
    for (char& c : out) if (c == '\\') c = '/';
    return out;
#else
    const char* home = std::getenv("HOME");
    std::string h = home ? home : "/tmp";
    // XDG user dirs (~/.config/user-dirs.dirs) name the Documents folder on most desktops
    if (std::FILE* f = std::fopen((h + "/.config/user-dirs.dirs").c_str(), "r"))
    {
        char line[1024];
        std::string found;
        while (std::fgets(line, sizeof(line), f))
        {
            std::string s(line);
            const std::string key = "XDG_DOCUMENTS_DIR=\"";
            if (s.compare(0, key.size(), key) != 0) continue;
            s = s.substr(key.size());
            const size_t q = s.find('"');
            if (q != std::string::npos) s = s.substr(0, q);
            if (s.compare(0, 5, "$HOME") == 0) s = h + s.substr(5);
            found = s;
        }
        std::fclose(f);
        if (!found.empty() && found != h) return found;
    }
    struct stat st;
    if (stat((h + "/Documents").c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return h + "/Documents";
    return h;
#endif
}

} // namespace

namespace mpc { namespace desktop {
std::string pluginFolder()
{
    const std::string docs = documentsFolder();
    if (docs.empty()) return std::string();
    const std::string root = docs + "/" + ECHO_VENDOR + "/" + ECHO_NAME;
    makeDirs(root + "/Content");
    for (const std::string& d : splitList(ECHO_CONTENT_DIRS)) makeDirs(root + "/" + d);
    return root;
}
}} // namespace mpc::desktop

// ---------------------------------------------------------------------------------------------
// The bridge
// ---------------------------------------------------------------------------------------------
namespace {

const char* const* featureList()
{
    static std::vector<std::string> names = splitList(ECHO_FEATURES);
    static std::vector<const char*> ptrs;
    if (ptrs.empty()) { for (auto& n : names) ptrs.push_back(n.c_str()); ptrs.push_back(nullptr); }
    return ptrs.data();
}

clap_plugin_descriptor_t makeDescriptor()
{
    clap_plugin_descriptor_t d{};
    d.clap_version = CLAP_VERSION_INIT;
    d.id = ECHO_CLAP_ID;
    d.name = ECHO_NAME;
    d.vendor = ECHO_VENDOR;
    d.url = ECHO_URL;
    d.manual_url = ECHO_URL;
    d.support_url = ECHO_URL;
    d.version = ECHO_VERSION;
    d.description = ECHO_DESCRIPTION;
    d.features = featureList();
    return d;
}

const clap_plugin_descriptor_t* descriptor()
{
    static const clap_plugin_descriptor_t d = makeDescriptor();
    return &d;
}

constexpr int kMaxEvents = 1024;

struct Bridge
{
    clap_plugin_t plugin{};
    const clap_host_t* host = nullptr;
    const clap_host_params_t* hostParams = nullptr;

    AEffect* fx = nullptr;
    mpc::Plugin* mp = nullptr;
    int numParams = 0, numIn = 0, numOut = 0;
    bool wantsNotes = false;

    double sampleRate = 44100.0;
    uint32_t maxFrames = 1024;
    double samplePos = 0.0;
    VstTimeInfo time{};
    bool timeValid = false;

    std::vector<float> lastNorm;                     // what the host was last told
    std::vector<VstMidiEvent> midi;
    std::vector<unsigned char> eventsStore;          // VstEvents with room for kMaxEvents pointers
    std::vector<std::vector<float>> scratchIn, scratchOut;
    std::vector<float*> inPtrs, outPtrs;
};

Bridge* B(const clap_plugin_t* p) { return static_cast<Bridge*>(p->plugin_data); }

// --- the "host" the MPC plugin sees -----------------------------------------------------------
VstIntPtr hostCallback(AEffect* e, VstInt32 opcode, VstInt32, VstIntPtr, void* ptr, float)
{
    Bridge* b = (e != nullptr) ? static_cast<Bridge*>(e->user) : nullptr;
    switch (opcode)
    {
        case audioMasterVersion: return 2400;
        case audioMasterGetTime: return (b && b->timeValid) ? (VstIntPtr)&b->time : 0;
        case audioMasterGetSampleRate: return b ? (VstIntPtr)b->sampleRate : 44100;
        case audioMasterGetBlockSize: return b ? (VstIntPtr)b->maxFrames : 1024;
        case audioMasterGetVendorString: if (ptr) std::strcpy((char*)ptr, "ECHOSCAPE"); return 1;
        case audioMasterGetProductString: if (ptr) std::strcpy((char*)ptr, "ECHOSCAPE Desktop"); return 1;
        case audioMasterGetVendorVersion: return 1000;
        default: return 0;   // automate / updateDisplay: parameter changes are found by diffing
    }
}

// --- parameter domains ---------------------------------------------------------------------------
// Stepped parameters (int, switch, choice) use their real values; continuous ones use 0..1 so the
// plugin's own skew / log curves are kept and the text shows the real value.
bool stepped(const mpc::Param& p) { return p.kind != mpc::Param::Kind::Float; }

double normToClap(const mpc::Param& p, float norm) { return stepped(p) ? (double)p.toPlain(norm) : (double)norm; }
float clapToNorm(const mpc::Param& p, double v) { return stepped(p) ? p.toNormalised((float)v) : (float)std::clamp(v, 0.0, 1.0); }

std::string valueText(Bridge* b, int i, float plain)
{
    const mpc::Param& p = b->mp->param(i);
    std::string s;
    if (!b->mp->formatValue(i, plain, s)) s = p.display(plain);
    if (!p.unit.empty() && p.kind == mpc::Param::Kind::Float) s += " " + p.unit;
    else if (!p.unit.empty() && p.kind == mpc::Param::Kind::Int) s += " " + p.unit;
    return s;
}

// Send the host every value the plugin changed by itself (dice, presets, category picks...).
void pushChangedParams(Bridge* b, const clap_output_events_t* out)
{
    for (int i = 0; i < b->numParams; ++i)
    {
        const float n = b->mp->getNormalised(i);
        if (n == b->lastNorm[(size_t)i]) continue;
        b->lastNorm[(size_t)i] = n;
        if (out == nullptr) continue;
        clap_event_param_value_t ev{};
        ev.header.size = sizeof(ev);
        ev.header.time = 0;
        ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        ev.header.type = CLAP_EVENT_PARAM_VALUE;
        ev.header.flags = 0;
        ev.param_id = (clap_id)i;
        ev.cookie = nullptr;
        ev.note_id = -1; ev.port_index = -1; ev.channel = -1; ev.key = -1;
        ev.value = normToClap(b->mp->param(i), n);
        out->try_push(out, &ev.header);
    }
}

void addMidi(Bridge* b, uint32_t time, uint8_t s0, uint8_t s1, uint8_t s2)
{
    if ((int)b->midi.size() >= kMaxEvents) return;
    VstMidiEvent me;
    std::memset(&me, 0, sizeof(me));
    me.type = kVstMidiType;
    me.byteSize = sizeof(VstMidiEvent);
    me.deltaFrames = (VstInt32)time;
    me.midiData[0] = (char)s0; me.midiData[1] = (char)s1; me.midiData[2] = (char)s2;
    b->midi.push_back(me);
}

void handleInputEvents(Bridge* b, const clap_input_events_t* in)
{
    if (in == nullptr) return;
    const uint32_t n = in->size(in);
    for (uint32_t k = 0; k < n; ++k)
    {
        const clap_event_header_t* h = in->get(in, k);
        if (h == nullptr || h->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
        switch (h->type)
        {
            case CLAP_EVENT_PARAM_VALUE:
            {
                const auto* ev = reinterpret_cast<const clap_event_param_value_t*>(h);
                const int i = (int)ev->param_id;
                if (i < 0 || i >= b->numParams) break;
                const float norm = clapToNorm(b->mp->param(i), ev->value);
                b->fx->setParameter(b->fx, i, norm);
                b->lastNorm[(size_t)i] = b->mp->getNormalised(i);   // no echo back to the host
                break;
            }
            case CLAP_EVENT_NOTE_ON:
            {
                const auto* ev = reinterpret_cast<const clap_event_note_t*>(h);
                if (ev->key < 0 || ev->key > 127) break;
                const int ch = ev->channel < 0 ? 0 : (ev->channel & 15);
                const int vel = std::clamp((int)std::lround(ev->velocity * 127.0), 1, 127);
                addMidi(b, h->time, (uint8_t)(0x90 | ch), (uint8_t)ev->key, (uint8_t)vel);
                break;
            }
            case CLAP_EVENT_NOTE_OFF:
            case CLAP_EVENT_NOTE_CHOKE:
            {
                const auto* ev = reinterpret_cast<const clap_event_note_t*>(h);
                const int ch = ev->channel < 0 ? 0 : (ev->channel & 15);
                const int vel = std::clamp((int)std::lround(ev->velocity * 127.0), 0, 127);
                if (ev->key < 0)   // "all keys"
                {
                    if (ev->key == -1) addMidi(b, h->time, (uint8_t)(0xB0 | ch), 123, 0);
                    break;
                }
                addMidi(b, h->time, (uint8_t)(0x80 | ch), (uint8_t)(ev->key & 127), (uint8_t)vel);
                break;
            }
            case CLAP_EVENT_MIDI:
            {
                const auto* ev = reinterpret_cast<const clap_event_midi_t*>(h);
                addMidi(b, h->time, ev->data[0], ev->data[1], ev->data[2]);
                break;
            }
            default: break;
        }
    }
}

void flushMidi(Bridge* b)
{
    if (b->midi.empty()) return;
    std::stable_sort(b->midi.begin(), b->midi.end(),
                     [](const VstMidiEvent& x, const VstMidiEvent& y) { return x.deltaFrames < y.deltaFrames; });
    VstEvents* evs = reinterpret_cast<VstEvents*>(b->eventsStore.data());
    evs->numEvents = (VstInt32)b->midi.size();
    evs->reserved = 0;
    for (size_t i = 0; i < b->midi.size(); ++i) evs->events[i] = reinterpret_cast<VstEvent*>(&b->midi[i]);
    b->fx->dispatcher(b->fx, effProcessEvents, 0, 0, evs, 0.0f);
    b->midi.clear();
}

void fillTransport(Bridge* b, const clap_event_transport_t* t, uint32_t frames)
{
    VstTimeInfo& ti = b->time;
    std::memset(&ti, 0, sizeof(ti));
    ti.sampleRate = b->sampleRate;
    ti.samplePos = b->samplePos;
    ti.tempo = 120.0;
    ti.timeSigNumerator = 4; ti.timeSigDenominator = 4;
    ti.flags = kVstTempoValid | kVstTimeSigValid;
    if (t != nullptr)
    {
        if (t->flags & CLAP_TRANSPORT_IS_PLAYING) ti.flags |= kVstTransportPlaying;
        if (t->flags & CLAP_TRANSPORT_IS_RECORDING) ti.flags |= kVstTransportRecording;
        if (t->flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE) ti.flags |= kVstTransportCycleActive;
        if (t->flags & CLAP_TRANSPORT_HAS_TEMPO) ti.tempo = t->tempo;
        if (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE)
        {
            ti.ppqPos = (double)t->song_pos_beats / (double)CLAP_BEATTIME_FACTOR;
            ti.barStartPos = (double)t->bar_start / (double)CLAP_BEATTIME_FACTOR;
            ti.cycleStartPos = (double)t->loop_start_beats / (double)CLAP_BEATTIME_FACTOR;
            ti.cycleEndPos = (double)t->loop_end_beats / (double)CLAP_BEATTIME_FACTOR;
            ti.flags |= kVstPpqPosValid | kVstBarsValid | kVstCyclePosValid;
        }
        if (t->flags & CLAP_TRANSPORT_HAS_TIME_SIGNATURE)
        {
            ti.timeSigNumerator = t->tsig_num;
            ti.timeSigDenominator = t->tsig_denom;
        }
    }
    else
    {   // no transport from the host: a free-running clock so tempo-synced parts still run
        ti.ppqPos = b->samplePos / b->sampleRate * (ti.tempo / 60.0);
        ti.flags |= kVstPpqPosValid;
    }
    b->timeValid = true;
    b->samplePos += frames;
}

// --- clap_plugin ---------------------------------------------------------------------------------
bool plugInit(const clap_plugin_t* p)
{
    Bridge* b = B(p);
    b->hostParams = static_cast<const clap_host_params_t*>(b->host->get_extension(b->host, CLAP_EXT_PARAMS));
    b->fx = VSTPluginMain(&hostCallback);
    if (b->fx == nullptr || b->fx->object == nullptr) return false;
    b->fx->user = b;
    b->mp = static_cast<mpc::Plugin*>(b->fx->object);
    b->numParams = b->mp->numParams();
    b->numIn = b->fx->numInputs;
    b->numOut = b->fx->numOutputs;
    b->wantsNotes = b->mp->info().isInstrument || b->mp->info().wantsMidi;
    b->lastNorm.resize((size_t)b->numParams);
    for (int i = 0; i < b->numParams; ++i) b->lastNorm[(size_t)i] = b->mp->getNormalised(i);
    b->midi.reserve(kMaxEvents);
    b->eventsStore.assign(sizeof(VstEvents) + sizeof(VstEvent*) * kMaxEvents, 0);
    b->fx->dispatcher(b->fx, effOpen, 0, 0, nullptr, 0.0f);
    return true;
}

void plugDestroy(const clap_plugin_t* p)
{
    Bridge* b = B(p);
    if (b->fx) b->fx->dispatcher(b->fx, effClose, 0, 0, nullptr, 0.0f);   // deletes the plugin and the AEffect
    delete b;
}

bool plugActivate(const clap_plugin_t* p, double sr, uint32_t, uint32_t maxFrames)
{
    Bridge* b = B(p);
    b->sampleRate = sr;
    b->maxFrames = maxFrames;
    b->samplePos = 0.0;
    b->fx->dispatcher(b->fx, effSetSampleRate, 0, 0, nullptr, (float)sr);
    b->fx->dispatcher(b->fx, effSetBlockSize, 0, (VstIntPtr)maxFrames, nullptr, 0.0f);
    b->scratchIn.assign((size_t)std::max(b->numIn, 0), std::vector<float>(maxFrames, 0.0f));
    b->scratchOut.assign((size_t)std::max(b->numOut, 0), std::vector<float>(maxFrames, 0.0f));
    b->inPtrs.assign((size_t)std::max(b->numIn, 1), nullptr);
    b->outPtrs.assign((size_t)std::max(b->numOut, 1), nullptr);
    b->fx->dispatcher(b->fx, effMainsChanged, 0, 1, nullptr, 0.0f);
    return true;
}

void plugDeactivate(const clap_plugin_t* p)
{
    Bridge* b = B(p);
    b->fx->dispatcher(b->fx, effMainsChanged, 0, 0, nullptr, 0.0f);
}

bool plugStartProcessing(const clap_plugin_t* p)
{
    B(p)->fx->dispatcher(B(p)->fx, effStartProcess, 0, 0, nullptr, 0.0f);
    return true;
}

void plugStopProcessing(const clap_plugin_t* p)
{
    B(p)->fx->dispatcher(B(p)->fx, effStopProcess, 0, 0, nullptr, 0.0f);
}

void plugReset(const clap_plugin_t* p) { B(p)->mp->reset(); }

clap_process_status plugProcess(const clap_plugin_t* p, const clap_process_t* pr)
{
    Bridge* b = B(p);
    const uint32_t frames = pr->frames_count;
    fillTransport(b, pr->transport, frames);
    handleInputEvents(b, pr->in_events);
    flushMidi(b);

    if (frames > 0)
    {
        // inputs: the host's port 0.. channels in order; outputs likewise. Missing ones use scratch.
        int ch = 0;
        for (uint32_t port = 0; port < pr->audio_inputs_count && ch < b->numIn; ++port)
            for (uint32_t c = 0; c < pr->audio_inputs[port].channel_count && ch < b->numIn; ++c)
                b->inPtrs[(size_t)ch++] = pr->audio_inputs[port].data32 ? pr->audio_inputs[port].data32[c] : nullptr;
        for (int c = 0; c < b->numIn; ++c)
            if (b->inPtrs[(size_t)c] == nullptr || frames > b->maxFrames)
            { b->scratchIn[(size_t)c].assign(std::max(frames, b->maxFrames), 0.0f); b->inPtrs[(size_t)c] = b->scratchIn[(size_t)c].data(); }

        ch = 0;
        for (uint32_t port = 0; port < pr->audio_outputs_count && ch < b->numOut; ++port)
            for (uint32_t c = 0; c < pr->audio_outputs[port].channel_count && ch < b->numOut; ++c)
                b->outPtrs[(size_t)ch++] = pr->audio_outputs[port].data32 ? pr->audio_outputs[port].data32[c] : nullptr;
        for (int c = 0; c < b->numOut; ++c)
            if (b->outPtrs[(size_t)c] == nullptr)
            { if (b->scratchOut[(size_t)c].size() < frames) b->scratchOut[(size_t)c].resize(frames); b->outPtrs[(size_t)c] = b->scratchOut[(size_t)c].data(); }

        // the SDK expects in-place-safe buffers: copy inputs to the outputs first
        for (int c = 0; c < std::min(b->numIn, b->numOut); ++c)
            if (b->outPtrs[(size_t)c] != b->inPtrs[(size_t)c])
                std::memcpy(b->outPtrs[(size_t)c], b->inPtrs[(size_t)c], sizeof(float) * frames);
        b->fx->processReplacing(b->fx, b->numIn > 0 ? b->outPtrs.data() : b->inPtrs.data(), b->outPtrs.data(), (VstInt32)frames);
        for (uint32_t port = 0; port < pr->audio_outputs_count; ++port) pr->audio_outputs[port].constant_mask = 0;
    }

    pushChangedParams(b, pr->out_events);
    return CLAP_PROCESS_CONTINUE;
}

// --- params ----------------------------------------------------------------------------------
uint32_t paramsCount(const clap_plugin_t* p) { return (uint32_t)B(p)->numParams; }

bool paramsInfo(const clap_plugin_t* p, uint32_t index, clap_param_info_t* info)
{
    Bridge* b = B(p);
    if ((int)index >= b->numParams) return false;
    const mpc::Param& pr = b->mp->param((int)index);
    std::memset(info, 0, sizeof(*info));
    info->id = (clap_id)index;
    info->cookie = nullptr;
    std::snprintf(info->name, sizeof(info->name), "%s", pr.name.c_str());
    std::snprintf(info->module, sizeof(info->module), "%s", "");
    if (stepped(pr))
    {
        info->flags = CLAP_PARAM_IS_STEPPED;
        if (pr.kind == mpc::Param::Kind::Choice || pr.kind == mpc::Param::Kind::Bool) info->flags |= CLAP_PARAM_IS_ENUM;
        info->min_value = pr.kind == mpc::Param::Kind::Choice ? 0.0 : (pr.kind == mpc::Param::Kind::Bool ? 0.0 : (double)pr.min);
        info->max_value = pr.kind == mpc::Param::Kind::Choice ? (double)std::max<int>(0, (int)pr.choices.size() - 1)
                        : (pr.kind == mpc::Param::Kind::Bool ? 1.0 : (double)pr.max);
        info->default_value = (double)pr.toPlain(pr.toNormalised(pr.def));
    }
    else
    {
        info->flags = 0;
        info->min_value = 0.0;
        info->max_value = 1.0;
        info->default_value = (double)pr.toNormalised(pr.def);
    }
    if (pr.automatable) info->flags |= CLAP_PARAM_IS_AUTOMATABLE;
    else info->flags |= CLAP_PARAM_IS_HIDDEN | CLAP_PARAM_IS_READONLY;   // display-only (screen meters, info lines)
    return true;
}

bool paramsValue(const clap_plugin_t* p, clap_id id, double* value)
{
    Bridge* b = B(p);
    if ((int)id >= b->numParams) return false;
    *value = normToClap(b->mp->param((int)id), b->mp->getNormalised((int)id));
    return true;
}

bool paramsValueToText(const clap_plugin_t* p, clap_id id, double value, char* out, uint32_t size)
{
    Bridge* b = B(p);
    if ((int)id >= b->numParams || size == 0) return false;
    const mpc::Param& pr = b->mp->param((int)id);
    const float plain = pr.toPlain(clapToNorm(pr, value));
    std::snprintf(out, size, "%s", valueText(b, (int)id, plain).c_str());
    return true;
}

bool paramsTextToValue(const clap_plugin_t* p, clap_id id, const char* text, double* value)
{
    Bridge* b = B(p);
    if ((int)id >= b->numParams || text == nullptr) return false;
    const mpc::Param& pr = b->mp->param((int)id);
    if (pr.kind == mpc::Param::Kind::Choice)
    {
        for (size_t i = 0; i < pr.choices.size(); ++i)
            if (pr.choices[i] == text) { *value = (double)i; return true; }
    }
    if (pr.kind == mpc::Param::Kind::Bool)
    {
        if (!std::strcmp(text, "On") || !std::strcmp(text, "on") || !std::strcmp(text, "1")) { *value = 1.0; return true; }
        if (!std::strcmp(text, "Off") || !std::strcmp(text, "off") || !std::strcmp(text, "0")) { *value = 0.0; return true; }
        return false;
    }
    char* end = nullptr;
    const double v = std::strtod(text, &end);
    if (end == text) return false;
    *value = normToClap(pr, pr.toNormalised((float)v));
    return true;
}

void paramsFlush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out)
{
    Bridge* b = B(p);
    if (in != nullptr)
    {
        const uint32_t n = in->size(in);
        for (uint32_t k = 0; k < n; ++k)
        {
            const clap_event_header_t* h = in->get(in, k);
            if (h && h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE)
            {
                const auto* ev = reinterpret_cast<const clap_event_param_value_t*>(h);
                const int i = (int)ev->param_id;
                if (i < 0 || i >= b->numParams) continue;
                b->fx->setParameter(b->fx, i, clapToNorm(b->mp->param(i), ev->value));
                b->lastNorm[(size_t)i] = b->mp->getNormalised(i);
            }
        }
    }
    pushChangedParams(b, out);
}

const clap_plugin_params_t kParams = { paramsCount, paramsInfo, paramsValue, paramsValueToText, paramsTextToValue, paramsFlush };

// --- state -----------------------------------------------------------------------------------
// The state is the plugin's own MPC chunk, so desktop and MPC saves hold the same data.
bool stateSave(const clap_plugin_t* p, const clap_ostream_t* stream)
{
    Bridge* b = B(p);
    void* data = nullptr;
    const VstIntPtr size = b->fx->dispatcher(b->fx, effGetChunk, 0, 0, &data, 0.0f);
    if (size <= 0 || data == nullptr) return false;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    int64_t done = 0;
    while (done < (int64_t)size)
    {
        const int64_t w = stream->write(stream, bytes + done, (uint64_t)(size - done));
        if (w <= 0) return false;
        done += w;
    }
    return true;
}

bool stateLoad(const clap_plugin_t* p, const clap_istream_t* stream)
{
    Bridge* b = B(p);
    std::vector<uint8_t> data;
    uint8_t buf[16384];
    for (;;)
    {
        const int64_t r = stream->read(stream, buf, sizeof(buf));
        if (r < 0) return false;
        if (r == 0) break;
        data.insert(data.end(), buf, buf + r);
    }
    if (data.empty()) return false;
    const VstIntPtr ok = b->fx->dispatcher(b->fx, effSetChunk, 0, (VstIntPtr)data.size(), data.data(), 0.0f);
    for (int i = 0; i < b->numParams; ++i) b->lastNorm[(size_t)i] = b->mp->getNormalised(i);
    if (b->hostParams) b->hostParams->rescan(b->host, CLAP_PARAM_RESCAN_VALUES);
    return ok != 0;
}

const clap_plugin_state_t kState = { stateSave, stateLoad };

// --- ports -----------------------------------------------------------------------------------
uint32_t audioPortsCount(const clap_plugin_t* p, bool isInput)
{
    const int ch = isInput ? B(p)->numIn : B(p)->numOut;
    return (uint32_t)((ch + 1) / 2);
}

bool audioPortsGet(const clap_plugin_t* p, uint32_t index, bool isInput, clap_audio_port_info_t* info)
{
    const int ch = isInput ? B(p)->numIn : B(p)->numOut;
    const int count = (ch + 1) / 2;
    if ((int)index >= count) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = index;
    const int chans = std::min(2, ch - (int)index * 2);
    if (index == 0) std::snprintf(info->name, sizeof(info->name), "%s", isInput ? "Input" : "Output");
    else std::snprintf(info->name, sizeof(info->name), "%s %u", isInput ? "Input" : "Output", index + 1);
    info->flags = index == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
    info->channel_count = (uint32_t)chans;
    info->port_type = chans == 2 ? CLAP_PORT_STEREO : CLAP_PORT_MONO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}

const clap_plugin_audio_ports_t kAudioPorts = { audioPortsCount, audioPortsGet };

uint32_t notePortsCount(const clap_plugin_t* p, bool isInput) { return (isInput && B(p)->wantsNotes) ? 1u : 0u; }

bool notePortsGet(const clap_plugin_t* p, uint32_t index, bool isInput, clap_note_port_info_t* info)
{
    if (!isInput || index != 0 || !B(p)->wantsNotes) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf(info->name, sizeof(info->name), "%s", "Notes");
    return true;
}

const clap_plugin_note_ports_t kNotePorts = { notePortsCount, notePortsGet };

const void* plugGetExtension(const clap_plugin_t*, const char* id)
{
    if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kParams;
    if (!std::strcmp(id, CLAP_EXT_STATE)) return &kState;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kAudioPorts;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS)) return &kNotePorts;
    return nullptr;
}

void plugOnMainThread(const clap_plugin_t*) {}

// --- factory ---------------------------------------------------------------------------------
uint32_t factoryCount(const clap_plugin_factory_t*) { return 1; }

const clap_plugin_descriptor_t* factoryDescriptor(const clap_plugin_factory_t*, uint32_t index)
{
    return index == 0 ? descriptor() : nullptr;
}

const clap_plugin_t* factoryCreate(const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
{
    if (!clap_version_is_compatible(host->clap_version) || std::strcmp(id, ECHO_CLAP_ID) != 0) return nullptr;
    Bridge* b = new Bridge();
    b->host = host;
    b->plugin.desc = descriptor();
    b->plugin.plugin_data = b;
    b->plugin.init = plugInit;
    b->plugin.destroy = plugDestroy;
    b->plugin.activate = plugActivate;
    b->plugin.deactivate = plugDeactivate;
    b->plugin.start_processing = plugStartProcessing;
    b->plugin.stop_processing = plugStopProcessing;
    b->plugin.reset = plugReset;
    b->plugin.process = plugProcess;
    b->plugin.get_extension = plugGetExtension;
    b->plugin.on_main_thread = plugOnMainThread;
    return &b->plugin;
}

const clap_plugin_factory_t kFactory = { factoryCount, factoryDescriptor, factoryCreate };

} // namespace

// --- entry (wired to clap_entry by clap_entry.cpp, and to VST3 by clap-wrapper) --------------
bool echo_entry_init(const char*) { return true; }
void echo_entry_deinit(void) {}
const void* echo_entry_get_factory(const char* factoryId)
{
    return !std::strcmp(factoryId, CLAP_PLUGIN_FACTORY_ID) ? &kFactory : nullptr;
}
