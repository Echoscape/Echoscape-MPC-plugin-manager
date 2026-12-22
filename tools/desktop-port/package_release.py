#!/usr/bin/env python3
"""Make GitHub-ready zips per plugin: MPC Gen1 (32-bit), MPC Gen2 (64-bit), Windows VST3, Windows CLAP.
   package_release.py <store repo> <windows build dir> <plugsrc> <out dir>"""
import json, os, sys, zipfile, glob
store, wbuild, plugsrc, out = sys.argv[1:5]
os.makedirs(out, exist_ok=True)
ports = {p["slug"]: p for p in json.load(open(os.path.join(os.path.dirname(__file__), "plugins.json")))["plugins"]}
catalog = json.load(open(os.path.join(store, "catalog.json")))
EXTRAS = {"constellation": ["constellation-mpc-vst/tools/organize_one_shots.py", "constellation-mpc-vst/tools/Organize One Shots.bat"]}
GEN = {"Gen1": ("file32", "arm32", "MPC X, MPC Live, MPC Live II, MPC One, MPC Key 61, MPC Key 37, Force (32-bit models)"),
       "Gen2": ("file64", "arm64", "MPC Live 3, MPC One gen2, MPC X SE, MPC Key 37 gen2 and other 64-bit models")}
def zw(z, name, data): 
    i = zipfile.ZipInfo(name, (2026, 12, 21, 0, 0, 0)); i.external_attr = 0o644 << 16
    i.compress_type = zipfile.ZIP_STORED if name.lower().endswith(".png") else zipfile.ZIP_DEFLATED
    z.writestr(i, data)
made = []
for p in catalog["plugins"]:
    if p.get("status", "available") != "available" or not p.get("download"): continue
    pid, ver, name = p["id"], p["version"], p["name"]
    tag = name.replace(" ", "-")
    src = os.path.join(store, "plugins", pid, f"{pid}-{ver}-mpc.zip")
    with zipfile.ZipFile(src) as zin:
        meta_name = next(n for n in zin.namelist() if n.endswith("/plugin.json") and n.count("/") == 1)
        top = meta_name.split("/")[0]; meta = json.loads(zin.read(meta_name))
        for gen, (keep, arch, models) in GEN.items():
            drop = "file64" if keep == "file32" else "file32"
            dropped = meta.get(drop)
            m = {k: v for k, v in meta.items() if k != drop}
            dst = os.path.join(out, f"{tag}-{ver}-MPC-{gen}.zip")
            with zipfile.ZipFile(dst, "w") as z:
                for n in zin.namelist():
                    if n.endswith("/"): continue
                    if n == meta_name: zw(z, n, json.dumps(m, indent=2) + "\n"); continue
                    if dropped and n == f"{top}/{dropped}": continue
                    if "/VST/" in n and (n.endswith(".dll") or n.endswith(".vst") or "macos" in n.lower() or "windows" in n.lower()): continue
                    zw(z, n, zin.read(n))
                zw(z, "INSTALL.txt", f"{name} {ver} for MPC standalone {gen} ({arch}).\nFor: {models}.\n\n"
                   f"Copy the folder \"{top}\" into the Plugins folder on your MPC's drive (or use the ECHOSCAPE Plugin Store),\nthen restart the MPC.\n"
                   f"Not sure which model you have? The combined build in the Plugin Store works on every MPC.\n")
            made.append(dst)
    if pid not in ports: continue
    b = os.path.join(wbuild, pid, "out")
    pname = ports[pid]["name"]
    extras = [(os.path.basename(e), open(os.path.join(plugsrc, e), "rb").read()) for e in EXTRAS.get(pid, []) if os.path.exists(os.path.join(plugsrc, e))]
    for fmt in ("VST3", "CLAP"):
        dst = os.path.join(out, f"{tag}-{ver}-Windows-{fmt}.zip")
        with zipfile.ZipFile(dst, "w") as z:
            if fmt == "VST3":
                root = os.path.join(b, "VST3")
                for d, _, fs in os.walk(root):
                    for f in fs:
                        full = os.path.join(d, f); zw(z, os.path.relpath(full, root).replace(os.sep, "/"), open(full, "rb").read())
                where = r"C:\Program Files\Common Files\VST3"
                what = f"the \"{pname}.vst3\" folder"
            else:
                zw(z, f"{pname}.clap", open(os.path.join(b, "CLAP", f"{pname}.clap"), "rb").read())
                where = r"C:\Program Files\Common Files\CLAP"
                what = f"\"{pname}.clap\""
            for n, d in extras: zw(z, n, d)
            zw(z, "INSTALL.txt", f"{name} {ver} for Windows (64-bit), {fmt}.\n\nCopy {what} into {where}, then rescan plugins in your DAW.\n"
               "This desktop version shows your DAW's standard parameter controls (no custom screen).\n")
        made.append(dst)
for f in made: print(f"{os.path.getsize(f)//1024:>7} KB  {os.path.basename(f)}")
print(len(made), "zips")
