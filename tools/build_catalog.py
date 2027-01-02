#!/usr/bin/env python3
"""Builds catalog.json and plugins/<id>/ for the ECHOSCAPE storefront from the plugin repos.

usage: python3 tools/build_catalog.py <folder with the plugin repos cloned side by side>

For every entry in tools/sources.json:
  - finds the plugin's release zip in its repo (any zip holding "<Vendor> - VST - <Name>/plugin.json"),
  - repackages just that plugin folder as plugins/<id>/<id>-<version>-mpc.zip (stable layout for the app),
  - reads plugin.json for name / version / kind / description and checks which builds are inside
    (MPC 32-bit, MPC 64-bit, MPC desktop for Mac / Windows),
  - copies the 270x110 tile and up to 6 screenshots (JPEG, max 1100 px wide),
  - writes size and SHA-256 so the app can check every download.
Entries without a "zip" are listed as "coming-soon". If "zip" is set but its files are not on this computer, the plugin
keeps the zip, tile and screenshots already in plugins/<id>/.
"zip" can be a list, for plugins released as one zip per MPC generation: ["dist/*-MPC-Gen1.zip", "dist/*-MPC-Gen2.zip"]
are merged into one plugin folder that holds both builds.
When plugins/<id>/ already holds a newer version than the repo's release zips (a skin repaired here), that one is kept.
"tools/tiles/<id>.png" is the store tile of a plugin; it comes before any other tile.
"exclude" (with "keep" for exceptions) lists files that must not be published, such as presets and samples that are for
personal use only: patterns of paths inside the plugin folder, where * also matches "/".
"screens" names touch-screen pages to draw from the plugin's skin (tools/skin_preview.py) when the repo has no pictures.
Store fields (price, buy link) come from tools/store.json and are merged in.

Two zips per plugin:
  download      MPC hardware only (no Mac / Windows desktop builds): what the MPC Plugin Store installs.
  downloadFull  every build, for the computer store (MPC desktop software); only when desktop builds exist.

Skins (catalog "skins"): every "<Vendor> - <Format> - <Instrument>" folder of the skin collection repo
(sources.json "skins.repo") becomes skins/<id>/<id>-<version>.zip holding its "Plugin Skins" folder, installed
over the instrument's own "Plugin Skins" folder (target mode "folder": the store locates the instrument folder).

Preset packs (catalog "presetPacks"): tools/packs.json, see README "Preset packs".

Windows plugins and Android apps (catalog "windows", "android"): tools/build_downloads.py.
"""
import datetime, fnmatch, glob, hashlib, io, json, os, re, shutil, sys, zipfile
from PIL import Image

import build_downloads
import build_mpc_sample
import skin_preview

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "..", "plugsrc")


def find_repo_dir(repo):
    name = repo.split("/")[-1]
    for cand in (name, name.lower()):
        p = os.path.join(SRC, cand)
        if os.path.isdir(p):
            return p
    return None


def first(globs, base):
    for g in globs:
        hits = sorted(glob.glob(os.path.join(base, g)))
        if hits:
            return hits[0]
    return None


def save_jpeg(src, dst, max_w=1100):
    im = Image.open(src).convert("RGB")
    if im.width > max_w:
        im = im.resize((max_w, round(im.height * max_w / im.width)), Image.LANCZOS)
    im.save(dst, "JPEG", quality=84, progressive=True)


def make_tile(src, name, dst):
    """270x110 card art from a screenshot: cover crop, dark fade, name with an RGB-split glow."""
    from PIL import ImageDraw, ImageFilter, ImageFont, ImageChops
    W, H, S = 270, 110, 3
    im = Image.open(src).convert("RGB")
    r = max(W * S / im.width, H * S / im.height)
    im = im.resize((round(im.width * r), round(im.height * r)), Image.LANCZOS)
    x0, y0 = (im.width - W * S) // 2, max(0, (im.height - H * S) // 3)
    im = im.crop((x0, y0, x0 + W * S, y0 + H * S))
    fade = Image.new("L", (W * S, H * S))
    ImageDraw.Draw(fade).rectangle((0, 0, W * S, H * S), fill=150)
    im = Image.composite(Image.new("RGB", im.size, (6, 6, 11)), im, fade)
    font = None
    for f in ("/usr/share/fonts/truetype/google-fonts/Poppins-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"):
        if os.path.exists(f):
            font = ImageFont.truetype(f, 34 * S); break
    txt = name.upper()
    d = ImageDraw.Draw(im)
    while font and d.textlength(txt, font=font) > W * S * 0.88:
        font = ImageFont.truetype(font.path, int(font.size * 0.92))
    tw = d.textlength(txt, font=font); bb = d.textbbox((0, 0), txt, font=font)
    tx, ty = (W * S - tw) / 2, (H * S - (bb[3] - bb[1])) / 2 - bb[1] - 6 * S
    for dx, col in ((-2 * S, (255, 63, 180)), (2 * S, (63, 242, 255))):
        layer = Image.new("RGB", im.size, 0); ImageDraw.Draw(layer).text((tx + dx, ty), txt, font=font, fill=col)
        im = ImageChops.screen(im, layer.filter(ImageFilter.GaussianBlur(S)))
    ImageDraw.Draw(im).text((tx, ty), txt, font=font, fill=(244, 246, 255))
    small = ImageFont.truetype(font.path, 11 * S)
    sw = d.textlength("ECHOSCAPE", font=small)
    ImageDraw.Draw(im).text(((W * S - sw) / 2, H * S - 22 * S), "ECHOSCAPE", font=small, fill=(63, 242, 255))
    im.resize((W, H), Image.LANCZOS).save(dst)


def plugin_folder_in_zip(zf):
    for n in zf.namelist():
        if n.endswith("/plugin.json") and " - VST - " in n:
            return n[: -len("plugin.json")]
    return None


def read_plugin(paths, exclude=(), keep=()):
    """Merges the plugin folders of one or more zips. Returns (folder name, plugin.json as a dict, {relative path: bytes})."""
    folder_name, manifest, files = None, {}, {}
    for path in paths:
        zf = zipfile.ZipFile(path)
        folder = plugin_folder_in_zip(zf)
        if not folder:
            raise SystemExit(f"{path}: no plugin folder")
        name, m = folder.rstrip("/").split("/")[-1], json.loads(zf.read(folder + "plugin.json"))
        if folder_name and (name, m.get("version"), m.get("uid")) != (folder_name, manifest.get("version"), manifest.get("uid")):
            raise SystemExit(f"{path}: not the same plugin and version as {paths[0]}")
        folder_name = name
        for n in zf.namelist():
            rel = n[len(folder):]
            if not n.startswith(folder) or n.endswith("/"):
                continue
            hit = lambda patterns: any(fnmatch.fnmatchcase(rel, p) for p in patterns)
            if hit(exclude) and not hit(keep):
                continue
            data = zf.read(n)
            if rel in files and rel != "plugin.json" and files[rel].replace(b"\r\n", b"\n") != data.replace(b"\r\n", b"\n"):
                print(f"  note: {folder_name}/{rel} differs between the zips, using the one from {os.path.basename(path)}")
            files[rel] = data
        merged = {**manifest, **m}
        if manifest and merged != manifest:
            files["plugin.json"] = (json.dumps(merged, indent=2, ensure_ascii=False) + "\n").encode()
        manifest = merged
    return folder_name, manifest, files


def same_zip(path, members):
    """True if the zip at path already holds exactly these files, so it can stay as published."""
    if not os.path.exists(path):
        return False
    with zipfile.ZipFile(path) as z:
        return sorted(z.namelist()) == sorted(members) and all(z.read(n) == d for n, d in members.items())


def slug(s):
    return re.sub(r"[^a-z0-9]+", "-", s.lower()).strip("-")


def pack_zip(path, files, base, prefix):
    """files: absolute paths under base; stored in the zip as prefix + relative path. PNG/JPG/WAV are stored, the rest deflated."""
    members = {prefix + os.path.relpath(f, base).replace(os.sep, "/"): open(f, "rb").read() for f in files}
    if not same_zip(path, members):
        with zipfile.ZipFile(path, "w") as w:
            for n in sorted(members):
                info = zipfile.ZipInfo(n, date_time=(2026, 12, 17, 0, 0, 0))
                info.compress_type = zipfile.ZIP_STORED if n.lower().endswith((".png", ".jpg", ".jpeg", ".wav")) else zipfile.ZIP_DEFLATED
                info.external_attr = 0o644 << 16
                w.writestr(info, members[n])
    d = open(path, "rb").read()
    return {"size": len(d), "sha256": hashlib.sha256(d).hexdigest(), "files": len(files)}


def old_catalog_skins():
    path = os.path.join(ROOT, "catalog.json")
    return json.load(open(path, encoding="utf-8")).get("skins", []) if os.path.exists(path) else []


def build_skins(cfg, store):
    """One catalog entry per instrument folder in the skin collection repo."""
    out = []
    repo_dir = find_repo_dir(cfg["repo"]) if cfg.get("repo") else None
    if not repo_dir:
        if cfg.get("repo"):
            print("skip skins (repo not cloned):", cfg["repo"])
        return out
    meta = cfg.get("meta", {})
    for folder in sorted(os.listdir(repo_dir)):
        ps = os.path.join(repo_dir, folder, "Plugin Skins")
        if folder.startswith(".") or not os.path.isdir(ps) or folder.count(" - ") < 2:
            continue
        vendor, fmt, instrument = folder.split(" - ", 2)
        sid = "skin-" + slug(instrument)
        m = meta.get(sid, {})
        version = m.get("version", cfg.get("version", "1.0.0"))
        dest = os.path.join(ROOT, "skins", sid)
        os.makedirs(dest, exist_ok=True)
        for f in glob.glob(os.path.join(dest, "*")):
            if os.path.basename(f) != f"{sid}-{version}.zip":
                os.remove(f)
        files = [os.path.join(dp, f) for dp, _, fs in os.walk(ps) for f in fs if not f.startswith(".")]
        z = os.path.join(dest, f"{sid}-{version}.zip")
        info = pack_zip(z, files, ps, "Plugin Skins/")
        prev = os.path.join(repo_dir, folder, "preview.png")
        entry = {
            "id": sid, "type": "skin", "name": instrument, "instrument": instrument, "vendor": vendor, "format": fmt,
            "version": version, "status": "available",
            "summary": m.get("summary") or f"ECHOSCAPE reskin of {instrument}: new colours and artwork over its touch-screen panels. "
                                           f"Replaces files in the instrument's Plugin Skins folder.",
            "target": {"mode": "folder", "folder": folder, "path": "Plugin Skins"},
            "download": {"url": f"skins/{sid}/{os.path.basename(z)}", **info},
            "repo": cfg["repo"], "tags": ["skin", instrument.lower()], "price": "free",
            "tip": store.get("defaults", {}).get("tip", ""),
        }
        if os.path.exists(prev):
            make_tile(prev, instrument, os.path.join(dest, "tile.png"))
            save_jpeg(prev, os.path.join(dest, "shot1.jpg"))
            entry["tile"] = f"skins/{sid}/tile.png"
            entry["images"] = [f"skins/{sid}/shot1.jpg"]
        out.append(entry)
        print(f"{sid:28s} skin  {info['files']:4d} files {info['size'] / 1e6:5.1f} MB  -> {folder}")
    out += [p for p in old_catalog_skins() if p.get("style")]   # the style skins, see tools/build_styles.py
    return out


def build_packs(store):
    """tools/packs.json: [{id, name, summary, version, for, target: {mode, plugin|folder, path}, source: folder (relative to
    the repo or plugsrc), only: [subfolders to take from source, with their names], tags, images}]. mode: "plugin" = inside an ECHOSCAPE plugin's folder in VST2 Plugins,
    "drive" = a path from the drive's top folder, "folder" = a folder the user locates (named target.folder)."""
    path = os.path.join(HERE, "packs.json")
    if not os.path.exists(path):
        return []
    out = []
    for p in json.load(open(path)).get("packs", []):
        src = p.get("source", "")
        base = src if os.path.isabs(src) else (os.path.join(ROOT, src) if os.path.exists(os.path.join(ROOT, src)) else os.path.join(SRC, src))
        entry = {k: v for k, v in p.items() if k not in ("source", "only")}
        entry.update({"type": "preset", "status": "available" if os.path.isdir(base) else "coming-soon"})
        entry.setdefault("version", "1.0.0")
        if os.path.isdir(base):
            dest = os.path.join(ROOT, "packs", p["id"])
            os.makedirs(dest, exist_ok=True)
            for f in glob.glob(os.path.join(dest, "*.zip")):
                if os.path.basename(f) != f"{p['id']}-{entry['version']}.zip":
                    os.remove(f)
            tops = [os.path.join(base, s) for s in p.get("only", [""])]
            files = [os.path.join(dp, f) for top in tops for dp, _, fs in os.walk(top) for f in fs if not f.startswith(".")]
            z = os.path.join(dest, f"{p['id']}-{entry['version']}.zip")
            entry["download"] = {"url": f"packs/{p['id']}/{os.path.basename(z)}", **pack_zip(z, files, base, "")}
        # the pack's artwork is committed in packs/<id>/ (tile.png, shot1.jpg...); packs.json can name others
        art = f"packs/{p['id']}"
        if os.path.exists(os.path.join(ROOT, art, "tile.png")):
            entry.setdefault("tile", f"{art}/tile.png")
        shots = sorted(glob.glob(os.path.join(ROOT, art, "shot*.jpg")), key=lambda f: int(re.search(r"(\d+)\.jpg$", f).group(1)))
        if shots:
            entry.setdefault("images", [f"{art}/{os.path.basename(f)}" for f in shots])
        entry.setdefault("price", "free")
        out.append(entry)
    return out


def zip_version(paths):
    """The version in a plugin zip's plugin.json as a tuple of numbers, to compare two zips."""
    return tuple(int(n) for n in re.findall(r"\d+", read_plugin(paths, (), ())[1].get("version", "0")))


def main():
    src = json.load(open(os.path.join(HERE, "sources.json")))
    store = json.load(open(os.path.join(HERE, "store.json")))
    out = []
    for e in src["plugins"]:
        pid = e["id"]
        repo_dir = find_repo_dir(e["repo"])
        if not repo_dir:
            print("skip (repo not cloned):", pid)
            continue
        dest = os.path.join(ROOT, "plugins", pid)
        os.makedirs(dest, exist_ok=True)
        entry = {"id": pid, "repo": e["repo"], "tags": e.get("tags", [])}
        manifest = {}
        patterns = [e["zip"]] if isinstance(e.get("zip"), str) else e.get("zip", [])
        found = [sorted(glob.glob(os.path.join(repo_dir, g))) for g in patterns]
        sources = [hits[-1] for hits in found if hits]
        reuse = False
        if patterns and len(sources) < len(patterns):
            published = sorted(glob.glob(os.path.join(dest, "*-all.zip"))) or sorted(glob.glob(os.path.join(dest, "*-mpc.zip")))
            if not published:
                raise SystemExit(f"{pid}: release zip not found: {patterns}")
            print(f"  note: {pid}: release zip not on this computer, keeping the published one")
            sources, reuse = published[-1:], True
        kept = sorted(glob.glob(os.path.join(dest, "*-mpc.zip")))
        if sources and not reuse and kept and zip_version(kept[-1:]) > zip_version(sources):
            print(f"  note: {pid}: the published version is newer than the release zip, keeping it")
            sources = sorted(glob.glob(os.path.join(dest, "*-all.zip"))) or kept
            sources, reuse = sources[-1:], True
        old = {} if reuse else {f: open(f, "rb").read() for f in glob.glob(os.path.join(dest, "*")) if not f.endswith(".zip")}
        for f in old:
            os.remove(f)
        tile_bytes = None
        plugin_files = {}
        if sources:
            folder_name, manifest, plugin_files = read_plugin(sources, e.get("exclude", ()), e.get("keep", ()))
            manifest = build_mpc_sample.apply_layout(pid, manifest, plugin_files)
            version = manifest.get("version", "1.0.0")
            rel = sorted(plugin_files)
            desktop = tuple(x for x in (manifest.get("macOS-arm64"), manifest.get("macOS-intel64")) if x)
            def is_desktop(r):
                return (desktop and r.startswith(tuple(d + "/" for d in desktop))) or r == manifest.get("windows-intel64") \
                    or r.startswith(("VST/macOS-", "VST/windows-"))
            def write_zip(kind, names):
                path = os.path.join(dest, f"{pid}-{version}-{kind}.zip")
                members = {folder_name + "/" + n: plugin_files[n] for n in names}
                if not same_zip(path, members):
                    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as w:
                        for n in sorted(members):
                            info = zipfile.ZipInfo(n, date_time=(2026, 12, 16, 0, 0, 0))
                            info.compress_type = zipfile.ZIP_DEFLATED
                            info.external_attr = 0o644 << 16
                            w.writestr(info, members[n])
                data = open(path, "rb").read()
                if len(data) > 100 * 1024 * 1024:
                    raise SystemExit(f"{path}: GitHub refuses files over 100 MB")
                written.append(path)
                return {"url": f"plugins/{pid}/{os.path.basename(path)}", "size": len(data),
                        "sha256": hashlib.sha256(data).hexdigest(), "files": len(names)}
            written = []
            mpc_names = [n for n in rel if not is_desktop(n)]
            download = write_zip("mpc", mpc_names)
            full = write_zip("all", rel) if len(mpc_names) != len(rel) else None
            for f in glob.glob(os.path.join(dest, "*.zip")):
                if f not in written:
                    os.remove(f)
            builds = []
            if manifest.get("file32") in rel: builds.append("mpc-arm32")
            if manifest.get("file64") in rel: builds.append("mpc-arm64")
            if any(r.startswith((manifest.get("macOS-arm64") or "\0") + "/") for r in rel): builds.append("mac-arm64")
            if any(r.startswith((manifest.get("macOS-intel64") or "\0") + "/") for r in rel): builds.append("mac-intel64")
            if manifest.get("windows-intel64") in rel: builds.append("windows-x64")
            user_data = [d for d in ("Content",) if any(r.startswith(d + "/") for r in rel)]
            entry.update({"status": "available", "folder": folder_name, "download": download, "builds": builds, "userData": user_data})
            if full:
                entry["downloadFull"] = full
            sample = build_mpc_sample.info(pid, manifest, builds)
            if sample:
                entry["mpcSample"] = sample
            tile_bytes = plugin_files.get("Plugin Skins/browser_images/soundsmode.png")
        else:
            mpath = os.path.join(repo_dir, e.get("manifest", "plugin.json"))
            if os.path.exists(mpath):
                manifest = json.load(open(mpath))
            entry["status"] = "coming-soon"
        name = e.get("name") or manifest.get("name") or pid
        desc = e.get("summary") or manifest.get("description") or ""
        desc = re.sub(r"^" + re.escape(name) + r":\s*", "", desc)
        desc = desc[:1].upper() + desc[1:]
        entry.update({
            "name": name, "manufacturer": manifest.get("manufacturer", "ECHOSCAPE"),
            "version": manifest.get("version") or e.get("version", "1.0.0"),
            "kind": manifest.get("kind") or e.get("kind", "effect"),
            "category": manifest.get("category", ""), "uid": manifest.get("uid", ""),
            "summary": desc, "released": e.get("released", ""), "changelog": e.get("changelog", ""),
        })
        # tile: the plugin's own Sounds-mode tile, else a repo tile, else made from the first picture
        tile_dst = os.path.join(dest, "tile.png")
        if not reuse:
            shots = []
            for g in e.get("images", []):
                for f in sorted(glob.glob(os.path.join(repo_dir, g))):
                    if not os.path.basename(f).startswith("tile") and f not in shots:
                        shots.append(f)
            if not shots and "Plugin Skins/TUI.json" in plugin_files:
                skin = {n[len("Plugin Skins/"):]: d for n, d in plugin_files.items() if n.startswith("Plugin Skins/")}
                pfile = os.path.join(HERE, "params", f"{pid}.json")
                params = json.load(open(pfile, encoding="utf-8")) if os.path.exists(pfile) else None
                for _, im in skin_preview.pages(skin, limit=6, pick=e.get("screens"), params=params):
                    shots.append(io.BytesIO())
                    im.save(shots[-1], "PNG")
            t = first([e["tile"]] if e.get("tile") else [], repo_dir)
            if tile_bytes:
                open(tile_dst, "wb").write(tile_bytes)
            elif t:
                Image.open(t).convert("RGBA").save(tile_dst)
            elif shots:
                make_tile(shots[0], name, tile_dst)
            for i, f in enumerate(shots[:6]):
                save_jpeg(f, os.path.join(dest, f"shot{i + 1}.jpg"))
        own_tile = os.path.join(HERE, "tiles", f"{pid}.png")
        if os.path.exists(own_tile):
            shutil.copyfile(own_tile, tile_dst)
        if os.path.exists(tile_dst):
            entry["tile"] = f"plugins/{pid}/tile.png"
        entry["images"] = [f"plugins/{pid}/{os.path.basename(f)}" for f in sorted(glob.glob(os.path.join(dest, "shot*.jpg")))]
        entry.update(store.get("defaults", {}))
        entry.update(store.get("plugins", {}).get(pid, {}))
        out.append(entry)
        print(f"{pid:14s} {entry['status']:12s} v{entry['version']:6s} {len(entry['images'])} shots "
              f"{entry.get('download', {}).get('size', 0) / 1e6:5.1f} MB {entry.get('builds', '')}")
    skins = build_skins(src.get("skins", {}), store)
    packs = build_packs(store)
    cat = {
        "schema": 2, "store": store.get("store", {}),
        "updated": datetime.date.today().isoformat(),
        "plugins": out, "skins": skins, "presetPacks": packs,
        **build_downloads.build(SRC),
    }
    json.dump(cat, open(os.path.join(ROOT, "catalog.json"), "w"), indent=1)
    print("catalog.json:", len(out), "plugins,", len(skins), "skins,", len(packs), "preset packs")
    import make_issue_forms
    make_issue_forms.main()


if __name__ == "__main__":
    main()
