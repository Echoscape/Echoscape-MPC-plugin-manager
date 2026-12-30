#!/usr/bin/env python3
"""Lists the style skins (Cartoon, Sakura, Neon, Glitch, Street Stencil) in catalog.json.

usage: python3 tools/build_styles.py <clone of Echoscape/MPC---Skin-Collection>

The files live in that repo under styles/<id>/: <id>-<version>.zip ("Plugin Skins/..." PNGs only), tile.png and
shot1.jpg ... The list is styles/styles.json: [{id, plugin, style, folder, kind}]. They are not copied into this repo
because they would make the website too big. "download.url" is relative to this repo's raw address because the MPC's
own store only joins paths: raw.githubusercontent.com redirects ".." to the other repo, and the store follows
redirects. "downloadFull" is the plain address the website and the desktop app use.
Only the entries with a "style" are replaced; everything else in the catalog stays as it is."""
import glob, hashlib, json, os, re, sys, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = "MPC---Skin-Collection"
RAW = f"https://raw.githubusercontent.com/Echoscape/{REPO}/main/"
LOOK = {
    "Cartoon": "thick ink outlines and bright comic colours",
    "Sakura": "soft pinks and cherry blossom",
    "Neon": "glowing outlines on dark purple",
    "Glitch": "broken-screen colours, scan lines and pixel blocks",
    "Street Stencil": "spray paint and stencils on concrete",
}


def entry(src, e, old):
    d = os.path.join(src, "styles", e["id"])
    z = sorted(glob.glob(os.path.join(d, "*.zip")))[-1]
    data = open(z, "rb").read()
    names = [n for n in zipfile.ZipFile(z).namelist() if not n.endswith("/")]
    assert all(n.startswith("Plugin Skins/") and n.endswith(".png") for n in names), z
    info = {"size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "files": len(names)}
    rel = f"styles/{e['id']}/{os.path.basename(z)}"
    vendor, fmt, _ = e["folder"].split(" - ", 2)
    name, style = e["plugin"], e["style"]
    text = (f"{style} skin for {name}'s touch-screen pages: {LOOK[style]}. Unofficial fan skin, not yet tried on a real MPC. "
            "On an MPC with Plugin Store 1.1.2 or older, tap RESTORE before you change styles.")
    return {
        "id": e["id"], "type": "skin", "name": f"{name} · {style}", "instrument": name, "style": style, "kind": e["kind"],
        "vendor": vendor, "format": fmt, "version": re.search(r"-(\d+\.\d+\.\d+)\.zip$", z).group(1), "status": "available",
        "summary": text, "target": {"mode": "folder", "folder": e["folder"], "path": "Plugin Skins"},
        "download": {"url": f"../../{REPO}/main/{rel}", **info}, "downloadFull": {"url": RAW + rel, **info},
        "repo": f"Echoscape/{REPO}", "tags": ["skin", name.lower(), style.lower()], "price": "free", "tip": old.get("tip", ""),
        "tile": RAW + f"styles/{e['id']}/tile.png",
        "images": [RAW + f"styles/{e['id']}/{os.path.basename(s)}" for s in sorted(glob.glob(os.path.join(d, "shot*.jpg")))],
    }


def main():
    src, path = sys.argv[1], os.path.join(ROOT, "catalog.json")
    cat = json.load(open(path, encoding="utf-8"))
    keep = [s for s in cat["skins"] if not s.get("style")]
    order = list(LOOK)
    todo = sorted(json.load(open(os.path.join(src, "styles", "styles.json"))),
                  key=lambda e: (e["kind"] == "effect", e["plugin"].lower(), order.index(e["style"])))
    cat["skins"] = keep + [entry(src, e, keep[0]) for e in todo]
    with open(path, "w", encoding="utf-8") as f:
        json.dump(cat, f, indent=1, ensure_ascii=False)
        f.write("\n")
    print(len(keep), "reskins,", len(todo), "style skins")


if __name__ == "__main__":
    main()
