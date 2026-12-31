-- ECHOSCAPE: Akai @MODEL@ as an MPC clip launcher and mixer
--   8 x 8 pads      -> clips; row 1 is the top, tracks run left to right. Lights show the clip state.
--   Right buttons   -> launch a whole row
--   Bottom buttons  -> act on the 8 tracks: stop clip, solo, mute, arm or select
--   Faders 1-8      -> volume, pan, send 1 or send 2 of the 8 tracks; fader 9 -> main volume
--   Hold SHIFT      -> bottom row: arrows move the window, the others choose what the faders do;
--                      right column: choose what the bottom row does, stop all clips@SHIFTEXTRA@
-- Generated from apc-mini.template.lua by build.py.

----------------------------------------- CONSTANTS -------------------------------------------

local ctrl = 0;                  -- MIDI channel 1, counted from 0
local size = 8;
local port = 0;                  -- first output line in the .ini file
local pollMs = 50;
local maxSendsPerTick = 8;       -- every call into MPC costs time, so spread light changes out

@CONFIG@

local lastPad = size * size - 1;

-- Clip states reported by MPC
local stateLight = {
    [2] = light.ready,
    [3] = light.willPlay,
    [4] = light.playing,
    [5] = light.willStop,
    [6] = light.willRecord,
    [7] = light.recording,
    [8] = light.willStop,
    [9] = light.willRecord,
    [10] = light.recording,
    [11] = light.willStop,
};

------------------------------------- SHARED VARIABLES ----------------------------------------

local shift = false;
local trackMode = "Stop Clip";
local faderMode = "Volume";
local sent = {};                 -- note -> last light sent, as channel * 128 + velocity
local nextNote = 1;              -- where the next light scan starts
local notes = {};                -- every note with a light

----------------------------------------- FUNCTIONS -------------------------------------------

local function resetState()
    shift = false;
    trackMode = "Stop Clip";
    faderMode = "Volume";
    sent = {};
    nextNote = 1;
    notes = {};
    for note = 0, lastPad do
        notes[#notes + 1] = note;
    end
    for i = 0, size - 1 do
        notes[#notes + 1] = firstTrackButton + i;
        notes[#notes + 1] = firstSceneButton + i;
    end
end

local function trackAt(column)
    local index = column + @NAME@.clipMatrixAperture.OriginX.value;
    if index < mpc.tracks.normalTracks.Count.value then
        return mpc.tracks.normalTracks[index];
    end
    return nil;
end

local function trackButtonLight(i)
    if shift then
        return trackShift[i] == faderMode and buttonOn or buttonOff;
    end
    if trackMode == "Select" then
        return @NAME@.clipMatrixAperture.trackProperties[i].Selected.value and buttonOn or buttonOff;
    end
    if trackMode == "Stop Clip" then
        local state = @NAME@.clipMatrixAperture.trackProperties[i].State.value;
        return state >= 3 and buttonOn or buttonOff;
    end
    local track = trackAt(i);
    if track == nil then
        return buttonOff;
    end
    return track[modeProperty[trackMode]].value and buttonOn or buttonOff;
end

local function sceneButtonLight(i)
    if shift then
        return sceneShift[i] == trackMode and buttonOn or buttonOff;
    end
    local state = @NAME@.clipMatrixAperture.sceneProperties[i].State.value;
    if state == 3 then
        return buttonBlink;
    end
    return state >= 4 and buttonOn or buttonOff;
end

-- The light a note should show, as channel * 128 + velocity
local function wantedLight(note)
    if note <= lastPad then
        local row = size - 1 - note // size;     -- the pads count from the bottom, MPC from the top
        local clip = @NAME@.clipMatrixAperture.clipProperties[note % size][row];
        return stateLight[clip.State.value] or light.off;
    elseif note >= firstTrackButton and note < firstTrackButton + size then
        return trackButtonLight(note - firstTrackButton);
    end
    return sceneButtonLight(note - firstSceneButton);
end

local function refreshLights()
    local sends = 0;
    for _ = 1, #notes do
        local note = notes[nextNote];
        nextNote = nextNote % #notes + 1;
        local wanted = wantedLight(note);
        if sent[note] ~= wanted then
            @NAME@.midiOut.SendMIDINoteOn(wanted // 128, note, wanted % 128, port);
            sent[note] = wanted;
            sends = sends + 1;
            if sends >= maxSendsPerTick then
                return;
            end
        end
    end
end

local function flip(property)
    property.value = not property.value;
end

local function pressTrackButton(i)
    if shift then
        local action = trackShift[i];
        if action == "Up" then
            @NAME@.clipMatrixAperture.MoveUp(1);
        elseif action == "Down" then
            @NAME@.clipMatrixAperture.MoveDown(1);
        elseif action == "Left" then
            @NAME@.clipMatrixAperture.MoveLeft(1);
        elseif action == "Right" then
            @NAME@.clipMatrixAperture.MoveRight(1);
        else
            faderMode = action;
            mpc.ui.ShowTUIFeedback("@LABEL@ faders: " .. faderMode);
        end
    elseif trackMode == "Stop Clip" then
        @NAME@.clipMatrixAperture.StopClipsOnTrack(i);
    elseif trackMode == "Select" then
        @NAME@.clipMatrixAperture.SelectTrack(i);
    else
        local track = trackAt(i);
        if track ~= nil then
            flip(track[modeProperty[trackMode]]);
        end
    end
end

local function pressSceneButton(i)
    if not shift then
        @NAME@.clipMatrixAperture.TriggerRow(i);
        return;
    end
    local action = sceneShift[i];
    if action == "Stop All" then
        mpc.clipMatrix.StopAllClips();
    elseif action == "Play" then
        mpc.sequencer.TogglePlay();
    elseif action == "Record" then
        mpc.sequencer.Record();
    elseif action ~= nil then
        trackMode = action;
        mpc.ui.ShowTUIFeedback("@LABEL@ buttons: " .. trackMode);
    end
end

-- 64 is the centre of a 0-127 control, 0.5 the centre of MPC's pan
local function panPosition(value)
    return value <= 64 and value / 128 or 0.5 + (value - 64) / 126;
end

local function moveFader(i, value)
    local position = value / 127;
    if i == size then                            -- fader 9: the main output
        for index = 0, mpc.tracks.masterTracks.Count.value - 1 do
            local master = mpc.tracks.masterTracks[index];
            if master.Type.value == "Output" then
                master.Volume.value = position * position;
                return;
            end
        end
        return;
    end
    local track = trackAt(i);
    if track == nil then
        return;
    end
    if faderMode == "Volume" then
        -- MPC's volume is a gain; squaring makes it follow the fader more evenly.
        track.Volume.value = position * position;
    elseif faderMode == "Pan" then
        track.Pan.value = panPosition(value);
    elseif faderMode == "Send 1" then
        track.Send1.value = position;
    else
        track.Send2.value = position;
    end
end

--------------------------- REQUIRED FUNCTIONS -------------------------

function @NAME@.HandleMIDINoteOn(ch, note, velocity)
    if note == shiftButton then
        shift = true;
        return;
    end
    -- MPC can stop working if a script changes the project while a pop-up is open.
    if mpc.engineMode.CurrentPopup.value ~= "No Popup" then
        return;
    end
    if note <= lastPad then
        @NAME@.clipMatrixAperture.TriggerClip(note % size, size - 1 - note // size);
    elseif note >= firstTrackButton and note < firstTrackButton + size then
        pressTrackButton(note - firstTrackButton);
    elseif note >= firstSceneButton and note < firstSceneButton + size then
        pressSceneButton(note - firstSceneButton);
    end
end

function @NAME@.HandleMIDINoteOff(ch, note, velocity)
    if note == shiftButton then
        shift = false;
    end
end

function @NAME@.HandleMIDICC(ch, cc, value)
    if cc >= firstFaderCC and cc <= firstFaderCC + size then
        moveFader(cc - firstFaderCC, value);
    end
end

function @NAME@.HandleMIDISysex(sysexChars)
end

function @NAME@.HandleTimer()
    refreshLights();
end

function @NAME@.OnLoad()
    resetState();

    for _, note in ipairs(notes) do
        @NAME@.mappings.script.AddNoteToScript(ctrl, note);
    end
    @NAME@.mappings.script.AddNoteToScript(ctrl, shiftButton);
    for i = 0, size do
        @NAME@.mappings.script.AddCCToScript(ctrl, firstFaderCC + i);
    end

    @NAME@.clipMatrixAperture.SetColumns(size);
    @NAME@.clipMatrixAperture.SetRows(size);
    @NAME@.clipMatrixAperture.SetFollowsTUI(false);
    @NAME@.clipMatrixAperture.SetLabel("@LABEL@");
    @NAME@.clipMatrixAperture.Show();
    @NAME@.timer.Start(pollMs);
end

function @NAME@.OnUnload()
    @NAME@.timer.Stop();
    @NAME@.clipMatrixAperture.Hide();
    for _, note in ipairs(notes) do
        if sent[note] ~= nil and sent[note] ~= light.off then
            @NAME@.midiOut.SendMIDINoteOn(ctrl, note, 0, port);
        end
        @NAME@.mappings.script.RemoveNoteToScript(ctrl, note);
    end
    @NAME@.mappings.script.RemoveNoteToScript(ctrl, shiftButton);
    for i = 0, size do
        @NAME@.mappings.script.RemoveCCToScript(ctrl, firstFaderCC + i);
    end
    sent = {};
end
