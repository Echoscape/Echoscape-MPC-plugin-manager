#!/usr/bin/env python3
"""Fills in "mpcSample" in catalog.json: which plugins run on Akai's MPC Sample, and what its three knobs do.

usage: python3 tools/build_mpc_sample.py        (reads the published zips in plugins/<id>/, no plugin repos needed)

The MPC Sample (firmware 1.4 or later) loads effects only, 64-bit, as Knob FX. It has no plugin screen: the user reaches
six parameters, three on the knobs and three with SHIFT, named by "knobs" and "shiftKnobs" in plugin.json
(MPC Plugin SDK, docs/knob-fx.md). An effect gets:
  {"ready": true,  "knobs": [...], "shiftKnobs": [...]}   labels in knob order, null for an unassigned knob
  {"ready": false, "params": [...]}                       no usable mapping; the parameters the knobs do reach, when known
Layouts for effects released without one are in tools/knobs.json: apply_layout() adds them to the plugin.json, and this
script repacks the published zip. tools/build_catalog.py calls apply_layout() and info() for every plugin, so a full build
keeps all of this up to date too.
"""
import hashlib, json, os, re, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# effects that need a touch screen or Wi-Fi, which the MPC Sample does not have
NOT_FOR_SAMPLE = {"plugin-store"}
# what the SDK's effect template ships with; left in a plugin with other parameters, the labels are wrong
TEMPLATE = [(0, "Gain"), (1, "Tone"), (2, "Mix")]


def param_names(pid):
    path = os.path.join(HERE, "params", f"{pid}.json")
    if not os.path.exists(path):
        return []
    return [p["name"] for p in json.load(open(path, encoding="utf-8"))]


def info(pid, manifest, builds):
    """The catalog's "mpcSample" value for a plugin, or None if the MPC Sample can't use it."""
    if pid in NOT_FOR_SAMPLE or manifest.get("kind") != "effect" or "mpc-arm64" not in builds:
        return None
    names = param_names(pid)
    knobs, shift = (manifest.get(k) or [] for k in ("knobs", "shiftKnobs"))
    pairs = [(k.get("parameter"), k.get("label")) for k in knobs]
    leftover = pairs == TEMPLATE and names[:3] != [label for _, label in TEMPLATE]
    if (knobs or shift) and not leftover:
        def labels(row):
            return [k.get("label") or f"Param {k['parameter'] + 1}" if isinstance(k.get("parameter"), int) else None for k in row[:3]]
        return {"ready": True, "knobs": labels(knobs), "shiftKnobs": labels(shift)}
    out = {"ready": False}
    if names:
        out["params"] = names[:3 if leftover else 6]   # the template assigns three knobs, none with SHIFT
    return out


def apply_layout(pid, manifest, files):
    """Adds the plugin's layout from tools/knobs.json to its plugin.json. Changes files ({relative path: bytes}) and returns
    the manifest to use. Only the version the layout was checked against gets it: the numbers can differ in another one."""
    layout = json.load(open(os.path.join(HERE, "knobs.json"), encoding="utf-8"))["plugins"].get(pid)
    if not layout or manifest.get("version") == layout["to"]:
        return manifest
    if manifest.get("version") != layout["from"]:
        print(f"  note: {pid} {manifest.get('version')}: the MPC Sample knobs in tools/knobs.json are for "
              f"{layout['from']}, not added")
        return manifest
    manifest = {**manifest, "version": layout["to"], "shortName": layout["shortName"]}
    for row in ("knobs", "shiftKnobs"):
        manifest[row] = [{"parameter": n, "label": label} for n, label in layout[row]]
        if not manifest[row]:
            del manifest[row]
    files["plugin.json"] = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode()
    if "version.xml" in files:
        files["version.xml"] = re.sub(rb"<version>[^<]*</version>", b"<version>%s.0</version>" % layout["to"].encode(),
                                      files["version.xml"], count=1)
    return manifest


def repack(p):
    """Adds the layout to the published zip of catalog entry p, as a new version."""
    old = os.path.join(ROOT, p["download"]["url"])
    prefix = p["folder"] + "/"
    with zipfile.ZipFile(old) as z:
        infos = [i for i in z.infolist() if not i.is_dir()]
        files = {i.filename[len(prefix):]: z.read(i) for i in infos}
    before = json.loads(files["plugin.json"].decode("utf-8-sig"))
    manifest = apply_layout(p["id"], before, files)
    if manifest is before:
        return
    if "downloadFull" in p:
        raise SystemExit(f"{p['id']}: has a second zip with the desktop builds, rebuild it with build_catalog.py")
    url = f"plugins/{p['id']}/{p['id']}-{manifest['version']}-mpc.zip"
    with zipfile.ZipFile(os.path.join(ROOT, url), "w", zipfile.ZIP_DEFLATED, compresslevel=9) as w:
        for i in infos:
            n = zipfile.ZipInfo(i.filename, date_time=i.date_time)
            n.compress_type, n.external_attr = zipfile.ZIP_DEFLATED, i.external_attr
            w.writestr(n, files[i.filename[len(prefix):]])
    os.remove(old)
    data = open(os.path.join(ROOT, url), "rb").read()
    p["version"] = manifest["version"]
    p["download"].update(url=url, size=len(data), sha256=hashlib.sha256(data).hexdigest())


def main():
    path = os.path.join(ROOT, "catalog.json")
    cat = json.load(open(path, encoding="utf-8"))
    ready, bare = [], []
    for p in cat["plugins"]:
        p.pop("mpcSample", None)
        if p.get("status") != "available":
            continue
        repack(p)
        with zipfile.ZipFile(os.path.join(ROOT, p["download"]["url"])) as z:
            manifest = json.loads(z.read(p["folder"] + "/plugin.json").decode("utf-8-sig"))
        s = info(p["id"], manifest, p["builds"])
        if s:
            p["mpcSample"] = s
            (ready if s["ready"] else bare).append(p["id"])
    with open(path, "w", encoding="utf-8") as f:
        f.write(json.dumps(cat, indent=1, ensure_ascii=False) + "\n")
    print(f"MPC Sample: {len(ready)} effects with named knobs, {len(bare)} without:", ", ".join(bare))


if __name__ == "__main__":
    main()
