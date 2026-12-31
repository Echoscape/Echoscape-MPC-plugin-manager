// Draws the store pictures of the controllers: node art.js (needs playwright). Our own drawings, no makers' photos or logos.
// art/<id>.png shows what each control does, art/<id>-device.png is the thumbnail on the site, in the plugin and in the launcher.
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
  for (let i = 0; i < 8; i++) s += knob(170 + (i % 4) * 62, 230 + Math.floor(i / 4) * 70, 22, C.cy, -110 + i * 30);
  s += rect(425, 200, 210, 176, C.mg, { f: .12 });
  for (let i = 0; i < 8; i++) s += rect(665 + (i % 4) * 76, 212 + Math.floor(i / 4) * 78, 66, 66, C.warn);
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

// ---- thumbnails: the devices themselves, 800 x 326 ----
const R = (x, y, w, h, fill, r = 3, more = '') => `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${fill}" ${more}/>`;
const K = (x, y, r, a = 30, c = '#0b0b0d', line = '#e8e8ee') => `<circle cx="${x}" cy="${y}" r="${r}" fill="${c}" stroke="#4a4a52" stroke-width="${r * .14}"/><line x1="${x}" y1="${y}" x2="${x + r * .85 * Math.sin(a * Math.PI / 180)}" y2="${y - r * .85 * Math.cos(a * Math.PI / 180)}" stroke="${line}" stroke-width="${r * .2}"/>`;
const F = (x, y, h, p, cap = '#23232a', line = '#f4f4f4', w = 14) => R(x - 2, y, 4, h, '#000', 2) + R(x - w / 2, y + h * (1 - p) - 6, w, 12, cap, 2, 'stroke="#55555e" stroke-width="1"') + R(x - w / 2, y + h * (1 - p) - 1, w, 2, line, 0);
const many = (n, f) => Array.from({ length: n }, (_, i) => f(i)).join('');
const device = {
  // each: [width, height, drawing]
  'nektar-impact-lx': [760, 236, () => {
    let s = R(0, 0, 760, 236, 'url(#grey)', 8);
    s += R(22, 96, 14, 46, '#0b0b0d', 7) + R(48, 96, 14, 46, '#0b0b0d', 7) + many(4, i => `<circle cx="${28 + (i % 2) * 26}" cy="${48 + Math.floor(i / 2) * 22}" r="6" fill="#d9d2c0"/>`);
    s += many(9, i => F(150 + i * 25, 18, 50, levels[i], '#0e0e11', '#bbb', 15) + `<circle cx="${150 + i * 25}" cy="84" r="5.5" fill="#0b0b0d"/>`);
    s += R(395, 18, 62, 34, '#0a1420', 3) + `<text x="426" y="42" font-size="19" fill="#8fd8ff" text-anchor="middle">LX</text>` + many(6, i => R(385 + i * 14, 74, 11, 10, '#0b0b0d', 2));
    s += many(8, i => K(490 + (i % 4) * 32, 28 + Math.floor(i / 4) * 40, 11, -100 + i * 28)) + many(8, i => R(622 + (i % 4) * 31, 14 + Math.floor(i / 4) * 38, 27, 32, ['#4ade80', '#facc15', '#fb923c', '#f87171'][(i * 3) % 4], 4));
    return s + `<svg x="78" y="100">${keys(0, 0, 674, 128, 36)}</svg>`;
  }],
  'nanokey-studio': [500, 292, () => {
    let s = R(0, 0, 500, 292, '#17181b', 16, 'stroke="#3a3b41" stroke-width="2"');
    s += many(8, i => K(34 + (i % 4) * 37, 36 + Math.floor(i / 4) * 42, 14, -110 + i * 30, '#0a0a0b'));
    s += R(176, 16, 120, 98, '#26282c', 5, 'stroke="#44464d" stroke-width="1.5"') + many(8, i => R(314 + (i % 4) * 44, 16 + Math.floor(i / 4) * 50, 39, 44, i % 3 === 0 ? '#e9f1ff' : '#8f98ab', 5));
    s += many(13, i => [2, 6, 9].includes(i) || i === 13 ? '' : R(34 + i * 33, 132, 27, 58, '#6d7178', 4));
    return s + many(15, i => R(14 + i * 31.6, 200, 28, 76, '#0c0c0e', 4, 'stroke="#5a5d66" stroke-width="1.5"') + R(18 + i * 31.6, 270, 20, 2.5, '#fff', 1));
  }],
  'apc-mini': [330, 296, () => apcBody(false)],
  'apc-mini-mk2': [330, 296, () => apcBody(true)],
  'lm-drum': [516, 288, () => {
    const o = '#d9643a', b = (x, y, w, h) => R(x, y, w, h, 'none', 3, `stroke="${o}" stroke-width="1.5"`);
    let s = R(0, 0, 516, 288, '#7b3420', 6) + R(12, 0, 492, 288, '#24262b', 2);
    s += b(20, 32, 210, 30) + b(20, 68, 210, 28) + b(20, 102, 232, 72) + b(20, 180, 232, 98) + b(262, 32, 234, 40) + b(262, 78, 234, 36) + b(262, 120, 234, 158);
    s += `<text x="24" y="24" font-size="20" fill="${o}" font-weight="700">LM DRUM</text>`;
    s += many(8, i => R(26 + i * 25.5, 42, 18, 12, '#33363d', 2, 'stroke="#ddd" stroke-width="1"') + R(26 + i * 25.5, 76, 18, 12, '#33363d', 2, 'stroke="#ddd" stroke-width="1"'));
    s += R(28, 140, 24, 26, '#e3342f', 3) + R(58, 140, 24, 26, '#33363d', 3, 'stroke="#fff"') + R(88, 140, 24, 26, '#33363d', 3, 'stroke="#fff"') + many(4, i => R(28 + i * 22, 112, 17, 11, '#33363d', 2, 'stroke="#ddd"')) + R(124, 110, 66, 38, '#0a1420', 2) + R(130, 120, 40, 5, '#dff3ff', 1) + R(130, 132, 52, 5, '#7fb6d8', 1) + `<circle cx="222" cy="136" r="8" fill="#33363d" stroke="#ddd"/>`;
    s += many(16, i => R(27 + (i % 8) * 28, 196 + Math.floor(i / 8) * 42, 22, 26, [0, 3, 6, 9, 13].includes(i) ? '#ffb02e' : '#3b3e46', 3, 'stroke="#e8e8ea" stroke-width="1.5"'));
    s += many(8, i => K(280 + i * 28.5, 52, 9, -100 + i * 27, '#0b0b0d')) + many(7, i => K(282 + i * 32, 96, 9, 90 - i * 25, '#0b0b0d'));
    return s + many(16, i => F(274 + i * 14, 128, 28, .5, '#111', '#ddd', 8) + R(269 + i * 14, 168, 10, 9, '#3b3e46', 2, 'stroke="#ddd" stroke-width=".8"') + F(274 + i * 14, 190, 78, levels[i % 11], '#111', '#ddd', 10));
  }],
  'tr-8': [460, 292, () => {
    const g = '#1fc463';
    let s = R(0, 0, 460, 292, '#15161a', 6, `stroke="${g}" stroke-width="4"`) + K(36, 44, 9, 20) + many(9, i => K(72 + i * 33, 44, 7, -90 + i * 25));
    s += many(11, i => { const x = 76 + i * 28.6; return K(x, 78, 7.5, -100 + i * 20) + K(x, 102, 7.5, 60 - i * 18) + R(x - 5, 122, 10, 48, 'none', 2, `stroke="${g}" stroke-width="2"`) + R(x - 6, 122 + 40 * (1 - levels[i]), 12, 10, '#0b0b0d', 2, `stroke="${g}" stroke-width="1.5"`) + R(x - 8, 180, 16, 9, i ? '#33363d' : g, 2, 'stroke="#ddd" stroke-width="1"'); });
    s += R(394, 14, 58, 80, 'none', 4, `stroke="${g}" stroke-width="2"`) + `<circle cx="423" cy="48" r="17" fill="#0b0b0d" stroke="${g}" stroke-width="2.5"/>` + R(402, 104, 42, 18, '#2a0d00', 2) + `<text x="423" y="118" font-size="14" fill="#ff7a1a" text-anchor="middle">128.0</text><circle cx="423" cy="146" r="15" fill="#0b0b0d" stroke="#3a3b41" stroke-width="2"/>`;
    s += many(3, i => R(66, 200 + i * 8, 376, 2, '#e8e8ea', 0)) + R(16, 236, 34, 24, g, 3);
    return s + many(16, i => R(64 + i * 24, 230, 20, 34, i < 4 ? '#ff4b2b' : i < 8 ? '#ff9a2e' : i < 12 ? '#e6ef3a' : '#f1f1ff', 3));
  }],
};
function apcBody(mk2) {
  let s = R(0, 0, 330, 296, mk2 ? '#c5281f' : '#b3231c', 8) + R(7, 0, 316, 296, '#141519', 4);
  const mk1 = ['#ffd23b', '#4be36b', '#ff4b3e', '#26282e'], col = ['#ff3b3b', '#ffb830', '#ffe14a', '#4be36b', '#25d7a0', '#27c6ff', '#4a7dff', '#c65bff'];
  for (let r = 0; r < 8; r++) for (let c = 0; c < 8; c++) s += R(18 + c * 33, 14 + r * 20, 29, 16.5, mk2 ? col[(c + (r > 4 ? 1 : 0)) % 8] : mk1[(r * 3 + c * 5 + r * c) % 4], 2);
  const b = (x, y) => mk2 ? R(x - 7, y - 4.5, 14, 9, '#c9ccd4', 2) : `<circle cx="${x}" cy="${y}" r="6" fill="#c9ccd4"/>`;
  s += many(8, i => b(32.5 + i * 33, 184) + b(303, 22 + i * 20)) + R(296, 179, 14, 10, '#c9ccd4', 2);
  return s + many(9, i => F(i < 8 ? 32.5 + i * 33 : 303, 202, 80, levels[i], '#0b0b0d', '#fff', 20));
}
const names = { 'nektar-impact-lx': ['IMPACT', 'LX'], 'nanokey-studio': ['nanoKEY', 'Studio'], 'apc-mini': ['APC', 'mini'], 'apc-mini-mk2': ['APC mini', 'mk2'], 'lm-drum': ['LM', 'DRUM'], 'tr-8': ['TR-8', 'TR-8S'] };
const glow = { 'nektar-impact-lx': '#4f6bff', 'nanokey-studio': '#8a5cff', 'apc-mini': '#ffcf4a', 'apc-mini-mk2': '#ff3fb4', 'lm-drum': '#ff7a3f', 'tr-8': '#5cffb0' };
function thumb(id) {
  const [w, h, draw] = device[id], wide = w > 600, x = wide ? 20 : 24, y = (326 - h) / 2, left = x + w + 26;
  return `<svg width="800" height="326" font-family="DejaVu Sans,sans-serif" font-weight="700"><defs>
    <radialGradient id="g" cx=".75" cy=".1" r=".9"><stop stop-color="${glow[id]}" stop-opacity=".45"/><stop offset="1" stop-color="${glow[id]}" stop-opacity="0"/></radialGradient>
    <linearGradient id="grey" x2="0" y2="1"><stop stop-color="#8d8983"/><stop offset="1" stop-color="#6f6b66"/></linearGradient>
    <filter id="s" x="-10%" y="-10%" width="120%" height="130%"><feDropShadow dx="0" dy="8" stdDeviation="9" flood-color="#000" flood-opacity=".7"/></filter></defs>
    <rect width="800" height="326" fill="#0b0c16"/><rect width="800" height="326" fill="url(#g)"/>
    <g transform="translate(${x},${y})" filter="url(#s)">${draw()}</g>
    ${wide ? '' : `<text x="${left}" y="152" fill="#fff" font-size="${Math.min(72, (780 - left) / (names[id][0].length * .74))}">${names[id][0]}</text><text x="${left}" y="226" fill="${glow[id]}" font-size="${Math.min(64, (780 - left) / (names[id][1].length * .74))}">${names[id][1]}</text>`}</svg>`;
}
(async () => {
  const browser = await chromium.launch(), page = await browser.newPage({ viewport: { width: W, height: H } });
  for (const [id, [title, svg]] of Object.entries(art)) {
    await page.setContent(`<body style="margin:0;background:#06060b"><svg width="${W}" height="${H}" font-family="DejaVu Sans,sans-serif" font-weight="700">
      <defs><radialGradient id="a" cx=".85" cy="0" r="1"><stop stop-color="#4f6bff" stop-opacity=".35"/><stop offset="1" stop-color="#4f6bff" stop-opacity="0"/></radialGradient></defs>
      <rect width="${W}" height="${H}" fill="url(#a)"/>${text(60, 78, title, '#fff', 40, 'start')}${text(60, 108, 'MPC CONTROLLER SCRIPT', C.cy, 17, 'start')}${svg}</svg>`);
    await page.screenshot({ path: path.join(__dirname, 'art', id + '.png') });
  }
  await page.setViewportSize({ width: 800, height: 326 });
  for (const id of Object.keys(device)) {
    await page.setContent(`<body style="margin:0">${thumb(id)}`);
    await page.screenshot({ path: path.join(__dirname, 'art', id + '-device.png') });
  }
  await browser.close();
})();
