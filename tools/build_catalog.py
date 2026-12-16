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
Entries without a zip are listed as "coming-soon".
Store fields (price, buy link) come from tools/store.json and are merged in.
"""
import datetime, glob, hashlib, io, json, os, re, sys, zipfile
from PIL import Image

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
        for f in glob.glob(os.path.join(dest, "*")):
            os.remove(f)
        entry = {"id": pid, "repo": e["repo"], "tags": e.get("tags", [])}
        manifest = {}
        zip_path = None
        if e.get("zip"):
            hits = sorted(glob.glob(os.path.join(repo_dir, e["zip"])))
            zip_path = hits[-1] if hits else None
        tile_bytes = None
        if zip_path:
            zf = zipfile.ZipFile(zip_path)
            folder = plugin_folder_in_zip(zf)
            manifest = json.loads(zf.read(folder + "plugin.json"))
            folder_name = folder.rstrip("/").split("/")[-1]
            names = [n for n in zf.namelist() if n.startswith(folder) and not n.endswith("/")]
            version = manifest.get("version", "1.0.0")
            out_zip = os.path.join(dest, f"{pid}-{version}-mpc.zip")
            with zipfile.ZipFile(out_zip, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as w:
                for n in names:
                    info = zipfile.ZipInfo(folder_name + "/" + n[len(folder):], date_time=(2026, 12, 16, 0, 0, 0))
                    info.compress_type = zipfile.ZIP_DEFLATED
                    info.external_attr = 0o644 << 16
                    w.writestr(info, zf.read(n))
            data = open(out_zip, "rb").read()
            rel = [n[len(folder):] for n in names]
            builds = []
            if manifest.get("file32") in rel: builds.append("mpc-arm32")
            if manifest.get("file64") in rel: builds.append("mpc-arm64")
            if any(r.startswith((manifest.get("macOS-arm64") or "\0") + "/") for r in rel): builds.append("mac-arm64")
            if any(r.startswith((manifest.get("macOS-intel64") or "\0") + "/") for r in rel): builds.append("mac-intel64")
            if manifest.get("windows-intel64") in rel: builds.append("windows-x64")
            user_data = [d for d in ("Content",) if any(r.startswith(d + "/") for r in rel)]
            entry.update({
                "status": "available", "folder": folder_name,
                "download": {"url": f"plugins/{pid}/{os.path.basename(out_zip)}", "size": len(data),
                             "sha256": hashlib.sha256(data).hexdigest(), "files": len(names)},
                "builds": builds, "userData": user_data,
            })
            bi = folder + "Plugin Skins/browser_images/soundsmode.png"
            if bi in zf.namelist():
                tile_bytes = zf.read(bi)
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
        # tile: the plugin's own Sounds-mode tile, else a repo tile
        tile_dst = os.path.join(dest, "tile.png")
        if tile_bytes:
            open(tile_dst, "wb").write(tile_bytes)
        else:
            t = first([e["tile"]] if e.get("tile") else [], repo_dir)
            if t:
                Image.open(t).convert("RGBA").save(tile_dst)
        shots_for_tile = [f for g in e.get("images", []) for f in sorted(glob.glob(os.path.join(repo_dir, g)))]
        if not os.path.exists(tile_dst) and shots_for_tile:
            make_tile(shots_for_tile[0], name, tile_dst)
        if os.path.exists(tile_dst):
            entry["tile"] = f"plugins/{pid}/tile.png"
        shots = []
        for g in e.get("images", []):
            for f in sorted(glob.glob(os.path.join(repo_dir, g))):
                if os.path.basename(f).startswith("tile") or f in shots:
                    continue
                shots.append(f)
        entry["images"] = []
        for i, f in enumerate(shots[:6]):
            dst = os.path.join(dest, f"shot{i + 1}.jpg")
            save_jpeg(f, dst)
            entry["images"].append(f"plugins/{pid}/shot{i + 1}.jpg")
        entry.update(store.get("defaults", {}))
        entry.update(store.get("plugins", {}).get(pid, {}))
        out.append(entry)
        print(f"{pid:14s} {entry['status']:12s} v{entry['version']:6s} {len(entry['images'])} shots "
              f"{entry.get('download', {}).get('size', 0) / 1e6:5.1f} MB {entry.get('builds', '')}")
    cat = {
        "schema": 1, "store": store.get("store", {}),
        "updated": datetime.date.today().isoformat(),
        "plugins": out,
    }
    json.dump(cat, open(os.path.join(ROOT, "catalog.json"), "w"), indent=1)
    print("catalog.json:", len(out), "plugins")
    import make_issue_forms
    make_issue_forms.main()


if __name__ == "__main__":
    main()
