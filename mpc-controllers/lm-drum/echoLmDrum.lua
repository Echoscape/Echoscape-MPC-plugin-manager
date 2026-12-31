-- ECHOSCAPE: Behringer LM DRUM as an MPC controller
--   The 16 drums -> MPC pads A01-A16
-- The LM DRUM receives CCs for tuning and filter but never sends them, so its knobs cannot
-- control MPC.

----------------------------------------- SETTINGS --------------------------------------------

-- The LM DRUM's MIDI transmit channel, counted from 0. Channels 1 and 10 are listed.
local channels = { 0, 9 };

-- Notes in pad order: A01, A02, ... A16
local notes = {
    36, 40, 42, 46,      -- bass drum, snare, closed hi-hat, open hi-hat
    45, 47, 50, 37,      -- low tom, mid tom, high tom, sidestick
    39, 49, 51, 56,      -- claps, crash, ride, cowbell
    69, 54, 64, 63,      -- cabasa, tambourine, low conga, high conga
};

--------------------------- REQUIRED FUNCTIONS -------------------------

function echoLmDrum.HandleMIDINoteOn(ch, note, velocity)
end

function echoLmDrum.HandleMIDINoteOff(ch, note, velocity)
end

function echoLmDrum.HandleMIDICC(ch, cc, value)
end

function echoLmDrum.HandleMIDISysex(sysexChars)
end

function echoLmDrum.HandleTimer()
end

function echoLmDrum.OnLoad()
    for _, ch in ipairs(channels) do
        for i, note in ipairs(notes) do
            echoLmDrum.mappings.pads.AddNoteToVirtualPad(ch, note, i - 1);
        end
    end
end

function echoLmDrum.OnUnload()
    for _, ch in ipairs(channels) do
        for _, note in ipairs(notes) do
            echoLmDrum.mappings.pads.RemoveNoteToVirtualPad(ch, note);
        end
    end
end
