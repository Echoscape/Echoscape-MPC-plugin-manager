-- ECHOSCAPE: Roland TR-8 / TR-8S as an MPC controller
--   Instrument pads -> MPC pads A01-A11
--   LEVEL faders    -> volume of MPC tracks 1-11
--   TUNE knobs      -> Q-Links 1-11, then accent, delay level, delay time, delay feedback, reverb level
-- Everything else the TR-8 sends (its other knobs) passes through to MPC untouched.

----------------------------------------- SETTINGS --------------------------------------------

local channel = 9;               -- MIDI channel, counted from 0: 9 is channel 10, the TR-8's default
local padsPlayMpc = true;        -- false: notes pass through instead
local fadersSetVolume = true;    -- false: fader CCs pass through instead
local knobsAreQLinks = true;     -- false: knob CCs pass through instead

----------------------------------------- CONSTANTS -------------------------------------------

-- BD, SD, CH, OH, LT, MT, HT, RS, HC, CC, RC: each with the TR-8's main and alternate notes.
-- The order is the pad order (A01, A02, ...) and the track order.
local instruments = {
    { notes = { 36, 35 }, level = 24, tune = 20 },      -- bass drum
    { notes = { 38, 40 }, level = 29, tune = 25 },      -- snare drum
    { notes = { 42, 44 }, level = 63, tune = 61 },      -- closed hi-hat
    { notes = { 46, 55 }, level = 82, tune = 80 },      -- open hi-hat
    { notes = { 43, 41 }, level = 48, tune = 46 },      -- low tom
    { notes = { 47, 45 }, level = 51, tune = 49 },      -- mid tom
    { notes = { 50, 48 }, level = 54, tune = 52 },      -- high tom
    { notes = { 37, 56 }, level = 57, tune = 55 },      -- rim shot
    { notes = { 39, 54 }, level = 60, tune = 58 },      -- hand clap
    { notes = { 49, 61 }, level = 85, tune = 83 },      -- crash cymbal
    { notes = { 51, 63 }, level = 88, tune = 86 },      -- ride cymbal
};

-- Q-Links 12-16: accent, delay level, delay time, delay feedback, reverb level
local extraQLinkCCs = { 71, 16, 17, 18, 91 };

------------------------------------- SHARED VARIABLES ----------------------------------------

local trackForCC = {};

----------------------------------------- FUNCTIONS -------------------------------------------

local function setTrackVolume(track, value)
    if track < mpc.tracks.normalTracks.Count.value then
        local position = value / 127;
        -- MPC's volume is a gain; squaring makes it follow the fader more evenly.
        mpc.tracks.normalTracks[track].Volume.value = position * position;
    end
end

--------------------------- REQUIRED FUNCTIONS -------------------------

function echoTr8.HandleMIDINoteOn(ch, note, velocity)
end

function echoTr8.HandleMIDINoteOff(ch, note, velocity)
end

function echoTr8.HandleMIDICC(ch, cc, value)
    local track = trackForCC[cc];
    if track ~= nil then
        setTrackVolume(track, value);
    end
end

function echoTr8.HandleMIDISysex(sysexChars)
end

function echoTr8.HandleTimer()
end

function echoTr8.OnLoad()
    trackForCC = {};
    for i, instrument in ipairs(instruments) do
        if padsPlayMpc then
            for _, note in ipairs(instrument.notes) do
                echoTr8.mappings.pads.AddNoteToVirtualPad(channel, note, i - 1);
            end
        end
        if fadersSetVolume then
            trackForCC[instrument.level] = i - 1;
            echoTr8.mappings.script.AddCCToScript(channel, instrument.level);
        end
        if knobsAreQLinks then
            echoTr8.mappings.controlSurface.qlinks.AddAbsoluteCCToQLink(channel, instrument.tune, i - 1);
        end
    end
    if knobsAreQLinks then
        for i, cc in ipairs(extraQLinkCCs) do
            echoTr8.mappings.controlSurface.qlinks.AddAbsoluteCCToQLink(channel, cc, #instruments + i - 1);
        end
    end
end

function echoTr8.OnUnload()
    for _, instrument in ipairs(instruments) do
        if padsPlayMpc then
            for _, note in ipairs(instrument.notes) do
                echoTr8.mappings.pads.RemoveNoteToVirtualPad(channel, note);
            end
        end
        if fadersSetVolume then
            echoTr8.mappings.script.RemoveCCToScript(channel, instrument.level);
        end
        if knobsAreQLinks then
            echoTr8.mappings.controlSurface.qlinks.RemoveAbsoluteCCToQLink(channel, instrument.tune);
        end
    end
    if knobsAreQLinks then
        for _, cc in ipairs(extraQLinkCCs) do
            echoTr8.mappings.controlSurface.qlinks.RemoveAbsoluteCCToQLink(channel, cc);
        end
    end
end
