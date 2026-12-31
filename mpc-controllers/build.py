#!/usr/bin/env python3
"""Builds the controller script zips for the store.

Fills in apc-mini.template.lua for both APC mini generations, then writes dist/<id>-<version>.zip
with Devices/ECHOSCAPE/<id>/<script>.ini + .lua and INSTALL.txt. Versions come from
tools/downloads.json. After it, run tools/build_downloads.py to update the store.
"""
import json, os, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))

GENERAL = """{name} for MPC, version {version}
by ECHOSCAPE. Free. Not made or endorsed by Akai Professional or by the maker of the controller.

NOT TESTED ON HARDWARE YET. {tested}

WHAT IT DOES
{does}

NEEDS
MPC software 3.11 on an MPC, or MPC 3 desktop software.

INSTALL ON AN MPC (standalone)
1. Unzip on a computer. You need the ECHOSCAPE folder inside the Devices folder.
2. Get it into "MPC Documents/Devices" on the MPC's INTERNAL drive. Make the Devices folder if it
   isn't there. MPC does not read controller scripts from an SD card or USB drive. Either:
   - put the MPC in Controller Mode and connect it by USB; its internal drive shows up on the
     computer, or
   - turn on the network file share in Preferences > Enhancements and copy it over the network, or
   - copy it to a USB drive or SD card and move it across with the MPC's own Browser.
3. On the MPC: Preferences > Enhancements. Turn on Enable Enhancements, then Unverified Controller
   Scripts.
4. Connect the controller. If it was already connected, turn Unverified Controller Scripts off and
   on again, or restart the MPC.

INSTALL WITH THE MPC 3 DESKTOP SOFTWARE
1. Copy the ECHOSCAPE folder into:
   Windows  C:\\ProgramData\\Akai\\MPC 3\\Devices
   macOS    ~/Library/Application Support/Akai/MPC 3/Devices
   Make the Devices folder if it isn't there.
2. In MPC: Tools > Reload Controller Scripts, or restart it.

IF NOTHING HAPPENS
MPC only starts the script when the controller's port name matches one in the .ini file exactly.
Look up the name under Preferences > MIDI/Sync. If it isn't in the "input=" line{output} of the .ini file,
open that file in a text editor and add it: names are separated by commas, with no spaces around the
commas. Please send us the name too, so everyone gets the fix.
In the same MIDI list, turn Control on for the controller's port. Leave Track on if you want its keys
and pads to play your tracks.

REMOVE IT
Delete the folder again and restart the MPC.

Based on the public MPC SDK and the community notes in github.com/open-mpc/mpc-controllers.
"""


def configs():
    d = os.path.join(HERE, "apc-mini")
    template = open(os.path.join(d, "apc-mini.template.lua"), encoding="utf-8").read()
    for name, config, model, label, extra in (
            ("echoApcMini", "config-mk1.lua", "APC mini (first generation)", "APC mini",
             ",\n--                      and the two blank buttons above Stop All Clips: play, record"),
            ("echoApcMiniMk2", "config-mk2.lua", "APC mini mk2", "APC mini mk2", "")):
        cfg = open(os.path.join(d, config), encoding="utf-8").read().rstrip()
        text = template.replace("@CONFIG@", cfg)
        for key, value in (("@SHIFTEXTRA@", extra), ("@MODEL@", model), ("@LABEL@", label), ("@NAME@", name)):
            text = text.replace(key, value)
        with open(os.path.join(d, name + ".lua"), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)


def main():
    configs()
    cfg = json.load(open(os.path.join(HERE, "..", "tools", "downloads.json"), encoding="utf-8"))
    os.makedirs(os.path.join(HERE, "dist"), exist_ok=True)
    for e in cfg["controllers"]:
        base = os.path.join(HERE, *e["script"].split("/"))
        does = "\n".join("- " + line for line in e["controls"])
        text = GENERAL.format(name=e["name"], version=e["version"], does=does, tested=e["tested"],
                              output=' and the "output=" line' if "\noutput=" in open(base + ".ini").read() else "")
        out = os.path.join(HERE, "..", *e["zip"].split("/"))
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            def add(name, data):
                info = zipfile.ZipInfo(name, (2026, 12, 31, 0, 0, 0))    # fixed date: same input, same zip
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = 0o644 << 16
                z.writestr(info, data)
            for ext in (".ini", ".lua"):
                add(f"Devices/ECHOSCAPE/{e['id']}/{os.path.basename(base)}{ext}", open(base + ext, "rb").read())
            add("INSTALL.txt", text.replace("\n", "\r\n"))
        print(os.path.relpath(out, HERE))


if __name__ == "__main__":
    main()
