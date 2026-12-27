#!/usr/bin/env python3
"""Draws a plugin's touch-screen pages from its skin (Plugin Skins/TUI.json and its images), for plugins whose repo
has no screenshots. With the plugin's parameters (tools/params/<id>.json: name, label, display and default of each) the
controls show their real names and values; without them, controls rest at a neutral value and those texts stay empty.

usage: python3 tools/skin_preview.py <plugin zip> <output folder>
"""
import io, json, os, sys, zipfile
from PIL import Image, ImageDraw, ImageFont

W, H = 1280, 628
FONTS = "/usr/share/fonts/truetype/google-fonts/TitilliumWeb-%s.ttf"
FALLBACK = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"


def colour(s):
    """AARRGGBB hex text (leading zeros may be left out) to RGBA."""
    v = int(s or "0", 16)
    return (v >> 16 & 255, v >> 8 & 255, v & 255, v >> 24 & 255)


def font(style):
    name = style.get("style", "Regular")
    path = FONTS % {"Bold": "Bold", "SemiBold": "SemiBold"}.get(name, "Regular")
    return ImageFont.truetype(path if os.path.exists(path) else FALLBACK, max(6, round(style.get("height", 16) * 0.8)))


class Skin:
    def __init__(self, files, params=None):
        """files: {path below Plugin Skins: bytes}; params: [{name, label, display, default}] in parameter order"""
        self.files, self.images, self.params = files, {}, params or []
        page = json.loads(files["TUI.json"])["pageData"]
        self.tabs = page.get("tabs", [])
        self.defs = {d["key"]: d["value"] for d in page["componentDefinitions"].get("localComponentDefinitions", [])}

    def image(self, name):
        if name not in self.images:
            data = self.files.get(name or "")
            self.images[name] = Image.open(io.BytesIO(data)).convert("RGBA") if data else None
        return self.images[name]

    def paste(self, im, src, x, y, w, h):
        if src is None or w <= 0 or h <= 0:
            return
        if src.size != (w, h):
            src = src.resize((w, h), Image.LANCZOS)
        layer = Image.new("RGBA", im.size)
        layer.paste(src, (x, y))
        im.alpha_composite(layer)

    def frame(self, name, count, value):
        src = self.image(name)
        if src is None:
            return None
        h = src.height // max(1, count)
        k = round(value * (count - 1))
        return src.crop((0, k * h, src.width, (k + 1) * h))

    def text(self, im, style, txt, x, y, w, h):
        if style.get("case") == "Upper Case":
            txt = txt.upper()
        f, just = font(style["font"]), style.get("justification", "")
        d = ImageDraw.Draw(im)
        while f.size > 7 and d.textlength(txt, font=f) > w:
            f = ImageFont.truetype(f.path, f.size - 1)
        tw = d.textlength(txt, font=f)
        tx = x + (w - tw) / 2 if "horizontallyCentred" in just else x + w - tw if "right" in just else x
        d.text((tx, y + h / 2), txt, font=f, fill=colour(style["colour"]), anchor="lm")

    def param(self, data, handles):
        """The parameter a control is bound to, or None."""
        name = data.get("handleName", "Data")
        name = handles.get(name, name)
        index = name[len("Parameter "):] if name.startswith("Parameter ") else ""
        return self.params[int(index)] if index.isdigit() and int(index) < len(self.params) else None

    def draw(self, im, comp, ox, oy, depth=0, handles=None):
        if depth > 8:
            return
        bounds = comp.get("bounds", {})
        if bounds.get("boundsType", "Absolute") != "Absolute" or bounds.get("whenVisible", "Always") != "Always":
            return
        x, y, w, h = (round(float(v)) for v in bounds["bounds"].split())
        x, y = x + ox, y + oy
        kind, data = comp["componentData"]["type"], comp["componentData"].get("data", {})
        handles = dict(handles or {})
        handles.update({e["key"]: handles.get(e["value"], e["value"]) for e in comp.get("handle remapping", {}).get("map", [])})
        param = self.param(data, handles)
        if kind in self.defs:
            for c in self.defs[kind].get("componentsData", []):
                self.draw(im, c, x, y, depth + 1, handles)
        elif kind == "Image":
            if data.get("imageType") == "FilmStrip":
                self.paste(im, self.frame(data["image"], data.get("numFrames", 1), 0), x, y, w, h)
            else:
                self.paste(im, self.image(data.get("image")), x, y, w, h)
        elif kind == "Label" and data.get("type") == "Text":
            self.text(im, data["textStyle"], data.get("text", ""), x, y, w, h)
        elif kind == "Label" and param and data.get("type") in ("Name", "Value"):
            value = param["display"] + (" " + param["label"] if param["label"] and param["label"] not in param["display"] else "")
            self.text(im, data["textStyle"], param["name"] if data["type"] == "Name" else value, x, y, w, h)
        elif kind == "Button":
            count = data.get("numButtonsInGroup", 1)
            on = count > 1 and data.get("buttonId") == 0
            if param:
                on = round(param["default"] * (count - 1)) == data.get("buttonId", 0) if count > 1 else param["default"] >= 0.5
            self.paste(im, self.image(data.get("onImage" if on else "offImage")), x, y, w, h)
        elif kind == "Indicator":
            self.paste(im, self.image(data.get("offImage")), x, y, w, h)
        elif kind == "Knob" and data.get("knobType") == "FilmStrip":
            self.paste(im, self.frame(data["filmStrip"], data.get("numFrames", 1), param["default"] if param else 0.5), x, y, w, h)
        elif kind == "Knob" and data.get("knobType") == "RotatingImage":
            self.paste(im, self.image(data.get("backgroundImage")), x, y, w, h)
            self.paste(im, self.image(data.get("foregroundImage")), x, y, w, h)
        elif kind == "HaloDisplay":
            a, b = (data.get(k, d) * 180 - 90 for k, d in (("arcMin", -0.75), ("arcMax", 0.75)))
            ImageDraw.Draw(im).arc((x, y, x + w, y + h), a, (a + b) / 2, colour(data["lineColour"]), round(data.get("lineWidth", 4)))
        elif kind == "Slider" and data.get("sliderType") == "ColourBar":
            d = ImageDraw.Draw(im)
            d.rectangle((x, y, x + w, y + h), colour(data["backgroundColour"]), colour(data["outlineColour"]))
            if data.get("direction") == "Vertical":
                d.rectangle((x + 1, y + h // 2, x + w - 1, y + h - 1), colour(data["valueColour"]))
            else:
                d.rectangle((x + 1, y + 1, x + w // 2, y + h - 1), colour(data["valueColour"]))
        elif kind == "Slider" and data.get("thumbImage"):
            t = self.image(data["thumbImage"])
            if t:
                self.paste(im, t, x + (w - t.width) // 2, y + (h - t.height) // 2, t.width, t.height)
        elif kind == "XYPad":
            t = self.image(data.get("image"))
            if t:
                self.paste(im, t, x + (w - t.width) // 2, y + (h - t.height) // 2, t.width, t.height)

    def page(self, tab):
        body = tab["componentDefinition"]
        back = body.get("backgroundData", {}).get("unfocussed", {})
        im = Image.new("RGBA", (W, H), colour(back.get("colour"))[:3] + (255,))
        if back.get("image"):
            self.paste(im, self.image(back["image"]), 0, 0, W, H)
        for c in body.get("componentsData", []):
            self.draw(im, c, 0, 0)
        return im.convert("RGB")


def pages(files, limit=4, pick=None, params=None):
    """[(tab name, picture)] of the first pages with a different look, or of the tabs named in pick."""
    skin, out, seen = Skin(files, params), [], set()
    tabs = skin.tabs
    if pick:
        tabs = [t for p in pick for t in tabs if t.get("tabName", "").upper() == p.upper()]
    for t in tabs:
        if t.get("tabName") in seen:
            continue
        seen.add(t.get("tabName"))
        out.append((t.get("tabName", ""), skin.page(t)))
        if len(out) == limit:
            break
    return out


if __name__ == "__main__":
    zf = zipfile.ZipFile(sys.argv[1])
    skin_files = {n.split("Plugin Skins/", 1)[1]: zf.read(n) for n in zf.namelist() if "Plugin Skins/" in n and not n.endswith("/")}
    for i, (tab, im) in enumerate(pages(skin_files, 99)):
        im.save(os.path.join(sys.argv[2], f"{i + 1:02d}-{tab.replace('/', '_')}.png"))
