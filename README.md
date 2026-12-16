# ECHOSCAPE Plugin Store

**A storefront and installer for ECHOSCAPE's Akai MPC plugins.** Browse the plugins, connect your MPC's USB drive or SD card, and press **Install**. Each plugin goes straight into the drive's `VST2 Plugins` folder, ready for MPC OS 3.10.1+. The store also updates and removes plugins, and lets players send feedback or bug reports.

![The store](docs/store.jpg)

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

Plugins: Chop Lab, Drop Zone, Fatal Error, Ghost Echoes, Seedbank, Pixel Pop, Glaze, Capsule and Series 9. Coming soon: Akiba, Constellation, Contour, Loop Shifter and Glitch Grid.

| File | What it is |
|---|---|
| `catalog.json` | The store's list of plugins (generated) |
| `plugins/<id>/` | Each plugin's MPC zip (with SHA-256 in the catalog), its 270×110 tile and screenshots |
| `tools/sources.json` | Where each plugin comes from: its repo, the release zip inside it, screenshots |
| `tools/store.json` | Store settings: links, and per-plugin `price` (`free`, `pay-what-you-want` or e.g. `$15`), `buy` link, `badge` (NEW / UPDATED), `featured`, `source` |
| `tools/build_catalog.py` | Builds all of the above from the plugin repos, plus the issue forms |

**Adding or updating a plugin:** put its MPC zip in its repo (any zip that holds `ECHOSCAPE - VST - <Name>/plugin.json` works), add or edit its line in `tools/sources.json`, clone the plugin repos side by side, then run:

```sh
python3 tools/build_catalog.py <folder with the plugin repos>
```

Commit and push. The website and the desktop app read the catalog from GitHub, so everyone sees the new version without updating anything.

**Selling a plugin:** set `"price": "$15", "buy": "<Ko-fi or Bandcamp link>"` in `tools/store.json`. The button becomes **Get it**, and the buyer installs the zip they receive with **＋ Install a zip**. Leave a paid plugin's zip out of `plugins/` so it isn't public.

## Desktop app

`desktop/` is an Electron shell around the same page, with a small file bridge that can only write inside the drive the user picked.

```sh
cd desktop && sh prepare.sh && npm install
npx electron-builder --win dir --x64 && makensis installer.nsi   # Windows installer
npx electron-builder --linux AppImage                              # Linux
```

## Links

[thumpermusic.us](https://www.thumpermusic.us/) · [Bandcamp](https://thumper1.bandcamp.com/) · [Ko-fi](https://ko-fi.com/jamiestarrmusic) · [GitHub](https://github.com/Echoscape)
