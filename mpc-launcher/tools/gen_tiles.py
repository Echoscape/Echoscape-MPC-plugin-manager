#!/usr/bin/env python3
"""The launcher's two 70x70 tiles. usage: gen_tiles.py <logo png> <font ttf> <out dir>"""
import sys
from PIL import Image, ImageDraw, ImageFont
logo, ttf, out = sys.argv[1:4]
L = Image.open(logo).convert('RGBA')
idle = Image.new('RGBA', (70, 70)); s = L.resize((66, 66), Image.LANCZOS); idle.paste(s, (2, 2), s); idle.save(f'{out}/idle.png')
k = 4; a = Image.new('RGBA', (70 * k, 70 * k)); d = ImageDraw.Draw(a)
d.rounded_rectangle((3 * k, 3 * k, 67 * k, 67 * k), 14 * k, fill=(255, 156, 63, 255))
d.text((35 * k, 23 * k), 'SAVE', font=ImageFont.truetype(ttf, 23 * k), fill=(20, 10, 0, 255), anchor='mm'); d.text((35 * k, 47 * k), 'FIRST', font=ImageFont.truetype(ttf, 21 * k), fill=(20, 10, 0, 255), anchor='mm')
a.resize((70, 70), Image.LANCZOS).save(f'{out}/armed.png')
