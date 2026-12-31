-- ECHOSCAPE: KORG nanoKEY Studio as an MPC controller
--   Knobs 1-8 -> Q-Links 1-8
-- Keys, trigger pads and the X-Y pad pass through and play MPC as usual.

----------------------------------------- SETTINGS --------------------------------------------

local channels = { 0 };          -- MIDI channels of the knobs, counted from 0: 0 is channel 1

-- Knobs 1-8. If you changed them in KORG KONTROL Editor, put your CC numbers here.
local knobCCs = { 20, 21, 22, 23, 24, 25, 26, 27 };

--------------------------- REQUIRED FUNCTIONS -------------------------

function echoNanoKeyStudio.HandleMIDINoteOn(ch, note, velocity)
end

function echoNanoKeyStudio.HandleMIDINoteOff(ch, note, velocity)
end

function echoNanoKeyStudio.HandleMIDICC(ch, cc, value)
end

function echoNanoKeyStudio.HandleMIDISysex(sysexChars)
end

function echoNanoKeyStudio.HandleTimer()
end

function echoNanoKeyStudio.OnLoad()
    for _, ch in ipairs(channels) do
        for i, cc in ipairs(knobCCs) do
            echoNanoKeyStudio.mappings.controlSurface.qlinks.AddAbsoluteCCToQLink(ch, cc, i - 1);
        end
    end
end

function echoNanoKeyStudio.OnUnload()
    for _, ch in ipairs(channels) do
        for _, cc in ipairs(knobCCs) do
            echoNanoKeyStudio.mappings.controlSurface.qlinks.RemoveAbsoluteCCToQLink(ch, cc);
        end
    end
end
