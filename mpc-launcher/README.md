# ECHOSCAPE Store launcher (test version)

The [Plugin Store](../mpc-plugin/) as an app tile in the MPC's mode menu, using the Launchers feature of MPC OS 3.11.
It runs full screen, with the MPC software closed, and starts MPC again when you leave. The Plugin Store plugin stays for
MPC OS 3.10 and for use in the middle of a session. How to install and use it: [INSTALL.txt](INSTALL.txt).

**Not tested on an MPC yet.** The tests run the real ARM programs in an emulator with a stand-in screen and touch panel.

![The store](screens/store.png)

## How it works

- MPC starts `tile/launch.sh` with no question asked, and gives it no way to show anything while MPC runs. So the first press
  only renames the tile to "Saved? Tap to open" (MPC reads `launcher.json` again whenever the mode menu opens), and a
  second press within two minutes opens the store.
- `launch.sh` copies the program to RAM and asks it whether it can find a touchscreen and a display. If not, MPC is
  never closed. Otherwise it stops the `acvs` service, runs the store, and starts `acvs` again however the store ended.
- `src/app.cpp` draws the plugin's own pages (`tools/gen_assets.py` packs its skin) and uses the plugin's own engine
  (`../mpc-plugin/src/store.h`), so downloads, checksums, installs and removals are the same code.
- `src/screen.h` shows pictures through Akai's `az0x-splashctl` on second-generation MPCs, or directly on the display.
- `src/touch.h` reads the touchscreen. One tap on the first start tells which way round the panel reports.
- With no touches it goes back to MPC: after a minute on the first-tap screen, after five minutes in the store.

## Build and test

    pip install ziglang==0.13.0 cairocffi Pillow
    sh build.sh --test
    python3 test/run.py store & python3 test/run.py safety      # QEMU=aarch64 or QEMU=arm runs the MPC programs

Not known until it runs on an MPC: whether `az0x-splashctl` still works this way on 3.11 (seen on 3.10.1), and the direct
display route on first-generation models.
