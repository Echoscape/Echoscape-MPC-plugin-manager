#!/usr/bin/env python3
"""Builds the store's "Windows & Android" tab and its MPC launchers from tools/downloads.json.

usage: python3 tools/build_downloads.py <folder with the plugin repos cloned side by side>

Updates only the "windows", "android", "launchers" and "controllers" lists in catalog.json and the files in the folders
of the same names, so it can run on its own. tools/build_catalog.py calls it too. The MPC's Plugin Store ignores all four.

  windows/<id>/<id>-<version>-windows-<format>.zip   the release zip from the plugin's repo, unchanged
  android/<id>/<id>-<version>.apk                    the signed APK, unchanged, plus its screenshots
  launchers/<id>/<id>-<version>.zip                  a mode menu launcher built in this repo, plus its screenshots
  controllers/<id>/<id>-<version>.zip                a MIDI controller script, plus its pictures, as listed in
                                                     controllers.json of the MPC---Controller-Scripts repo

If a source file is not on this computer, the entry already in catalog.json is kept. Windows zips may only hold content
that is already public in the plugin's MPC zip (or fonts, pictures and text): anything else stops the build, so
personal-use presets and samples can't slip into this public repo.
"""
import datetime, glob, hashlib, io, json, os, re, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
HARMLESS = re.compile(r"(\.(vst3|clap|txt|md|png|ttf|svg)|plugin\.json|TUI\.json|Q-Links\.json|\.keep)$", re.I)


def info(path):
    d = open(path, "rb").read()
    if len(d) > 100 * 1024 * 1024:
        raise SystemExit(f"{path}: GitHub refuses files over 100 MB")
    return {"url": os.path.relpath(path, ROOT).replace(os.sep, "/"), "size": len(d), "sha256": hashlib.sha256(d).hexdigest()}


def put(src, dst):
    """Copies src to dst; leaves dst alone when it already has the same bytes."""
    data = open(src, "rb").read()
    if not os.path.exists(dst) or open(dst, "rb").read() != data:
        open(dst, "wb").write(data)
    return dst


def clean(folder, keep):
    for f in glob.glob(os.path.join(folder, "*")):
        if f not in keep:
            os.remove(f)


def digest(data):
    return hashlib.sha256(data.replace(b"\r\n", b"\n")).digest()


def public_content(pid):
    out = set()
    for f in glob.glob(os.path.join(ROOT, "plugins", pid, "*.zip")):
        with zipfile.ZipFile(f) as z:
            out |= {digest(z.read(n)) for n in z.namelist() if not n.endswith("/")}
    return out


def check_content(path, public):
    with zipfile.ZipFile(path) as z:
        bad = [n for n in z.namelist() if not n.endswith("/") and not HARMLESS.search(n) and digest(z.read(n)) not in public]
    if bad:
        raise SystemExit(f"{path}: these files are not in the plugin's public MPC zip, check that they may be published:\n  " + "\n  ".join(bad[:20]))


def build_windows(cfg, src, old):
    out = []
    for e in cfg:
        pid, found = e["id"], {}
        for fmt, pattern in e["files"].items():
            hits = glob.glob(os.path.join(src, e["repo"].split("/")[-1], pattern))
            if len(hits) > 1:
                raise SystemExit(f"{pid}: more than one zip matches {pattern}: {hits}")
            if hits:
                found[fmt] = hits[0]
        if len(found) < len(e["files"]):
            print(f"  note: {pid}: Windows zip not on this computer, " + ("keeping the published one" if pid in old else "left out"))
            if pid in old:
                out.append(old[pid])
            continue
        versions = {re.search(r"[-_]v?(\d+\.\d+\.\d+)[-_]", os.path.basename(f)).group(1) for f in found.values()}
        if len(versions) != 1:
            raise SystemExit(f"{pid}: the zips have different versions: {found}")
        version, public = versions.pop(), public_content(pid)
        dest = os.path.join(ROOT, "windows", pid)
        os.makedirs(dest, exist_ok=True)
        files, names, kept = [], [], []
        for fmt, f in found.items():
            check_content(f, public)
            slug = re.sub(r"[^a-z0-9]+", "-", fmt.lower())
            dst = put(f, os.path.join(dest, f"{pid}-{version}-windows-{slug}.zip"))
            kept.append(dst)
            files.append({"format": fmt, **info(dst)})
            with zipfile.ZipFile(f) as z:
                names += z.namelist()
        clean(dest, kept)
        arch = ["x64"] + (["arm64"] if any(re.search(r"arm64", n, re.I) for n in names) else [])
        window = e.get("window") or ("skin" if any("Plugin Skins/" in n for n in names) else "daw")
        out.append({"id": pid, "version": version, "arch": arch, "window": window, "files": files})
        print(f"{pid:18s} windows v{version:6s} {'+'.join(arch):10s} {window:5s} {sum(x['size'] for x in files) / 1e6:5.1f} MB")
    return out


def build_files(cfg, src, old, kind, key, ext):
    """One download with screenshots per entry: APKs (key "apk"), MPC launchers and controller scripts (key "zip")."""
    from PIL import Image
    out = []
    for e in cfg:
        file = os.path.join(src, e[key])
        shots = [os.path.join(src, i) for i in e.get("images", [])]
        if not os.path.exists(file) or not all(map(os.path.exists, shots)):
            print(f"  note: {e['id']}: {ext} or screenshots not on this computer, " + ("keeping the published one" if e["id"] in old else "left out"))
            if e["id"] in old:
                out.append(old[e["id"]])
            continue
        dest = os.path.join(ROOT, kind, e["id"])
        os.makedirs(dest, exist_ok=True)
        dst = put(file, os.path.join(dest, f"{e['id']}-{e['version']}.{ext}"))
        kept, images = [dst], []
        for i, f in enumerate(shots):
            im = Image.open(f).convert("RGB")
            im.thumbnail((1100, 1100), Image.LANCZOS)
            b = io.BytesIO()
            im.save(b, "JPEG", quality=84, progressive=True)
            p = os.path.join(dest, f"shot{i + 1}.jpg")
            open(p, "wb").write(b.getvalue())
            kept.append(p)
            images.append(os.path.relpath(p, ROOT).replace(os.sep, "/"))
        extra = {}
        if kind == "controllers":   # wide picture for the cards, also the thumbnail in the MPC store and launcher
            p = os.path.join(dest, "tile.png")
            Image.open(os.path.join(src, e["tile"])).convert("RGB").quantize(256, method=Image.Quantize.MEDIANCUT).save(p, optimize=True)
            kept.append(p)
            extra["tile"] = os.path.relpath(p, ROOT).replace(os.sep, "/")
        clean(dest, kept)
        out.append({**{k: v for k, v in e.items() if k not in (key, "images", "script")}, "download": info(dst), "images": images, **extra})
        print(f"{e['id']:18s} {kind} v{e['version']}")
    return out


def build(src):
    """Returns {"windows": [...], "android": [...], "launchers": [...], "controllers": [...]} for catalog.json."""
    cfg = json.load(open(os.path.join(HERE, "downloads.json"), encoding="utf-8"))
    path = os.path.join(ROOT, "catalog.json")
    cat = json.load(open(path, encoding="utf-8")) if os.path.exists(path) else {}
    old = {k: {e["id"]: e for e in cat.get(k, [])} for k in ("windows", "android", "launchers", "controllers")}
    scripts = os.path.join(src, "MPC---Controller-Scripts")
    if os.path.exists(os.path.join(scripts, "controllers.json")):
        controllers = build_files(json.load(open(os.path.join(scripts, "controllers.json"), encoding="utf-8"))["controllers"], scripts, old["controllers"], "controllers", "zip", "zip")
    else:
        print("  note: MPC---Controller-Scripts is not on this computer, keeping the published controller scripts")
        controllers = list(old["controllers"].values())
    return {"windows": build_windows(cfg["windows"], src, old["windows"]),
            "android": build_files(cfg["android"], src, old["android"], "android", "apk", "apk"),
            "launchers": build_files(cfg["launchers"], ROOT, old["launchers"], "launchers", "zip", "zip"),
            "controllers": controllers}


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    path = os.path.join(ROOT, "catalog.json")
    result = build(sys.argv[1])
    cat = json.load(open(path, encoding="utf-8"))
    cat.update(result)
    cat["updated"] = datetime.date.today().isoformat()
    json.dump(cat, open(path, "w", encoding="utf-8"), indent=1)
    print("catalog.json:", len(cat["windows"]), "Windows plugins,", len(cat["android"]), "Android apps,", len(cat["launchers"]), "MPC launchers,", len(cat["controllers"]), "controller scripts")
