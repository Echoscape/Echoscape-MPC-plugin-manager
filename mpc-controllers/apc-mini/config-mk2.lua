local firstTrackButton = 100;
local firstSceneButton = 112;
local shiftButton = 122;
local firstFaderCC = 48;

-- Lights: the velocity is a palette colour, the channel the behaviour (6 solid, 8 pulse, 13 blink)
local solid, pulse, blink = 6 * 128, 8 * 128, 13 * 128;
local light = {
    off = solid,
    ready = solid + 9,           -- orange
    willPlay = blink + 21,       -- green, blinking
    playing = pulse + 21,        -- green, pulsing
    willStop = blink + 9,        -- orange, blinking
    willRecord = blink + 5,      -- red, blinking
    recording = pulse + 5,       -- red, pulsing
};
local buttonOff = 0;
local buttonOn = 1;
local buttonBlink = 2;

-- What SHIFT + a button does. The names follow the print on the APC mini mk2. SHIFT + Drum and
-- SHIFT + Note belong to the device itself (its own pad modes), so they do nothing here.
local trackShift = { [0] = "Volume", "Pan", "Send 1", "Send 2", "Up", "Down", "Left", "Right" };
local sceneShift = { [0] = "Stop Clip", "Solo", "Mute", "Rec Arm", "Select", nil, nil, "Stop All" };
local modeProperty = { ["Solo"] = "Solo", ["Rec Arm"] = "RecArm", ["Mute"] = "Mute" };
