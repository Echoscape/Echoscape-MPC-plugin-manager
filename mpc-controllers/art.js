// Draws the store pictures of the controllers: node art.js (needs playwright). Our own simplified drawings.
const { chromium } = require('playwright');
const path = require('path');
const W = 1100, H = 720, C = { cy: '#3ff2ff', mg: '#ff3fb4', ok: '#5cffb0', warn: '#ffcf4a', bl: '#4f6bff', dim: '#9aa0c0' };
const rect = (x, y, w, h, c, o = {}) => `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${o.r ?? 5}" fill="${c}" fill-opacity="${o.f ?? .22}" stroke="${c}" stroke-width="${o.s ?? 2}"/>`;
const text = (x, y, t, c = '#fff', s = 17, a = 'middle') => `<text x="${x}" y="${y}" fill="${c}" font-size="${s}" text-anchor="${a}">${t}</text>`;
const knob = (x, y, r, c, a = 40) => `<circle cx="${x}" cy="${y}" r="${r}" fill="${c}" fill-opacity=".2" stroke="${c}" stroke-width="2"/><line x1="${x}" y1="${y}" x2="${x + r * Math.sin(a * Math.PI / 180)}" y2="${y - r * Math.cos(a * Math.PI / 180)}" stroke="#fff" stroke-width="2.5"/>`;
const fader = (x, y, h, c, p) => `<line x1="${x}" y1="${y}" x2="${x}" y2="${y + h}" stroke="${c}" stroke-opacity=".5" stroke-width="4"/>` + rect(x - 12, y + h * (1 - p) - 8, 24, 16, c, { f: .85, r: 4 });
const body = (x, y, w, h) => `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="18" fill="#10111d" stroke="#3a3f63" stroke-width="2"/>`;
const levels = [.7, .55, .8, .45, .62, .35, .75, .5, .85, .6, .4];
const keys = (x, y, w, h, whites) => {
  const k = w / whites; let s = '';
  for (let i = 0; i < whites; i++) s += `<rect x="${x + i * k + 1}" y="${y}" width="${k - 2}" height="${h}" rx="3" fill="#dfe3f5"/>`;
  for (let i = 0; i < whites - 1; i++) if (![2, 6].includes(i % 7)) s += `<rect x="${x + (i + 1) * k - k * .3}" y="${y}" width="${k * .6}" height="${h * .6}" rx="2" fill="#14151f"/>`;
  return s;
};
const legend = rows => rows.map(([c, t], i) => rect(60 + (i % 2) * 500, 612 + Math.floor(i / 2) * 38, 20, 20, c, { f: .8 }) + text(92 + (i % 2) * 500, 629 + Math.floor(i / 2) * 38, t, '#e8eaff', 20, 'start')).join('');

function nektar() {
  let s = body(50, 150, 1000, 430);
  for (let i = 0; i < 9; i++) s += fader(140 + i * 42, 185, 90, i < 8 ? C.mg : C.dim, levels[i]) + rect(126 + i * 42, 295, 28, 18, C.ok);
  s += rect(545, 185, 110, 60, C.dim, { f: .08 });
  for (let i = 0; i < 8; i++) s += knob(570 + (i % 4) * 50 + 130, 205 + Math.floor(i / 4) * 55, 18, C.cy, -100 + i * 28);
  for (let i = 0; i < 8; i++) s += rect(895 + (i % 4) * 35, 185 + Math.floor(i / 4) * 35, 29, 29, C.warn);
  for (let i = 0; i < 6; i++) s += rect(545 + i * 19, 290, 15, 18, C.dim, { f: .08 });
  return s + keys(75, 345, 950, 210, 36) + legend([[C.cy, 'Knobs: Q-Links 1-8'], [C.mg, 'Faders: Q-Links 9-16'], [C.ok, 'Buttons: transport and track'], [C.warn, 'Pads and keys: play']]);
}
function nano() {
  let s = body(110, 170, 880, 400);
  for (let i = 0; i < 8; i++) s += knob(330 + i * 62, 215, 20, C.cy, -110 + i * 30);
  for (let i = 0; i < 8; i++) s += rect(300 + (i % 4) * 78, 262 + Math.floor(i / 4) * 62, 68, 52, C.warn);
  s += rect(640, 262, 320, 114, C.mg, { f: .12 });
  s += rect(140, 200, 120, 176, C.dim, { f: .06 });
  for (let i = 0; i < 15; i++) s += `<rect x="${140 + i * 55}" y="475" width="49" height="66" rx="6" fill="#dfe3f5"/>`;
  for (let i = 0; i < 14; i++) if (![2, 6].includes(i % 7)) s += `<rect x="${169 + i * 55}" y="400" width="46" height="62" rx="6" fill="#262943" stroke="#4b5180"/>`;
  return s + legend([[C.cy, 'Knobs: Q-Links 1-8'], [C.warn, 'Pads: play'], [C.mg, 'X-Y pad: as usual'], ['#dfe3f5', 'Keys: play']]);
}
function apc(mk2) {
  const ready = mk2 ? '#ff8a2a' : C.warn;
  let s = body(300, 128, 500, 470);
  for (let r = 0; r < 8; r++) for (let c = 0; c < 8; c++) {
    const k = (r * 5 + c * 3 + r * c) % 7, col = (r === 2 && c !== 6) ? C.ok : (r === 3 && c === 6) ? '#ff4a5e' : k < 4 ? ready : '#3a3f63';
    s += rect(322 + c * 51, 146 + r * 34, 45, 28, col, { f: col === '#3a3f63' ? .15 : .75, s: 1 });
  }
  const b = (x, y, c) => mk2 ? rect(x - 14, y - 7, 28, 14, c) : `<circle cx="${x}" cy="${y}" r="10" fill="${c}" fill-opacity=".25" stroke="${c}" stroke-width="2"/>`;
  for (let i = 0; i < 8; i++) s += b(344 + i * 51, 434, C.mg) + b(757, 160 + i * 34, C.cy);
  s += rect(743, 424, 28, 20, '#fff', { f: .15 });
  for (let i = 0; i < 9; i++) s += fader(i < 8 ? 344 + i * 51 : 757, 465, 108, C.bl, levels[i]);
  return s + legend([[C.ok, 'Pads: launch clips, with lights'], [C.cy, 'Right buttons: launch a row'], [C.mg, 'Bottom buttons: act on tracks'], [C.bl, 'Faders: volume, pan, sends, main']]);
}
function lm() {
  let s = body(90, 150, 920, 430);
  const n = ['BASS', 'SNARE', 'CL HAT', 'OP HAT', 'LO TOM', 'MID TOM', 'HI TOM', 'SIDE', 'CLAPS', 'CRASH', 'RIDE', 'COWBELL', 'CABASA', 'TAMB', 'LO CONGA', 'HI CONGA'];
  n.forEach((t, i) => {
    const x = 130 + (i % 8) * 106, y = 290 + Math.floor(i / 8) * 135;
    s += rect(x, y, 96, 104, C.warn) + text(x + 48, y + 45, t, '#fff', 16) + text(x + 48, y + 78, 'A' + String(i + 1).padStart(2, '0'), C.warn, 24);
  });
  for (let i = 0; i < 16; i++) s += knob(152 + i * 53, 215, 14, C.dim, -120 + i * 16);
  return s + legend([[C.warn, 'Drums: MPC pads A01-A16'], [C.dim, 'Knobs: not sent over MIDI']]);
}
function tr8() {
  let s = body(60, 140, 980, 450);
  const n = [['BD', 1], ['SD', 2], ['LT', 5], ['MT', 6], ['HT', 7], ['RS', 8], ['HC', 9], ['CH', 3], ['OH', 4], ['CC', 10], ['RC', 11]];
  n.forEach(([t, p], i) => {
    const x = 122 + i * 72;
    s += text(x, 175, t, '#fff', 20) + knob(x, 212, 19, C.cy, -100 + i * 20) + knob(x, 262, 13, C.dim, 30 - i * 12) + fader(x, 300, 140, C.mg, levels[i]) + text(x, 475, 'A' + String(p).padStart(2, '0'), C.warn, 20);
  });
  for (let i = 0; i < 5; i++) s += knob(965, 205 + i * 58, 18, C.cy, -80 + i * 40);
  for (let i = 0; i < 16; i++) s += rect(96 + i * 56, 505, 46, 54, C.warn, { f: .15 });
  return s + legend([[C.warn, 'Instruments: MPC pads A01-A11'], [C.mg, 'Levels: volume of tracks 1-11'], [C.cy, 'Tune and effects: Q-Links 1-16'], [C.dim, 'Other knobs: MIDI Learn']]);
}
const art = {
  'nektar-impact-lx': ['NEKTAR IMPACT LX', nektar()], 'nanokey-studio': ['KORG NANOKEY STUDIO', nano()],
  'apc-mini': ['AKAI APC MINI', apc(false)], 'apc-mini-mk2': ['AKAI APC MINI MK2', apc(true)],
  'lm-drum': ['BEHRINGER LM DRUM', lm()], 'tr-8': ['ROLAND TR-8 / TR-8S', tr8()],
};
(async () => {
  const browser = await chromium.launch(), page = await browser.newPage({ viewport: { width: W, height: H } });
  for (const [id, [title, svg]] of Object.entries(art)) {
    await page.setContent(`<body style="margin:0;background:#06060b"><svg width="${W}" height="${H}" font-family="DejaVu Sans,sans-serif" font-weight="700">
      <defs><radialGradient id="a" cx=".85" cy="0" r="1"><stop stop-color="#4f6bff" stop-opacity=".35"/><stop offset="1" stop-color="#4f6bff" stop-opacity="0"/></radialGradient></defs>
      <rect width="${W}" height="${H}" fill="url(#a)"/>${text(60, 78, title, '#fff', 40, 'start')}${text(60, 108, 'MPC CONTROLLER SCRIPT', C.cy, 17, 'start')}${svg}</svg>`);
    await page.screenshot({ path: path.join(__dirname, 'art', id + '.png') });
  }
  await browser.close();
})();
