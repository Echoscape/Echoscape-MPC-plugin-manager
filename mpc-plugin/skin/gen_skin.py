#!/usr/bin/env python3
"""Draws the ECHOSCAPE Plugin Store touch screen and writes the MPC skin files.

usage: python3 skin/gen_skin.py <catalog.json> <plugins dir with <id>/tile.png> <out plugin folder>

Writes into <out>/Plugin Skins/: TUI.json, Q-Links.json and the PNG art, plus <out>/version.xml and
src/thumbs.h (the order of the thumbnail frames, shared with the C++ code).
Two pages: STORE (plugin cards with INSTALL buttons, a details panel, page buttons, status line) and
CONTACT (a QR code that opens an email to ECHOSCAPE).
Layout follows the MPC scripted-UI format (Akai MPC Plugin SDK, docs/ui-reference.md).
"""
import json, math, os, sys
import cairocffi as cairo
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CAT, TILES, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
SK = os.path.join(OUT, 'Plugin Skins'); os.makedirs(SK, exist_ok=True)
ASSETS = os.path.join(HERE, 'assets')

# ---- parameter indices (must match src/store.h) ----
R = 5
VX, VW, VP, VL = 288, 104, 108, 124  # the six view buttons in the header: left, width, pitch, width of the last (longest) one
pView, pPage, pPrev, pNext, pRefresh, pSelect = range(6)
pRowName0 = 6; pRowInfo0 = pRowName0 + R; pRowAct0 = pRowInfo0 + R; pRowState0 = pRowAct0 + R; pRowThumb0 = pRowState0 + R
pDetThumb = pRowThumb0 + R
pDetName, pDetMeta, pDetL1, pDetL2, pDetL3, pDetL4, pDetAct, pDetState, pDetRemove, pDetCanRemove = range(pDetThumb + 1, pDetThumb + 11)
pStatus, pMessage, pPageTxt, pOnline, pUpdTxt, pDetSelected = range(pDetCanRemove + 1, pDetCanRemove + 7)
NSTATES = 7

# ---- colours ----
def hexc(h): h = h.lstrip('#'); return tuple(int(h[i:i + 2], 16) / 255 for i in (0, 2, 4))
BG, PANEL, LINE = hexc('07070d'), hexc('11131f'), hexc('263056')
CY, BL, VI, MG, OK, OR, DOT = hexc('3ff2ff'), hexc('4f6bff'), hexc('8a5cff'), hexc('ff3fb4'), hexc('5cffb0'), hexc('ff9c3f'), hexc('f0a6c8')
INK, DIM = hexc('eef0ff'), hexc('9aa1c7')
argb = lambda h, a='ff': a + h.lstrip('#')

FONT_DIR = os.path.join(HERE, 'fonts')
def font(ctx, size, bold=True):
    ctx.select_font_face('Titillium Web', cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD if bold else cairo.FONT_WEIGHT_NORMAL)
    ctx.set_font_size(size)

def surface(w, h): s = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h); return s, cairo.Context(s)
def rr(c, x, y, w, h, r):
    c.new_sub_path(); c.arc(x + w - r, y + r, r, -math.pi / 2, 0); c.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    c.arc(x + r, y + h - r, r, math.pi / 2, math.pi); c.arc(x + r, y + r, r, math.pi, 1.5 * math.pi); c.close_path()
def text(c, s, x, y, w, h, size, col, bold=True, align='c', glitch=False):
    font(c, size, bold); xb, yb, tw, th, _, _ = c.text_extents(s)
    tx = x + (w - tw) / 2 - xb if align == 'c' else x - xb
    ty = y + h / 2 - th / 2 - yb
    if glitch:
        for dx, cc in ((-2, MG), (2, CY)): c.set_source_rgba(*cc, .65); c.move_to(tx + dx, ty); c.show_text(s)
    c.set_source_rgb(*col); c.move_to(tx, ty); c.show_text(s)
def save(s, name): s.write_to_png(os.path.join(SK, name)); return name

# ---------------------------------------------------------------------------------------------
# art
# ---------------------------------------------------------------------------------------------
def bg_page(name, footer=True):
    s, c = surface(1280, 628)
    c.set_source_rgb(*BG); c.paint()
    g = cairo.RadialGradient(1100, -80, 20, 1100, -80, 760); g.add_color_stop_rgba(0, *BL, .30); g.add_color_stop_rgba(1, *BL, 0); c.set_source(g); c.paint()
    g = cairo.RadialGradient(-60, 520, 20, -60, 520, 620); g.add_color_stop_rgba(0, *MG, .14); g.add_color_stop_rgba(1, *MG, 0); c.set_source(g); c.paint()
    for y in range(0, 628, 14):                      # pink dot matrix fading down
        a = max(0, .20 - y / 628 * .22)
        if a <= 0: break
        c.set_source_rgba(*DOT, a)
        for x in range(7, 1280, 14): c.arc(x, y + 7, 1.1, 0, 6.3); c.fill()
    c.set_source_rgba(*LINE, 1); c.rectangle(0, 66, 1280, 1); c.fill()   # header rule
    if footer: c.rectangle(0, 546, 1280, 1); c.fill()                     # footer rule
    # logo and title
    logo = cairo.ImageSurface.create_from_png(os.path.join(ASSETS, 'logo-128.png'))
    c.save(); c.translate(16, 8); c.scale(50 / logo.get_width(), 50 / logo.get_height()); c.set_source_surface(logo, 0, 0); c.paint(); c.restore()
    text(c, 'ECHOSCAPE', 78, 6, 0, 34, 27, INK, align='l', glitch=True)
    font(c, 12); c.set_source_rgb(*CY); c.move_to(80, 56); c.show_text('P L U G I N   S T O R E')
    return save(s, name)

def panel(w, h, name, outline=LINE, fill=PANEL, alpha=.82, r=14):
    s, c = surface(w, h); rr(c, 1, 1, w - 2, h - 2, r); c.set_source_rgba(*fill, alpha); c.fill_preserve()
    c.set_source_rgba(*outline, 1); c.set_line_width(1.5); c.stroke(); return save(s, name)

def row_highlight(w, h, name):
    s, c = surface(w, h); rr(c, 2, 2, w - 4, h - 4, 14)
    g = cairo.LinearGradient(0, 0, w, 0); g.add_color_stop_rgba(0, *CY, .14); g.add_color_stop_rgba(1, *VI, .05); c.set_source(g); c.fill_preserve()
    c.set_source_rgba(*CY, 1); c.set_line_width(2.5); c.stroke(); return save(s, name)

def plates(w, h, name):
    """film strip, one frame per button look: hidden, install, update, installed, working, soon, get"""
    s, c = surface(w, h * NSTATES)
    for k in range(NSTATES):
        c.save(); c.translate(0, k * h)
        if k == 1 or k == 6:
            g = cairo.LinearGradient(0, 0, w, 0)
            if k == 1: g.add_color_stop_rgb(0, *BL); g.add_color_stop_rgb(.55, *VI); g.add_color_stop_rgb(1, *MG)
            else: g.add_color_stop_rgb(0, *VI); g.add_color_stop_rgb(1, *BL)
            rr(c, 3, 3, w - 6, h - 6, 12); c.set_source(g); c.fill()
        elif k == 2:
            g = cairo.LinearGradient(0, 0, w, 0); g.add_color_stop_rgb(0, *OR); g.add_color_stop_rgb(1, *MG)
            rr(c, 3, 3, w - 6, h - 6, 12); c.set_source(g); c.fill()
        elif k == 3:
            rr(c, 3, 3, w - 6, h - 6, 12); c.set_source_rgba(*OK, .08); c.fill_preserve(); c.set_source_rgba(*OK, .7); c.set_line_width(2); c.stroke()
        elif k == 4:
            rr(c, 3, 3, w - 6, h - 6, 12); c.set_source_rgba(*CY, .12); c.fill_preserve(); c.set_source_rgba(*CY, .9); c.set_line_width(2); c.set_dash([8, 6]); c.stroke(); c.set_dash([])
        elif k == 5:
            rr(c, 3, 3, w - 6, h - 6, 12); c.set_source_rgba(1, 1, 1, .03); c.fill_preserve(); c.set_source_rgba(*LINE, 1); c.set_line_width(1.5); c.set_dash([5, 5]); c.stroke(); c.set_dash([])
        c.restore()
    return save(s, name)

def outline_btn(w, h, name, col):
    s, c = surface(w, h); rr(c, 3, 3, w - 6, h - 6, 12); c.set_source_rgba(*col, .08); c.fill_preserve()
    c.set_source_rgba(*col, .75); c.set_line_width(2); c.stroke(); return save(s, name)

def caption_btn(w, h, label, name, on, accent=CY, size=19):
    s, c = surface(w, h); rr(c, 3, 3, w - 6, h - 6, 12)
    if on: c.set_source_rgba(*BL, .35); c.fill_preserve(); c.set_source_rgba(*accent, 1); c.set_line_width(2); c.stroke()
    else: c.set_source_rgba(1, 1, 1, .03); c.fill_preserve(); c.set_source_rgba(*LINE, 1); c.set_line_width(1.5); c.stroke()
    text(c, label, 0, 0, w, h, size, INK if on else DIM); return save(s, name)

def arrow_btn(w, h, name, direction):
    s, c = surface(w, h); rr(c, 3, 3, w - 6, h - 6, 12); c.set_source_rgba(1, 1, 1, .04); c.fill_preserve(); c.set_source_rgba(*LINE, 1); c.set_line_width(1.5); c.stroke()
    c.set_source_rgb(*INK); c.set_line_width(4); c.set_line_cap(cairo.LINE_CAP_ROUND); c.set_line_join(cairo.LINE_JOIN_ROUND)
    cx, cy = w / 2, h / 2; d = 9 if direction > 0 else -9
    c.move_to(cx - d / 2 - 1, cy - 12); c.line_to(cx + d / 2, cy); c.line_to(cx - d / 2 - 1, cy + 12); c.stroke(); return save(s, name)

def led(name):
    s, c = surface(16, 32)
    for k, col in enumerate(((.39, .42, .56), OK)):
        c.arc(8, 8 + 16 * k, 5.5, 0, 6.3); c.set_source_rgb(*col); c.fill()
        if k: g = cairo.RadialGradient(8, 24, 1, 8, 24, 8); g.add_color_stop_rgba(0, *OK, .7); g.add_color_stop_rgba(1, *OK, 0); c.set_source(g); c.arc(8, 24, 8, 0, 6.3); c.fill()
    return save(s, name)

def transparent(name, w=8, h=8): s, _ = surface(w, h); return save(s, name)

TILE_PATHS = {}   # id -> tile file, filled from the catalog (plugins, skins, preset packs, controller scripts)

def thumbs(ids, w, h, name):
    """frame 0 blank, 1 generic ECHOSCAPE tile, then one frame per catalog plugin (cover-cropped tile)"""
    strip = Image.new('RGBA', (w, h * (len(ids) + 2)), (0, 0, 0, 0))
    gen = Image.open(os.path.join(ASSETS, 'generic-tile.png')).convert('RGBA')
    def fit(im):
        im = im.convert('RGBA'); r = max(w / im.width, h / im.height)
        im = im.resize((round(im.width * r), round(im.height * r)), Image.LANCZOS)
        x, y = (im.width - w) // 2, (im.height - h) // 2; return im.crop((x, y, x + w, y + h))
    strip.paste(fit(gen), (0, h))
    for k, pid in enumerate(ids):
        p = TILE_PATHS.get(pid) or os.path.join(TILES, pid, 'tile.png')
        strip.paste(fit(Image.open(p)) if os.path.exists(p) else fit(gen), (0, h * (k + 2)))
    # rounded corners
    mask = Image.new('L', (w * 4, h * 4), 0)
    from PIL import ImageDraw
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w * 4 - 1, h * 4 - 1), radius=40, fill=255); mask = mask.resize((w, h), Image.LANCZOS)
    for k in range(1, len(ids) + 2):
        fr = strip.crop((0, h * k, w, h * (k + 1))); fr.putalpha(Image.composite(fr.getchannel('A'), Image.new('L', (w, h), 0), mask)); strip.paste(fr, (0, h * k))
    strip.save(os.path.join(SK, name)); return name

def contact_art(name):
    s, c = surface(640, 470)
    font(c, 15); c.set_source_rgb(*CY); c.move_to(2, 22); c.show_text('CONTACT  ·  FEEDBACK  ·  BUGS  ·  IDEAS')
    text(c, 'Talk to ECHOSCAPE', 0, 34, 0, 64, 52, INK, align='l', glitch=True)
    font(c, 20, False); c.set_source_rgb(*DIM)
    for i, l in enumerate(['Found a bug, got an idea for a plugin, or want to', 'say what you think? Scan the code with your phone:', 'your email app opens with a message ready to fill in.']):
        c.move_to(2, 136 + i * 30); c.show_text(l)
    rr(c, 1, 236, 636, 74, 14); c.set_source_rgba(*PANEL, .9); c.fill_preserve(); c.set_source_rgba(*LINE, 1); c.set_line_width(1.5); c.stroke()
    text(c, 'ThumperMusic86@gmail.com', 22, 236, 0, 74, 36, INK, align='l', glitch=True)
    font(c, 18, True); c.set_source_rgb(*INK); c.move_to(2, 350); c.show_text('For a bug, please include:')
    font(c, 18, False); c.set_source_rgb(*DIM)
    for i, l in enumerate(['•  the plugin and its version (see INSTALLED)', '•  your MPC model and MPC OS version', '•  what happened, and how to make it happen again']):
        c.move_to(2, 382 + i * 28); c.show_text(l)
    return save(s, name)

def qr(name):
    im = Image.open(os.path.join(ASSETS, 'contact-qr.png')).convert('RGB').resize((452, 452), Image.NEAREST)
    card = Image.new('RGBA', (472, 472), (0, 0, 0, 0))
    from PIL import ImageDraw
    m = Image.new('L', (472 * 4, 472 * 4), 0); ImageDraw.Draw(m).rounded_rectangle((0, 0, 472 * 4 - 1, 472 * 4 - 1), radius=80, fill=255); m = m.resize((472, 472), Image.LANCZOS)
    white = Image.new('RGBA', (472, 472), (255, 255, 255, 255)); card.paste(white, (0, 0), m); card.paste(im, (10, 10))
    card.save(os.path.join(SK, name)); return name

# ---------------------------------------------------------------------------------------------
# TUI.json building blocks
# ---------------------------------------------------------------------------------------------
def bounds(x, y, w, h, focus='No', hide=None, show='Show'):
    b = {"version": 2 if hide else 1, "acceptsHWFocus": focus, "showWhenDataModelInvalid": show, "whenVisible": "Always", "boundsType": "Absolute", "bounds": f"{x} {y} {w} {h}"}
    if hide: b["additionalInvalidatingHandles"] = hide
    return b
def entry(name, typ, data, b, remap=None):
    return {"version": 2, "componentData": {"version": 1, "name": name, "type": typ, "data": data},
            "handle remapping": {"version": 1, "map": [{"key": k, "value": v} for k, v in (remap or {}).items()]}, "bounds": b}
def image(name, img, x, y, w, h, hide=None):
    return entry(name, "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": img}, bounds(x, y, w, h, hide=hide))
def strip(name, img, frames, param, x, y, w, h, hide=None):
    return entry(name, "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": img, "numFrames": frames, "handleName": f"Parameter {param}"}, bounds(x, y, w, h, hide=hide))
def label(name, param, x, y, w, h, size, col, style='Regular', fontname='Titillium Web', just='left verticallyCentred', case='Original', hide=None, kind='Value', fixed=None):
    d = {"version": 1, "textStyle": {"version": 1, "font": {"version": 1, "name": fontname, "style": style, "height": float(size)}, "colour": col, "justification": just, "case": case},
         "type": kind, "handleName": f"Parameter {param}"}
    if fixed is not None: d["text"] = fixed
    return entry(name, "Label", d, bounds(x, y, w, h, hide=hide))
def button(name, param, x, y, w, h, on, off, bid=1, n=1, hide=None, momentary=False):
    h_ = f"ResetOnGestureEnd/Parameter {param}" if momentary else f"Parameter {param}"
    return entry(name, "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": bid, "numButtonsInGroup": n, "handleName": h_, "gestureBehaviour": "Instant"},
                 bounds(x, y, w, h, focus='Yes', hide=hide))
def root(children, bg=None):
    return {"version": 2, "actions": [], "backgroundData": {"version": 1, "focussed": {"version": 1, "colour": "ff07070d", "image": ""}, "unfocussed": {"version": 1, "colour": "ff07070d", "image": ""}},
            "ignoreMousePresses": False, "disableCoarseDataWheel": False, "componentsData": children}

WHITE, MUTED, CYAN, PINK = 'ffeef0ff', 'ff9aa1c7', 'ff3ff2ff', 'ffff3fb4'
def visible_state(param): return [f"RangedEnabling/1/{NSTATES - 1}/{NSTATES}/Parameter {param}"]   # hide while "hidden" (0)

def main():
    cat = json.load(open(CAT))
    ids = [p['id'] for p in cat['plugins']]
    ids.append('plugin-store') if 'plugin-store' not in ids else None
    repo = os.path.dirname(os.path.abspath(CAT))
    # one thumbnail per device: a preset pack "presets-<x>" shows the skin thumbnail "skin-<x>" of the same
    # instrument (the plugin falls back to it, see store.h); only packs for instruments without a skin get a frame
    skin_ids = {p['id'] for p in cat.get('skins', [])}
    for p in cat.get('skins', []) + cat.get('presetPacks', []):
        if p['id'].startswith('presets-') and 'skin-' + p['id'][len('presets-'):] in skin_ids:
            continue
        if p.get('style'): continue   # style skins are many and hosted elsewhere: they use the generic thumbnail
        ids.append(p['id'])
        if p.get('tile'): TILE_PATHS[p['id']] = os.path.join(repo, p['tile'])
    for p in cat.get('controllers', []):
        ids.append(p['id']); TILE_PATHS[p['id']] = os.path.join(repo, p.get('tile', ''))
    # assets
    store_bg = bg_page('page_store.png'); contact_bg = bg_page('page_contact.png', footer=False)
    row_bg = panel(796, 84, 'row.png'); row_hi = row_highlight(796, 84, 'row_selected.png')
    det_bg = panel(436, 462, 'detail.png', outline=hexc('2c3a6e'))
    row_pl = plates(170, 50, 'plate_row.png'); det_pl = plates(250, 56, 'plate_detail.png')
    rm = outline_btn(150, 56, 'remove.png', hexc('ff5468'))
    hit = transparent('hit.png')
    views = []
    VIEWS = ['DISCOVER', 'INSTALLED', 'UPDATES', 'SKINS', 'PRESETS', 'CONTROLLERS']
    VS = 16
    for k, lab in enumerate(VIEWS):
        w = VL if k == len(VIEWS) - 1 else VW
        views.append((caption_btn(w, 46, lab, f'view{k}_on.png', True, size=VS), caption_btn(w, 46, lab, f'view{k}_off.png', False, size=VS)))
    prev = arrow_btn(64, 54, 'prev.png', -1); nxt = arrow_btn(64, 54, 'next.png', 1)
    refresh_on = caption_btn(150, 54, 'REFRESH', 'refresh.png', False)
    ledimg = led('led.png')
    row_th = thumbs(ids, 172, 70, 'thumbs_row.png'); det_th = thumbs(ids, 400, 163, 'thumbs_detail.png')
    nthumb = len(ids) + 2
    contact_txt = contact_art('contact_text.png'); qr_img = qr('qr.png')

    # ---- STORE page ----
    kids = [image('bg', store_bg, 0, 0, 1280, 628)]
    for k in range(len(VIEWS)):
        kids.append(button(f'view{k}', pView, VX + k * VP, 10, VL if k == len(VIEWS) - 1 else VW, 46, views[k][0], views[k][1], bid=k, n=len(VIEWS)))
    kids.append(label('updates badge', pUpdTxt, VX + 2 * VP + VW - 24, 8, 30, 24, 22, PINK, style='Bold', just='horizontallyCentred verticallyCentred'))
    kids.append(strip('online', ledimg, 2, pOnline, 966, 25, 16, 16))
    kids.append(label('status', pStatus, 988, 10, 284, 46, 22, MUTED, style='SemiBold'))
    # rows
    for r in range(R):
        x, y = 16, 76 + r * 93
        hide = visible_state(pRowState0 + r)
        kids.append(image(f'row{r} bg', row_bg, x, y, 796, 84, hide=hide))
        kids.append(entry(f'row{r} selected', "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": row_hi},
                          bounds(x, y, 796, 84, hide=[f"IndexedEnabling/{r}/{R}/Parameter {pDetSelected}"] + hide)))
        kids.append(strip(f'row{r} thumb', row_th, nthumb, pRowThumb0 + r, x + 8, y + 7, 172, 70, hide=hide))
        kids.append(label(f'row{r} name', pRowName0 + r, x + 196, y + 6, 420, 40, 27, WHITE, style='Bold', hide=hide))
        kids.append(label(f'row{r} info', pRowInfo0 + r, x + 196, y + 44, 410, 34, 22, MUTED, fontname='Roboto', hide=hide))
        kids.append(button(f'row{r} select', pSelect, x, y, 600, 84, hit, hit, bid=r, n=R, hide=hide))
        kids.append(strip(f'row{r} plate', row_pl, NSTATES, pRowState0 + r, x + 614, y + 17, 170, 50, hide=hide))
        kids.append(label(f'row{r} caption', pRowAct0 + r, x + 614, y + 17, 170, 50, 22, WHITE, style='Bold', just='horizontallyCentred verticallyCentred', case='Upper Case', hide=hide))
        kids.append(button(f'row{r} action', pRowAct0 + r, x + 606, y + 8, 186, 68, hit, hit, hide=hide, momentary=True))
    # details
    dx, dy = 828, 76
    kids.append(image('detail bg', det_bg, dx, dy, 436, 462))
    kids.append(strip('detail thumb', det_th, nthumb, pDetThumb, dx + 18, dy + 16, 400, 163))
    kids.append(label('detail name', pDetName, dx + 18, dy + 186, 400, 44, 32, WHITE, style='Bold'))
    kids.append(label('detail meta', pDetMeta, dx + 18, dy + 226, 400, 30, 22, CYAN, fontname='Roboto'))
    for i in range(4):
        kids.append(label(f'detail line {i + 1}', pDetL1 + i, dx + 18, dy + 258 + i * 31, 400, 31, 22, 'ffcfd3f3', fontname='Roboto'))
    dh = [f"RangedEnabling/1/{NSTATES - 1}/{NSTATES}/Parameter {pDetState}"]
    kids.append(strip('detail plate', det_pl, NSTATES, pDetState, dx + 16, dy + 392, 250, 56, hide=dh))
    kids.append(label('detail caption', pDetAct, dx + 16, dy + 392, 250, 56, 24, WHITE, style='Bold', just='horizontallyCentred verticallyCentred', case='Upper Case', hide=dh))
    kids.append(button('detail action', pDetAct, dx + 12, dy + 388, 258, 64, hit, hit, hide=dh, momentary=True))
    rh = [f"IndexedEnabling/1/2/Parameter {pDetCanRemove}"]
    kids.append(image('remove plate', rm, dx + 272, dy + 392, 150, 56, hide=rh))
    kids.append(label('remove caption', pDetRemove, dx + 272, dy + 392, 150, 56, 22, 'ffff5468', style='Bold', just='horizontallyCentred verticallyCentred', case='Upper Case', hide=rh))
    kids.append(button('remove', pDetRemove, dx + 268, dy + 388, 158, 64, hit, hit, hide=rh, momentary=True))
    # footer
    kids.append(button('prev', pPrev, 16, 560, 64, 54, prev, prev, momentary=True))
    kids.append(label('page', pPageTxt, 82, 560, 104, 54, 20, WHITE, style='SemiBold', just='horizontallyCentred verticallyCentred'))
    kids.append(button('next', pNext, 188, 560, 64, 54, nxt, nxt, momentary=True))
    kids.append(label('message', pMessage, 272, 554, 830, 66, 22, MUTED, fontname='Roboto'))
    kids.append(button('refresh', pRefresh, 1114, 560, 150, 54, refresh_on, refresh_on, momentary=True))

    # ---- CONTACT page ----
    ckids = [image('bg', contact_bg, 0, 0, 1280, 628), image('qr', qr_img, 60, 84, 472, 472), image('text', contact_txt, 590, 84, 640, 470)]

    tui = {"pageData": {"version": 1,
        "componentDefinitions": {"version": 2, "importFiles": [], "localComponentDefinitions": []},
        "info": {"version": 1, "type": "CompleteDescription"},
        "tabs": [
            {"version": 1, "tabName": "STORE", "fnKeyIndex": 0, "fnKeySubIndex": 0, "componentDefinition": root(kids), "qlinkBoundsData": []},
            {"version": 1, "tabName": "CONTACT", "fnKeyIndex": 1, "fnKeySubIndex": 0, "componentDefinition": root(ckids), "qlinkBoundsData": []},
        ]}}
    json.dump(tui, open(os.path.join(SK, 'TUI.json'), 'w'), indent=1)
    # Q-Links: top-left knob scrolls the cards, the next one turns pages, the third switches the view
    ql = {f"Q-Link {i}": -1 for i in range(1, 17)}; ql["Q-Link 13"] = pSelect; ql["Q-Link 14"] = pPage; ql["Q-Link 15"] = pView
    qlinks = {"version": 4, "info": {"version": 1, "type": "CompleteDescription"},
              "Screen Mode Q-Links": {"version": 4, "map": [{"Tab": 1, "SubTab": 1, "Bank Direction": "Column", "Q-Links": ql}]},
              "Program Mode Q-Links": ql}
    json.dump(qlinks, open(os.path.join(SK, 'Q-Links.json'), 'w'), indent=1)
    open(os.path.join(OUT, 'version.xml'), 'w').write('<?xml version="1.0" encoding="utf-8"?>\n<plugincontent version="1.0">\n    <version>1.1.0.0</version>\n    <uiversion>0.1.0.0</uiversion>\n</plugincontent>\n')
    # thumbs.h for the C++ side
    with open(os.environ.get('THUMBS_H') or os.path.join(ROOT, 'src', 'thumbs.h'), 'w') as f:
        f.write('// Generated by skin/gen_skin.py: the order of the thumbnail frames (frame = index + 2).\n#pragma once\n')
        f.write('static const char* const kThumbIds[] = {' + ', '.join(json.dumps(i) for i in ids) + '};\n')
        f.write(f'static const int kNumThumbs = {len(ids)};\n')
    print('skin:', len(kids), 'components on STORE,', nthumb, 'thumbnail frames')

if __name__ == '__main__':
    main()
