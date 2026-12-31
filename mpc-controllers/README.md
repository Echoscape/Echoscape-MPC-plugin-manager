# MIDI controller scripts for MPC

Scripts that let MPC 3.11 (standalone) and the MPC 3 desktop software use a MIDI controller's knobs, faders, buttons and
pads. The store's **Controllers** tab offers one zip per controller. **None has been tried on hardware yet.**

| Folder | Controller |
| --- | --- |
| `nektar-impact-lx` | Nektar Impact LX49, LX61, LX49+, LX61+ |
| `nanokey-studio` | KORG nanoKEY Studio |
| `apc-mini` | Akai APC mini and APC mini mk2 (one template, two scripts) |
| `lm-drum` | Behringer LM DRUM |
| `tr-8` | Roland TR-8, TR-8S |

What each control does is listed under `controllers` in [`tools/downloads.json`](../tools/downloads.json). Install steps are
in each zip and on the store page.

## Port names

MPC starts a script only if the port name matches a name in the `.ini` file exactly. The TR-8 name `TR-8 MIDI 1` and the
mk2 name `APC mini mk2 Control` come from other people's Linux and MPC reports. The names for the Nektar, KORG and
Behringer are likely spellings, not confirmed ones. Add the real name when someone reports it.

## Change something

```sh
pip install lupa && python3 mpc-controllers/test.py   # runs the scripts against a stand-in for MPC
node mpc-controllers/art.js                           # only if the pictures change (<id>.png: what controls do, <id>-device.png: thumbnail)
python3 mpc-controllers/build.py                      # zips, into mpc-controllers/dist
python3 tools/build_downloads.py <folder with the plugin repos>
```

`apc-mini/echo*.lua` are generated: edit `apc-mini.template.lua` or the `config-*.lua` files. Raise the version in
`tools/downloads.json` (the `version`, `zip` and `changelog` fields) for every release.

To add a controller, follow the
[MPC SDK's controller script guide](https://github.com/Echoscape/mpc-sdk/tree/main/features/code/midi-controller-scripts).
[open-mpc/mpc-controllers](https://github.com/open-mpc/mpc-controllers) has useful notes on what works on a real MPC.
