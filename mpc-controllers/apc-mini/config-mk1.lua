local firstTrackButton = 64;
local firstSceneButton = 82;
local shiftButton = 98;
local firstFaderCC = 48;

-- Lights: the velocity is the colour
local light = {
    off = 0,
    ready = 5,                   -- yellow
    willPlay = 2,                -- green, blinking
    playing = 1,                 -- green
    willStop = 6,                -- yellow, blinking
    willRecord = 4,              -- red, blinking
    recording = 3,               -- red
};
local buttonOff = 0;
local buttonOn = 1;
local buttonBlink = 2;

-- What SHIFT + a button does. The names follow the print on the APC mini.
local trackShift = { [0] = "Up", "Down", "Left", "Right", "Volume", "Pan", "Send 1", "Send 2" };
local sceneShift = { [0] = "Stop Clip", "Solo", "Rec Arm", "Mute", "Select", "Play", "Record", "Stop All" };
local modeProperty = { ["Solo"] = "Solo", ["Rec Arm"] = "RecArm", ["Mute"] = "Mute" };
