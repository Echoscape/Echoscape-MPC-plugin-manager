#!/usr/bin/env python3
"""Runs every controller script against a small stand-in for MPC (needs `pip install lupa`).

It checks that the scripts load, that every mapping made in OnLoad is undone in OnUnload, and that
the main controls do what the store page says. It says nothing about real port names or hardware.
"""
import glob, os
from lupa.lua54 import LuaRuntime
import build

MOCK = r"""
local M = { mapped = {}, calls = {}, sends = 0, running = false }
local function log(...)
  local t = {...}
  for i = 1, #t do t[i] = tostring(t[i]) end
  M.calls[#M.calls + 1] = table.concat(t, " ")
end
local function prop(v) return { value = v } end
local function mapper(prefix, suffixes)
  return setmetatable({}, { __index = function(_, k)
    local verb, rest = k:match("^(%a-ve)(.*)$")
    if k:sub(1, 3) == "Add" then verb, rest = "Add", k:sub(4) else assert(verb == "Remove", k) end
    return function(ch, n, target)
      assert(math.type(ch) == "integer" and ch >= 0 and ch < 16 and n >= 0 and n < 128)
      local key = prefix .. rest .. ":" .. ch .. ":" .. n
      -- one physical control must have one job
      local message = (rest:sub(1, 4) == "Note" and "N" or "C") .. ch .. ":" .. n
      if verb == "Add" then
        assert(not M.mapped[key], "mapped twice " .. key); M.mapped[key] = target or true
        assert(not M.mapped[message], "two jobs for " .. message); M.mapped[message] = true
      else
        assert(M.mapped[key], "not mapped " .. key); M.mapped[key] = nil; M.mapped[message] = nil
      end
    end
  end })
end
local function funcs(name, t)
  return setmetatable(t, { __index = function(_, k) return function(...) log(name .. "." .. k, ...) end end })
end
function M.device()
  local ap = { OriginX = prop(0), OriginY = prop(0), clipProperties = {}, sceneProperties = {}, trackProperties = {} }
  for c = 0, 7 do
    ap.clipProperties[c] = {}
    ap.sceneProperties[c] = { State = prop(1) }
    ap.trackProperties[c] = { State = prop(1), Selected = prop(false) }
    for r = 0, 7 do ap.clipProperties[c][r] = { State = prop(1) } end
  end
  local surface = mapper("surface."); rawset(surface, "qlinks", mapper("qlink."))
  return {
    mappings = { script = mapper("script."), pads = mapper("pad."), controlSurface = surface },
    midiOut = { SendMIDINoteOn = function(ch, n, v, o)
      assert(math.type(ch) == "integer" and ch < 16 and n < 128 and v < 128 and o == 0)
      M.sends = M.sends + 1; M.leds = M.leds or {}; M.leds[n] = ch .. "/" .. v end },
    timer = { Start = function() M.running = true end, Stop = function() M.running = false end },
    clipMatrixAperture = funcs("aperture", ap),
  }
end
local function track(kind)
  return { Volume = prop(0.5), Pan = prop(0.5), Send1 = prop(0), Send2 = prop(0), Mute = prop(false),
           Solo = prop(false), RecArm = prop(false), Type = prop(kind) }
end
local normal, master = { Count = prop(12) }, { Count = prop(3) }
for i = 0, 11 do normal[i] = track("Drum") end
master[0], master[1], master[2] = track("Send"), track("Submix"), track("Output")
mpc = {
  sequencer = funcs("seq", { Loop = prop(false), MetronomeEnabled = prop(false) }),
  tracks = { normalTracks = normal, masterTracks = master, currentTrack = funcs("current", {}) },
  commandManager = funcs("cmd", {}), ui = funcs("ui", {}), clipMatrix = funcs("matrix", {}),
  engineMode = { CurrentPopup = prop("No Popup") },
}
return M
"""


def load(path):
    lua = LuaRuntime()
    mock = lua.execute(MOCK)
    name = os.path.splitext(os.path.basename(path))[0]
    g = lua.globals()
    g[name] = mock.device()
    before = set(g.keys())
    lua.execute(open(path, encoding="utf-8").read())
    assert set(g.keys()) == before, f"{name} leaks globals"
    return g[name], mock, g.mpc


def cycle(path):
    """Load and unload twice: MPC does this when a controller is reconnected."""
    dev, mock, _ = load(path)
    for _ in range(2):
        dev.OnLoad()
        n = len(list(mock.mapped))
        assert n
        dev.OnUnload()
        assert not list(mock.mapped) and not mock.running
    print(f"ok  {os.path.basename(path)}  {n // 2} mapped controls")


def calls(mock):
    out = list(mock.calls.values())
    for i in range(len(out), 0, -1):
        mock.calls[i] = None
    return out


def apc(name, up, left_vol, stop_all, pan, solo, mute, shift, lights):
    d, m, mpc = load(os.path.join(build.HERE, "apc-mini", name + ".lua"))
    d.OnLoad(); calls(m)
    ap, tr = d.clipMatrixAperture, mpc.tracks.normalTracks
    for _ in range(20):
        d.HandleTimer()
    assert m.sends == 80, m.sends                    # every light set once, then nothing more
    ap.clipProperties[0][0].State.value = 4          # top-left clip plays
    ap.clipProperties[7][7].State.value = 2          # bottom-right clip is ready
    d.HandleTimer()
    assert (m.leds[56], m.leds[7]) == lights and m.sends == 82
    d.HandleMIDINoteOn(0, 56, 127); d.HandleMIDINoteOn(0, 7, 127); d.HandleMIDINoteOn(0, 0, 127)
    assert calls(m) == ["aperture.TriggerClip 0 0", "aperture.TriggerClip 7 7", "aperture.TriggerClip 0 7"]
    scene, track = stop_all - 7, left_vol[0]
    d.HandleMIDINoteOn(0, scene, 127); d.HandleMIDINoteOn(0, track + 2, 127)
    assert calls(m) == ["aperture.TriggerRow 0", "aperture.StopClipsOnTrack 2"]
    d.HandleMIDICC(0, 48, 127); d.HandleMIDICC(0, 56, 0)
    assert tr[0].Volume.value == 1 and mpc.tracks.masterTracks[2].Volume.value == 0
    assert mpc.tracks.masterTracks[0].Volume.value == 0.5
    def with_shift(note):
        d.HandleMIDINoteOn(0, shift, 127); d.HandleMIDINoteOn(0, note, 127); d.HandleMIDINoteOff(0, shift, 0)
        return calls(m)
    assert with_shift(up) == ["aperture.MoveUp 1"]
    assert with_shift(stop_all) == ["matrix.StopAllClips"]
    with_shift(pan); d.HandleMIDICC(0, 49, 0)
    assert tr[1].Pan.value == 0 and tr[1].Volume.value == 0.5
    with_shift(solo); d.HandleMIDINoteOn(0, track + 3, 127); assert tr[3].Solo.value
    with_shift(mute); ap.OriginX.value = 4; d.HandleMIDINoteOn(0, track + 3, 127); assert tr[7].Mute.value
    ap.OriginX.value = 8                             # window reaches past the last track
    d.HandleMIDINoteOn(0, track + 7, 127); d.HandleMIDICC(0, 55, 9); d.HandleTimer(); calls(m)
    mpc.engineMode.CurrentPopup.value = "Save"
    d.HandleMIDINoteOn(0, 0, 127)
    assert calls(m) == []
    print("ok ", name, "behaviour")


def main():
    build.configs()
    for path in sorted(glob.glob(os.path.join(build.HERE, "*", "echo*.lua"))):
        cycle(path)

    apc("echoApcMini", 64, (64,), 89, 69, 83, 85, 98, ("0/1", "0/5"))
    apc("echoApcMiniMk2", 104, (100,), 119, 101, 113, 114, 122, ("8/21", "6/9"))

    d, m, mpc = load(os.path.join(build.HERE, "nektar-impact-lx", "echoNektarLx.lua"))
    d.OnLoad()
    t = mpc.tracks.normalTracks
    d.HandleMIDICC(2, 7, 127); d.HandleMIDICC(2, 10, 64); d.HandleMIDICC(2, 12, 127)
    assert (t[2].Volume.value, t[2].Pan.value, t[2].Mute.value) == (1, 0.5, True)
    d.HandleMIDICC(2, 10, 127); assert t[2].Pan.value == 1
    d.HandleMIDICC(2, 12, 0); assert not t[2].Mute.value
    d.HandleMIDICC(15, 7, 1)                         # track 16 doesn't exist: ignored
    for cc in (66, 67, 68, 69, 98, 99, 100, 101, 65):
        d.HandleMIDICC(0, cc, 127)
    assert calls(m) == ["seq.TogglePlay", "seq.Record", "seq.Overdub", "cmd.Undo", "current.Previous",
                        "current.Next", "seq.TogglePlay"]
    assert mpc.sequencer.Loop.value and mpc.sequencer.MetronomeEnabled.value
    print("ok  echoNektarLx behaviour")

    d, m, mpc = load(os.path.join(build.HERE, "tr-8", "echoTr8.lua"))
    d.OnLoad(); d.HandleMIDICC(9, 24, 127); d.HandleMIDICC(9, 88, 0)
    assert mpc.tracks.normalTracks[0].Volume.value == 1 and mpc.tracks.normalTracks[10].Volume.value == 0
    assert m.mapped["pad.NoteToVirtualPad:9:51"] == 10
    print("ok  echoTr8 behaviour")


if __name__ == "__main__":
    main()
