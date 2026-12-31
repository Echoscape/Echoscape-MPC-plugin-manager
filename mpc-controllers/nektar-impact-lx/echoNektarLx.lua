-- ECHOSCAPE: Nektar Impact LX49 / LX61 (original and plus models) as an MPC controller
-- Uses the factory presets, so nothing has to be programmed on the keyboard.
--   Preset 4 (use this one for control):
--     knobs 1-8   -> Q-Links 1-8         faders 1-8 -> Q-Links 9-16
--     buttons 1-8 -> play/stop, record, overdub, loop, metronome, undo, previous track, next track
--   Preset 2: faders, buttons, knobs 1-8 -> volume, mute, pan of tracks 1-8
--   Preset 3: the same for tracks 9-16
--   Button 9 (every preset) -> play/stop
-- Keys, pads, pitch bend, modulation and pedal pass through and play MPC as usual.

----------------------------------------- SETTINGS --------------------------------------------

local globalChannel = 0;         -- the keyboard's global MIDI channel, counted from 0

----------------------------------------- CONSTANTS -------------------------------------------

local volumeCC = 7;              -- presets 2 and 3: one MIDI channel per track
local panCC = 10;
local muteCC = 12;
local numTracks = 16;

local qlinkCCs = {
    89, 90, 96, 97, 116, 117, 118, 119,     -- preset 4 knobs 1-8
    80, 81, 82, 83, 85, 86, 87, 88,         -- preset 4 faders 1-8
};

local button9CC = 65;

------------------------------------- SHARED VARIABLES ----------------------------------------

local actionForCC = {};

----------------------------------------- FUNCTIONS -------------------------------------------

-- 64 is the centre of a 0-127 control, 0.5 the centre of MPC's pan
local function panPosition(value)
    return value <= 64 and value / 128 or 0.5 + (value - 64) / 126;
end

local function toggleLoop()
    mpc.sequencer.Loop.value = not mpc.sequencer.Loop.value;
end

local function toggleMetronome()
    mpc.sequencer.MetronomeEnabled.value = not mpc.sequencer.MetronomeEnabled.value;
end

local function buildActions()
    return {
        [button9CC] = mpc.sequencer.TogglePlay,
        [66] = mpc.sequencer.TogglePlay,
        [67] = mpc.sequencer.Record,
        [68] = mpc.sequencer.Overdub,
        [69] = toggleLoop,
        [98] = toggleMetronome,
        [99] = mpc.commandManager.Undo,
        [100] = mpc.tracks.currentTrack.Previous,
        [101] = mpc.tracks.currentTrack.Next,
    };
end

--------------------------- REQUIRED FUNCTIONS -------------------------

function echoNektarLx.HandleMIDINoteOn(ch, note, velocity)
end

function echoNektarLx.HandleMIDINoteOff(ch, note, velocity)
end

function echoNektarLx.HandleMIDICC(ch, cc, value)
    if cc == volumeCC or cc == panCC or cc == muteCC then
        -- The user can add and delete tracks at any time, so check every time.
        if ch >= mpc.tracks.normalTracks.Count.value then
            return;
        end
        local track = mpc.tracks.normalTracks[ch];
        if cc == volumeCC then
            local position = value / 127;
            -- MPC's volume is a gain; squaring makes it follow the fader more evenly.
            track.Volume.value = position * position;
        elseif cc == panCC then
            track.Pan.value = panPosition(value);
        else
            -- The buttons are toggles that send 127, then 0: every message is one press.
            track.Mute.value = not track.Mute.value;
        end
        return;
    end

    local action = actionForCC[cc];
    if action ~= nil and mpc.engineMode.CurrentPopup.value == "No Popup" then
        action();
    end
end

function echoNektarLx.HandleMIDISysex(sysexChars)
end

function echoNektarLx.HandleTimer()
end

function echoNektarLx.OnLoad()
    actionForCC = buildActions();
    for ch = 0, numTracks - 1 do
        echoNektarLx.mappings.script.AddCCToScript(ch, volumeCC);
        echoNektarLx.mappings.script.AddCCToScript(ch, panCC);
        echoNektarLx.mappings.script.AddCCToScript(ch, muteCC);
    end
    for cc in pairs(actionForCC) do
        echoNektarLx.mappings.script.AddCCToScript(globalChannel, cc);
    end
    for i, cc in ipairs(qlinkCCs) do
        echoNektarLx.mappings.controlSurface.qlinks.AddAbsoluteCCToQLink(globalChannel, cc, i - 1);
    end
end

function echoNektarLx.OnUnload()
    for ch = 0, numTracks - 1 do
        echoNektarLx.mappings.script.RemoveCCToScript(ch, volumeCC);
        echoNektarLx.mappings.script.RemoveCCToScript(ch, panCC);
        echoNektarLx.mappings.script.RemoveCCToScript(ch, muteCC);
    end
    for cc in pairs(actionForCC) do
        echoNektarLx.mappings.script.RemoveCCToScript(globalChannel, cc);
    end
    for _, cc in ipairs(qlinkCCs) do
        echoNektarLx.mappings.controlSurface.qlinks.RemoveAbsoluteCCToQLink(globalChannel, cc);
    end
end
