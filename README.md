# ECHOSCAPE Plugin Store

**A storefront and installer for ECHOSCAPE's Akai MPC plugins.** Browse the plugins, connect your MPC's USB drive or SD card, and press **Install**. Each plugin goes straight into the drive's `VST2 Plugins` folder, ready for MPC OS 3.10.1+. The store also updates and removes plugins, and lets players send feedback or bug reports.

![The store](docs/store.jpg)

## Downloads

### Plugin Store 1.1.5: one zip per platform

| File | For |
|---|---|
| [Plugin-Store-1.1.5-MPC-Gen1.zip](mpc-plugin/release/Plugin-Store-1.1.5-MPC-Gen1.zip) | MPC standalone, 32-bit models (Live, Live II, One, X, Key 61, Force) |
| [Plugin-Store-1.1.5-MPC-Gen2.zip](mpc-plugin/release/Plugin-Store-1.1.5-MPC-Gen2.zip) | MPC standalone, 64-bit models (Live 3, One gen2 and newer) |

Each zip has an INSTALL.txt. Not sure which MPC zip you need? Install from the ECHOSCAPE Plugin Store, which works on every model.

## Use it

- **In the browser:** open **https://echoscape.github.io/Echoscape-MPC-plugin-manager/** in **Chrome or Edge** on a computer. Other browsers and phones can browse the store and download each plugin's zip.
- **Desktop app (Windows / Linux):** download it from [Releases](../../releases). It finds your MPC drives by itself.

Then:
1. On the MPC: **Preferences → Enhancements (Beta)**, turn on **Enable Enhancements** and **External Plugin Support** (MPC OS 3.10.1 or later).
2. Put the MPC's drive in your computer and press **Connect MPC drive**. Pick the drive's top folder, or `Documents/MPC 3` for the MPC desktop software.
3. Press **Install** on any plugin. Plugins with a newer version show **Update**, and **On my drive** lists what's installed.
4. Eject, plug the drive into the MPC and load the plugin from **External Plugins**.

Removing a plugin keeps your own files (the plugin's `Content` folder). Plugins from other makers on the drive are never touched.

![A plugin page](docs/product.jpg)

## Feedback and bug reports

Every plugin page, the drive panel and the 🐞 **Feedback** button open a short form: bug, feedback or idea. The form fills in the plugin, the version found on the player's drive, their MPC model and OS version. **Send on GitHub** opens a ready-made issue in this repo, using the forms in [`.github/ISSUE_TEMPLATE`](.github/ISSUE_TEMPLATE) and labelled `bug`, `feedback` or `idea`. **Send by email** sends the same report to ThumperMusic86@gmail.com. The **Contact** page has a QR code: scanned with a phone, it opens the email app with a message to ThumperMusic86@gmail.com ready to fill in. The address is `store.feedbackEmail` in [`tools/store.json`](tools/store.json); if you change it, also make a new `assets/contact-qr.png`.

![Feedback form](docs/feedback.jpg)

## The catalog

85 plugins, plus the Plugin Store itself. All of them have builds for both MPC generations.

- **Instruments:** Alloy, Chop Lab, Chrome Horizon, Constellation, Crate Lab, Culture, Daydream, Drumline, FM1 Remote, Hive Mind, HoloVox, HyperDrum, Kage Groove, Kitsune Vox, Lantern Drums, Loop Shifter, Luma 8, Mono Eye, Neon Foundry, Overgrowth, Scrawl, Seedbank, Shuffler, Splinter, Starline, Step Shrine, Supernova, Synthetic Muse, Wave Lanes, Wavebloom.
- **Effects:** Abyss, Aesthetica, Akiba, Altiverse, Aurora Vox, Bloom, Brain Freeze, Capsule, Colorwheel, Contour, Cosmos Grain, Drop Zone, ERAs 1960s, ERAs 1970s, ERAs 1980s, ERAs 1990s, ERAs 2000s, ERAs 2010s, ERAs 2020s, Fatal Error, Ghost Echoes, Glaze, Glee Club, Glitch Grid, Glitter Bomb, Grain Ghost, Guitar2Synth, Infinite Warp, Lift Off, Loop Kaiten, Mall Verb, Meltdown, Meltdown Classic, Mixtape 95, Model 6, Multiverse, Overdrive Kizuna, Pixel Pop, Prism Shift, Recoil, Rift, Series 9, Shoegaze Board, Spectra Phase, Spectra Resynth, Spectra Shape, Spectra Verb, Squeaky Clean, Static Shock, Stutter Pop, Stutterbox, SubSpace, Sugar Rush, Vox 2000, Warp Zone.

| File | What it is |
|---|---|
| `catalog.json` | The store's list of plugins (generated) |
| `plugins/<id>/` | Each plugin's MPC zip (with SHA-256 in the catalog), its 270×110 tile and screenshots |
| `tools/sources.json` | Where each plugin comes from: its repo, the release zip inside it, screenshots |
| `tools/store.json` | Store settings: links, and per-plugin `price` (`free`, `pay-what-you-want` or e.g. `$15`), `buy` link, `badge` (NEW / UPDATED), `featured`, `source` |
| `tools/build_catalog.py` | Builds all of the above from the plugin repos, plus the issue forms |

**Adding or updating a plugin:** put its MPC zip in its repo (any zip that holds `ECHOSCAPE - VST - <Name>/plugin.json` works; for one zip per MPC generation, list both and they are merged), add or edit its line in `tools/sources.json`, clone the plugin repos side by side, then run:

```sh
python3 tools/build_catalog.py <folder with the plugin repos>
```

**Personal-use presets and samples** must not go in the store. List them under `exclude` (with `keep` for exceptions) in `tools/sources.json` and the build leaves them out of the public zip.

Shuffler, Wavebloom, Stutterbox and FM1 Remote have no repo of their own: their `sources.json` entry points at the zip in `plugins/<id>/`
and the pictures in `tools/previews/<id>/`. To update one, put the new `<id>-<version>-mpc.zip` there and run the build. Clone this repo next to the
plugin repos as `Echoscape-MPC-plugin-manager`. FM1 Remote is GPL-3.0, so its source is public too, in [`sources/fm1-remote/`](sources/fm1-remote/):
update it together with the zip.

A plugin whose release zip is not on your computer keeps the zip that is already in `plugins/<id>/`. A repo without screenshots gets pictures drawn from the plugin's skin (`tools/skin_preview.py`).

Commit and push. The website and the desktop app read the catalog from GitHub, so everyone sees the new version without updating anything.

**Selling a plugin:** set `"price": "$15", "buy": "<Ko-fi or Bandcamp link>"` in `tools/store.json`. The button becomes **Get it**, and the buyer installs the zip they receive with **＋ Install a zip**. Leave a paid plugin's zip out of `plugins/` so it isn't public.

## Skins and preset packs

The store has two more tabs: **Skins** (ECHOSCAPE reskins of the MPC's own instruments, from
[MPC---Skin-Collection](https://github.com/Echoscape/MPC---Skin-Collection)) and **Preset packs**.

**Skins** replace images in an instrument's `Plugin Skins` folder, so they come with a warning:

- **Only install a skin if you have the factory skin backed up** (copy the instrument's original `Plugin Skins`
  folder somewhere safe first). The store asks you to confirm this before it installs anything.
- **Computer store:** press *Locate folder…* and pick the instrument's folder (for example
  `AIR Music Technology - MPC - Jura`, the one that holds `Plugin Skins`). The store checks the name, tick the backup
  box, then *Install skin*.
- **On the MPC:** the store looks for the instrument's folder by name on the MPC's drives. Skins it can't find show
  *NOT FOUND*; a folder the MPC won't let plugins write to shows *READ-ONLY* (install that skin from a computer).
  *INSTALL* needs a second tap after the backup warning.
- Either way, the first install also copies every factory file the skin replaces into
  `Plugin Skins - factory backup` inside the instrument folder (later installs only add files that copy doesn't have yet).
  **Restore factory skin** / **RESTORE** copies them back and deletes the files the skin added.

**Style skins** (Cartoon, Sakura, Neon, Glitch, Street Stencil) are catalog entries with a `style`. The site shows one card
per instrument or effect with its styles as buttons; changing style there puts the factory files back first and adds
any newly replaced file to the backup. The MPC's store does the same since 1.1.3; with
older versions tap **RESTORE** before installing another style. The zips and
pictures live in [MPC---Skin-Collection](https://github.com/Echoscape/MPC---Skin-Collection) under `styles/`, so this site
stays small. Publish that repo first, then run `python3 tools/build_styles.py <its folder>`.

**Preset packs** are listed in `tools/packs.json` and built by `tools/build_catalog.py`:

```json
{ "packs": [ {
  "id": "constellation-chip-pack", "name": "Chip Pack", "version": "1.0.0", "for": "Constellation",
  "summary": "...", "source": "packs-src/constellation-chip-pack",
  "target": { "mode": "plugin", "plugin": "constellation", "path": "Content/Presets" }
} ] }
```

`target.mode` says where the files go: `plugin` (inside an ECHOSCAPE plugin's folder in `VST2 Plugins`),
`drive` (a path from the top of the MPC drive) or `folder` (a folder the user locates, named `target.folder`).
`source` is the folder whose contents go there.

The Mini D, TubeSynth, OPx-4, Hype 2 and Reverb Pro 80s banks, the FX racks and the chord progressions come from
[MPC-Presets](https://github.com/Echoscape/MPC-Presets) (clone it as `MPC-Presets`). `only` in `tools/packs.json` takes just the named folders from
a source and keeps their names, which a `drive` pack needs.

The other 15 preset packs (Hype, Sprite, Ether, Flex Beat Player, Jura, Iona, Flavor Pro, Odyssey, Sub Factory and the six Vintage synths)
come from [ECHOSCAPE-MPC-PRESETS](https://github.com/Echoscape/ECHOSCAPE-MPC-PRESETS): clone it next to the plugin
repos (as `ECHOSCAPE-MPC-PRESETS`) before running `build_catalog.py`, or the packs show as coming soon. Each pack adds
new `ECHOSCAPE …` banks to the instrument's `Preset Banks` folder, so factory presets are never touched. The Flex Beat pack goes
to the top of the drive instead: its files are opened with Load Preset. Keep `target.path` empty for a `drive` pack, because the
MPC store shows a folder that does not exist yet as *READ-ONLY*.

Plugins: the MPC store installs the MPC build of each plugin. The catalog's `download` zip holds only the MPC
binaries; `downloadFull` (all builds, for the MPC desktop software) is what the computer store uses.

## Windows plugins and Android apps

The **Windows & Android** tab has the Windows versions of the plugins (VST3 and CLAP, for any 64-bit DAW) and the Android
apps, as plain downloads. A plugin with a Windows version also shows it on its own page. The lists are in
[`tools/downloads.json`](tools/downloads.json); the files are copied to `windows/<id>/` and `android/<id>/`:

```sh
python3 tools/build_downloads.py <folder with the plugin repos>
```

That updates only this tab (`build_catalog.py` also runs it).

- **New Windows build:** put `...-Windows-VST3.zip` and `...-Windows-CLAP.zip` in the plugin's repo, add or edit its entry
  under `windows`, and run the script. It stops if a zip holds files that are not in the plugin's public MPC zip, so
  personal-use presets and samples stay out.
- **New APK:** put it at the entry's `apk` path, change its `version`, and run the script. It must be signed with the same
  ECHOSCAPE release key as before: Android won't update an app that was signed with another key.

## MPC Sample

The **MPC Sample** tab lists what runs on Akai's MPC Sample (firmware 1.4 or later). It loads **effects only**, as Knob FX, from
`VST2 Plugins` on its microSD card, and gives the player six controls: three knobs, and three more with SHIFT. Direct link:
`https://echoscape.github.io/Echoscape-MPC-plugin-manager/#mpc-sample`. None of the effects has been tried on an MPC Sample yet.

The tab reads each plugin's `mpcSample` in `catalog.json`. `build_catalog.py` writes it from the plugin's `plugin.json`; to
refresh only this, run `python3 tools/build_mpc_sample.py`. An effect with `knobs` / `shiftKnobs` is listed under *Knobs
ready*. One without them, or with the SDK template's leftover *Gain / Tone / Mix* on other parameters, goes under *Knobs not
named yet* until its `plugin.json` gets a mapping (see `docs/knob-fx.md` in the MPC Plugin SDK).

`tools/knobs.json` holds the layouts of 24 effects that were released without one. Both scripts write them into the published
`plugin.json`, under a new version number. The zips in the plugins' own repos don't have them. A layout counts only for the
version it was checked against, so for a later release check the parameter numbers and update its entry.

## On the MPC itself: the Plugin Store plugin

The store also runs **as a plugin on standalone MPCs** (MPC OS 3.10.1 or later), so
plugins can be installed straight over the MPC's Wi-Fi, with no computer.

![Plugin Store on the MPC touch screen](mpc-plugin/screens/discover.png)

- Download [`plugin-store-1.1.5-mpc.zip`](mpc-plugin/release/plugin-store-1.1.5-mpc.zip)
  and copy its `ECHOSCAPE - VST - Plugin Store` folder into `VST2 Plugins` on the MPC drive.
- Turn on third-party plugins (Preferences > Enhancements), restart, and load
  **Plugin Store** as an insert effect on any track (audio passes through untouched).
- **DISCOVER** lists every ECHOSCAPE plugin, **INSTALLED** what is on the drive,
  **UPDATES** newer versions. Tap a card, then INSTALL / UPDATE / REMOVE (remove takes two
  taps and keeps the plugin's `Content` folder). New plugins appear after an MPC restart.
- **CONTACT** shows the QR code for emailing feedback and bug reports.
- Q-Links 13 / 14 / 15 = select / page / view.

It reads the same `catalog.json` as this site, over HTTPS with certificate checks, and checks
each zip's SHA-256 before writing anything. Source and build script: [`mpc-plugin/`](mpc-plugin/)
(`sh mpc-plugin/build.sh`, needs zig). It has been tested with a desktop test host, not yet on
MPC hardware: please report anything odd through the CONTACT page.

### As an app tile (MPC OS 3.11)

The store also comes as a launcher: a tile in the MPC's mode menu that opens it full screen, with the MPC software closed.
Download it from its card in the store. It works on an MPC Live III; other models have not been tried. **It closes MPC
without saving, so save your project first.** Source, build script and install steps: [`mpc-launcher/`](mpc-launcher/).

The [Luma 8 launcher](https://github.com/Echoscape/Luma---Handeld-Gaming-DAW-MPC-Launcher) has a card in the store as well. Launchers are listed in
`tools/downloads.json`; `tile` is the name the tile shows and `notes` are extra steps for its page.

## MIDI controller scripts (MPC OS 3.11)

The **Controllers** tab has scripts that map MIDI controllers to MPC: Nektar Impact LX, KORG nanoKEY Studio, Akai APC mini
and mk2, Behringer LM DRUM and Roland TR-8. The CONTROLLERS page of the store launcher (1.0.4) and the Plugin Store
plugin (1.1.5) puts them on the MPC's internal drive, the only place MPC reads them from. The website has them as plain downloads.
They have not been tried on hardware yet. Source, tests and zips:
[MPC---Controller-Scripts](https://github.com/Echoscape/MPC---Controller-Scripts).

## Desktop app

`desktop/` is an Electron shell around the same page, with a small file bridge that can only write inside the drive the user picked.

```sh
cd desktop && sh prepare.sh && npm install
npx electron-builder --win dir --x64 && makensis installer.nsi   # Windows installer
npx electron-builder --linux AppImage                              # Linux
```

## Links

[thumpermusic.us](https://www.thumpermusic.us/) · [Bandcamp](https://thumper1.bandcamp.com/) · [Ko-fi](https://ko-fi.com/jamiestarrmusic) · [GitHub](https://github.com/Echoscape)

## Desktop builds and GitHub release zips

`tools/desktop-port/` builds Windows (or Linux) CLAP + VST3 versions of the plugins listed in `plugins.json`, from each plugin's MPC source:

    sh tools/desktop-port/build_all.sh <folder with the plugin repos> /tmp/ports windows
    python3 tools/desktop-port/package_release.py . /tmp/ports/build-windows <folder with the plugin repos> release-zips

That makes four zips per plugin, ready to attach to a GitHub release: `-MPC-Gen1` (32-bit MPCs), `-MPC-Gen2` (64-bit MPCs), `-Windows-VST3` and `-Windows-CLAP`. `tests/port_test.cpp` loads a Linux CLAP build, plays it, moves every parameter and reloads its state.
