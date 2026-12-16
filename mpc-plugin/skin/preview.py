#!/usr/bin/env python3
"""Renders a TUI.json page the way the MPC lays it out, using a snapshot of the plugin's parameters
(test/store_host writes them), so the touch screen can be checked without hardware.
usage: preview.py <Plugin Skins dir> <snapshot.json> <tab index> <out.png>"""
import json, sys, os, re
import cairocffi as cairo
from PIL import Image
skins, snap, tab, outp = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
tui = json.load(open(os.path.join(skins, 'TUI.json')))
P = {p['i']: p for p in json.load(open(snap))['params']} if os.path.exists(snap) else {}
def norm(i): return P.get(i, {}).get('norm', 0.0)
def steps_val(i, n): return min(n - 1, int(round(norm(i) * (n - 1))))
def valid(h):
    m = re.match(r'IndexedEnabling/(\d+)/(\d+)/Parameter (\d+)', h)
    if m: return steps_val(int(m[3]), int(m[2])) == int(m[1])
    m = re.match(r'RangedEnabling/(\d+)/(\d+)/(\d+)/Parameter (\d+)', h)
    if m: v = steps_val(int(m[4]), int(m[3])); return int(m[1]) <= v <= int(m[2])
    return True
def param(h): m = re.search(r'Parameter (\d+)', h); return int(m[1]) if m else None
S = cairo.ImageSurface(cairo.FORMAT_ARGB32, 1280, 800); c = cairo.Context(S)
c.set_source_rgb(.02, .02, .03); c.paint()
c.save(); c.translate(0, 110)
def img(path): return cairo.ImageSurface.create_from_png(os.path.join(skins, path))
for e in tui['pageData']['tabs'][tab]['componentDefinition']['componentsData']:
    b = e['bounds']; x, y, w, h = [float(v) for v in b['bounds'].split()]
    if not all(valid(hh) for hh in b.get('additionalInvalidatingHandles', [])): continue
    t = e['componentData']['type']; d = e['componentData']['data']
    c.save(); c.rectangle(x, y, w, h); c.clip()
    if t == 'Image' and d.get('image'):
        im = img(d['image'])
        if d.get('imageType') == 'FilmStrip':
            n = d['numFrames']; fh = im.get_height() / n; k = steps_val(param(d['handleName']), n)
            c.translate(x, y); c.scale(w / im.get_width(), h / fh); c.set_source_surface(im, 0, -k * fh); c.paint()
        else: c.set_source_surface(im, x, y); c.paint()
    elif t == 'Button':
        k = param(d['handleName']); n = max(2, d['numButtonsInGroup'])
        on = steps_val(k, n) == d['buttonId'] if k is not None else False
        im = img(d['onImage'] if on else d['offImage']); c.set_source_surface(im, x + (w - im.get_width()) / 2, y + (h - im.get_height()) / 2); c.paint()
    elif t == 'Label':
        k = param(d['handleName']); txt = d.get('text', '') if d['type'] == 'Text' else P.get(k, {}).get('text', '') if d['type'] == 'Value' else P.get(k, {}).get('name', '')
        st = d['textStyle']; f = st['font']; col = st['colour']
        if st['case'] == 'Upper Case': txt = txt.upper()
        fam = 'Roboto' if f['name'] == 'Roboto' else 'Titillium Web'
        c.select_font_face(fam, 0, 1 if f['style'] in ('Bold', 'SemiBold') else 0); c.set_font_size(f['height'] * 0.86)
        xb, yb, tw, th, _, _ = c.text_extents(txt); fe = c.font_extents()
        tx = x + (w - tw) / 2 - xb if 'horizontallyCentred' in st['justification'] else x
        ty = y + h / 2 + (fe[0] - fe[1]) / 2
        a = int(col[0:2], 16) / 255; r, g, bb = (int(col[i:i + 2], 16) / 255 for i in (2, 4, 6))
        c.set_source_rgba(r, g, bb, a); c.move_to(tx, ty); c.show_text(txt)
    c.restore()
c.restore()
# function keys
tabs = [t_['tabName'] for t_ in tui['pageData']['tabs']]
c.set_source_rgb(.08, .08, .1); c.rectangle(0, 738, 1280, 62); c.fill()
for i, n in enumerate(tabs):
    c.set_source_rgb(.85, .2, .3) if i == tab else c.set_source_rgb(.3, .3, .34); c.rectangle(8 + i * 212, 746, 200, 46); c.fill()
    c.set_source_rgb(1, 1, 1); c.select_font_face('Titillium Web', 0, 1); c.set_font_size(20); xb, yb, tw, th, _, _ = c.text_extents(n); c.move_to(8 + i * 212 + 100 - tw / 2, 776); c.show_text(n)
c.set_source_rgb(.08, .08, .1); c.rectangle(0, 0, 1280, 110); c.fill()
c.set_source_rgb(.6, .6, .65); c.select_font_face('Titillium Web', 0, 1); c.set_font_size(22); c.move_to(24, 66); c.show_text('MPC  ·  PLUGIN  ·  ECHOSCAPE Plugin Store   (preview of the touch screen)')
S.write_to_png(outp); print(outp)
