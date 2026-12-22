// Loads a desktop-port .clap, runs 3 s of audio through it (a chord for instruments, a drum-like test signal for effects),
// sweeps every parameter, saves and reloads its state. Fails on NaN/Inf, silence where sound is expected, or a crash.
//   port_test <plugin.clap> <instrument 0|1>
#include <clap/clap.h>
#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static const void* hostExt(const clap_host*, const char*) { return nullptr; }
static void hostNoop(const clap_host*) {}
static clap_host host { CLAP_VERSION, nullptr, "port-test", "ECHOSCAPE", "", "1", hostExt, hostNoop, hostNoop, hostNoop };
struct Events { std::vector<clap_event_note> notes; };
static uint32_t inSize(const clap_input_events* l) { return (uint32_t)((Events*)l->ctx)->notes.size(); }
static const clap_event_header* inGet(const clap_input_events* l, uint32_t i) { return &((Events*)l->ctx)->notes[i].header; }
static bool outPush(const clap_output_events*, const clap_event_header*) { return true; }
struct Buf { std::vector<char> d; size_t r = 0; };
static int64_t wr(const clap_ostream* s, const void* b, uint64_t n) { auto* x = (Buf*)s->ctx; x->d.insert(x->d.end(), (const char*)b, (const char*)b + n); return (int64_t)n; }
static int64_t rd(const clap_istream* s, void* b, uint64_t n) { auto* x = (Buf*)s->ctx; n = std::min<uint64_t>(n, x->d.size() - x->r); std::memcpy(b, x->d.data() + x->r, n); x->r += n; return (int64_t)n; }
int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    const bool inst = std::atoi(argv[2]) != 0;
    void* so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); if (!so) { std::printf("dlopen: %s\n", dlerror()); return 1; }
    auto* entry = (const clap_plugin_entry*)dlsym(so, "clap_entry");
    entry->init(argv[1]);
    auto* fac = (const clap_plugin_factory*)entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
    const clap_plugin_descriptor* d = fac->get_plugin_descriptor(fac, 0);
    const clap_plugin* p = fac->create_plugin(fac, &host, d->id);
    if (!p || !p->init(p)) { std::printf("init failed\n"); return 1; }
    auto* params = (const clap_plugin_params*)p->get_extension(p, CLAP_EXT_PARAMS);
    auto* state = (const clap_plugin_state*)p->get_extension(p, CLAP_EXT_STATE);
    const double sr = 48000; const uint32_t N = 256;
    p->activate(p, sr, 32, N); p->start_processing(p);
    std::vector<float> inL(N), inR(N), outL(N), outR(N);
    float* ins[2] = { inL.data(), inR.data() }; float* outs[2] = { outL.data(), outR.data() };
    clap_audio_buffer ib {}; ib.data32 = ins; ib.channel_count = 2; clap_audio_buffer ob {}; ob.data32 = outs; ob.channel_count = 2;
    Events ev; clap_input_events in { &ev, inSize, inGet }; clap_output_events out { nullptr, outPush };
    clap_event_transport tr {}; tr.header = { sizeof tr, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
    tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_IS_PLAYING; tr.tempo = 120;
    double energy = 0, peak = 0; bool bad = false; uint64_t t = 0;
    auto run = [&](int blocks, bool sweep) {
        for (int b = 0; b < blocks; ++b) {
            ev.notes.clear();
            if (inst && (b % 94) == 0) for (int k : { 48, 55, 60, 64 }) { clap_event_note n {}; n.header = { sizeof n, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0 }; n.note_id = -1; n.port_index = 0; n.channel = 0; n.key = (int16_t)k; n.velocity = 0.8; ev.notes.push_back(n); }
            for (uint32_t i = 0; i < N; ++i, ++t) {
                const double s = t / sr, beat = std::fmod(s * 2, 1.0);
                const float x = inst ? 0.f : (float)(0.4 * std::sin(6.2831853 * 110 * s) * std::exp(-beat * 6) + 0.15 * std::sin(6.2831853 * 440 * s));
                inL[i] = x; inR[i] = x * 0.9f;
            }
            tr.song_pos_beats = (clap_beattime)(t / sr * 2 * CLAP_BEATTIME_FACTOR);
            clap_process pr {}; pr.steady_time = (int64_t)t; pr.frames_count = N; pr.transport = &tr;
            pr.audio_inputs = &ib; pr.audio_inputs_count = inst ? 0 : 1; pr.audio_outputs = &ob; pr.audio_outputs_count = 1; pr.in_events = &in; pr.out_events = &out;
            p->process(p, &pr);
            for (uint32_t i = 0; i < N; ++i) { if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) bad = true; energy += outL[i] * outL[i]; peak = std::max(peak, (double)std::fabs(outL[i])); }
            if (sweep && params && (b % 4) == 0) {   // flush a parameter change through the params extension
                clap_param_info info; const uint32_t np = params->count(p); if (!np) continue;
                const uint32_t k = (uint32_t)(b / 4) % np;
                if (params->get_info(p, k, &info) && !(info.flags & CLAP_PARAM_IS_READONLY)) {
                    struct One { clap_event_param_value v; } one {}; one.v.header = { sizeof one.v, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
                    one.v.param_id = info.id; one.v.note_id = -1; one.v.port_index = -1; one.v.channel = -1; one.v.key = -1;
                    one.v.value = info.min_value + (info.max_value - info.min_value) * ((b / 4) % 3) / 2.0;
                    clap_input_events pin { &one, [](const clap_input_events*) -> uint32_t { return 1; }, [](const clap_input_events* l, uint32_t) -> const clap_event_header* { return &((One*)l->ctx)->v.header; } };
                    params->flush(p, &pin, &out);
                }
            }
        }
    };
    run((int)(3 * sr / N), false);
    const double rms1 = std::sqrt(energy / (3 * sr)); const double pk1 = peak;
    energy = 0; peak = 0;
    run((int)(4 * sr / N), true);                    // every parameter at min / mid / max while audio runs
    uint32_t np = params ? params->count(p) : 0;
    Buf buf; clap_ostream os { &buf, wr }; const bool saved = state && state->save(p, &os);
    clap_istream is { &buf, rd }; const bool loaded = saved && state->load(p, &is);
    p->stop_processing(p); p->deactivate(p); p->destroy(p); entry->deinit();
    std::printf("%-16s %s params %3u  rms %.4f peak %.3f  (sweep peak %.2f)  state %zu B %s  %s\n", d->name, inst ? "inst" : "fx  ", np, rms1, pk1, peak,
                buf.d.size(), loaded ? "reloaded" : "STATE FAIL", bad ? "NaN!" : "");
    const bool ok = !bad && loaded && rms1 > 1e-4 && pk1 < 8 && np > 0;
    std::puts(ok ? "   OK" : "   FAIL");
    return ok ? 0 : 1;
}
