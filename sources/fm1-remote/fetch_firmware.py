#!/usr/bin/env python3
"""Download the firmwares FM1 Remote ships with into Content/firmware/.

They come from RemoteFM1FW's latest release (https://github.com/Quixotic7/RemoteFM1FW), the same .rfm1 files the
RemoteFM1 apps and remotefm1.com run. Each file carries its own licence texts and the source commit it was built
from. Add any other .rfm1 to Content/firmware/ (or to the installed plugin's Content/firmware/ on the MPC) and it
shows up in the Firmware list.

    python fetch_firmware.py            # the default set
    python fetch_firmware.py a22-1.0.1  # any other file in that release, by name without .rfm1
"""
import os
import sys
import urllib.request

RELEASE = "https://github.com/Quixotic7/RemoteFM1FW/releases/latest/download/"
DEFAULT = [
    "felucca-1.8.4",      # Leo Kuroshita (Hugelton Instruments), GPL-3.0-only
    "choralroot-0.46",    # Quixotic7, GPL-3.0-only
    "chipbox-1.5.5",      # pbarilla, GPL-3.0-only
]


def main():
    names = sys.argv[1:] or DEFAULT
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "Content", "firmware")
    os.makedirs(out, exist_ok=True)
    for name in names:
        file = name if name.endswith(".rfm1") else name + ".rfm1"
        dest = os.path.join(out, file)
        if os.path.exists(dest):
            print("have", file)
            continue
        print("fetching", file)
        with urllib.request.urlopen(RELEASE + file) as r:
            data = r.read()
        if data[:4] != b"\0asm":
            sys.exit("%s is not a WebAssembly module (got %d bytes)" % (file, len(data)))
        with open(dest + ".part", "wb") as f:
            f.write(data)
        os.replace(dest + ".part", dest)


if __name__ == "__main__":
    main()
