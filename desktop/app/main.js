// ECHOSCAPE Plugin Store - desktop app (Electron).
// Serves the store page from the app bundle over app://store/ (secure context, so fetch and
// SHA-256 work) and gives it a small native file bridge (preload.js): find MPC drives, write the
// plugin folders into "VST2 Plugins", remove them. No SSH, no device changes.
const { app, BrowserWindow, ipcMain, dialog, protocol, net, shell } = require('electron');
const path = require('path'), fs = require('fs'), os = require('os');
const { pathToFileURL } = require('url');

protocol.registerSchemesAsPrivileged([{ scheme: 'app', privileges: { standard: true, secure: true, supportFetchAPI: true, corsEnabled: true } }]);
const WEB = path.join(__dirname, 'web');

function within(base, p) { const r = path.relative(base, p); return r && !r.startsWith('..') && !path.isAbsolute(r); }
let allowedRoots = new Set();                          // folders the user picked or confirmed
function guard(p) {
  const abs = path.resolve(p);
  for (const r of allowedRoots) if (abs === r || within(r, abs)) return abs;
  throw new Error('Not inside the chosen drive: ' + abs);
}
function findChild(dir, name) {
  try { const hit = fs.readdirSync(dir).find(n => n.toLowerCase() === name.toLowerCase()); return hit ? path.join(dir, hit) : null; } catch { return null; }
}

ipcMain.handle('pick', async (e) => {
  const r = await dialog.showOpenDialog(BrowserWindow.fromWebContents(e.sender), {
    title: 'Choose your MPC drive (or Documents/MPC 3)', properties: ['openDirectory', 'createDirectory'] });
  return r.canceled ? null : r.filePaths[0];
});
// A folder for a skin or preset pack (an instrument's folder, say): the user picks it, so writes inside it are allowed.
ipcMain.handle('pickTarget', async (e, title) => {
  const r = await dialog.showOpenDialog(BrowserWindow.fromWebContents(e.sender), { title: title || 'Choose the folder', properties: ['openDirectory'] });
  if (r.canceled) return null;
  allowedRoots.add(path.resolve(r.filePaths[0]));
  return { path: r.filePaths[0], name: path.basename(r.filePaths[0]) };
});
ipcMain.handle('resolve', async (e, p) => {
  if (!fs.existsSync(p)) return null;
  let root = p, vst;
  if (path.basename(p).toLowerCase() === 'vst2 plugins') { vst = p; root = path.dirname(p); }
  else {
    vst = findChild(p, 'VST2 Plugins');
    if (!vst) {
      const r = await dialog.showMessageBox(BrowserWindow.fromWebContents(e.sender), { type: 'question', buttons: ['Create it', 'Cancel'], defaultId: 0,
        message: `"${p}" has no "VST2 Plugins" folder yet.`, detail: 'Create it here? Pick the top folder of your MPC\'s USB drive or SD card, or Documents/MPC 3 for the MPC desktop software.' });
      if (r.response !== 0) return null;
      vst = path.join(p, 'VST2 Plugins'); fs.mkdirSync(vst, { recursive: true });
    }
  }
  allowedRoots.add(path.resolve(root));
  return { root, vst, label: (path.basename(root) || root) + ' / VST2 Plugins' };
});
ipcMain.handle('drives', async () => {
  const out = [];
  const add = (p, label) => { try { if (fs.statSync(p).isDirectory()) out.push({ path: p, label: label + (findChild(p, 'VST2 Plugins') ? ' · has VST2 Plugins' : '') }); } catch {} };
  if (process.platform === 'win32') {
    for (const L of 'DEFGHIJKLMNOPQRSTUVWXYZ') add(L + ':\\', 'Drive ' + L + ':');
  } else if (process.platform === 'darwin') {
    try { for (const v of fs.readdirSync('/Volumes')) if (v !== 'Macintosh HD') add('/Volumes/' + v, v); } catch {}
  } else {
    const u = os.userInfo().username;
    for (const base of ['/media/' + u, '/run/media/' + u, '/media']) { try { for (const v of fs.readdirSync(base)) add(path.join(base, v), v); } catch {} }
  }
  const mpc3 = path.join(app.getPath('documents'), 'MPC 3');
  if (fs.existsSync(mpc3)) out.push({ path: mpc3, label: 'MPC desktop software (Documents/MPC 3)' + (findChild(mpc3, 'VST2 Plugins') ? ' · has VST2 Plugins' : '') });
  return out;
});
ipcMain.handle('exists', (e, p) => fs.existsSync(p));
ipcMain.handle('list', (e, p) => fs.readdirSync(guard(p), { withFileTypes: true }).map(d => ({ name: d.name, dir: d.isDirectory() })));
ipcMain.handle('readText', (e, p) => fs.readFileSync(guard(p), 'utf8'));
ipcMain.handle('readBytes', (e, p) => new Uint8Array(fs.readFileSync(guard(p))));
ipcMain.handle('write', (e, p, bytes) => { const f = guard(p); fs.mkdirSync(path.dirname(f), { recursive: true }); fs.writeFileSync(f, Buffer.from(bytes)); return true; });
ipcMain.handle('mkdir', (e, p) => { fs.mkdirSync(guard(p), { recursive: true }); return true; });
ipcMain.handle('remove', (e, p) => { const f = guard(p); fs.rmSync(f, { recursive: true, force: true }); return true; });

function create() {
  const win = new BrowserWindow({ width: 1320, height: 900, minWidth: 760, minHeight: 560, backgroundColor: '#06060b', title: 'ECHOSCAPE Plugin Store',
    icon: path.join(__dirname, 'icon.png'), autoHideMenuBar: true,
    webPreferences: { preload: path.join(__dirname, 'preload.js'), contextIsolation: true, sandbox: false } });
  win.webContents.setWindowOpenHandler(({ url }) => { if (/^https?:|^mailto:/.test(url)) shell.openExternal(url); return { action: 'deny' }; });
  win.webContents.on('will-navigate', (ev, url) => { if (/^mailto:/.test(url)) { ev.preventDefault(); shell.openExternal(url); } });
  win.loadURL('app://store/index.html');
}
app.whenReady().then(() => {
  protocol.handle('app', req => {
    const u = new URL(req.url); const f = path.normalize(path.join(WEB, decodeURIComponent(u.pathname)));
    if (!within(WEB, f) && f !== WEB) return new Response('no', { status: 403 });
    return net.fetch(pathToFileURL(f).toString());
  });
  create();
});
app.on('window-all-closed', () => app.quit());
