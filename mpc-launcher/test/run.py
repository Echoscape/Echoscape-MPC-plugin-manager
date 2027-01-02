#!/usr/bin/env python3
"""Runs the launcher the way MPC does, on a computer: launch.sh with stand-ins for systemctl and az0x-splashctl, and a pipe
in place of the touchscreen. Needs `sh build.sh --test` first and internet (it installs a real plugin from the store).
usage: run.py store|safety|controllers [out folder for the screen pictures]    (the parts can run side by side)
"controllers" serves this copy of the repository from this computer, so it tests scripts that are not published yet."""
import json, os, shutil, struct, subprocess, sys, tempfile, time
from pathlib import Path
HERE = Path(__file__).resolve().parent.parent
PART = sys.argv[1]; SHOTS = Path(sys.argv[2] if len(sys.argv) > 2 else HERE / 'build/shots'); SHOTS.mkdir(parents=True, exist_ok=True)
T = Path(tempfile.mkdtemp(prefix='store-launcher-')); fails = 0
def check(ok, what):
    global fails; print(('ok    ' if ok else 'FAIL  ') + what, flush=True); fails += not ok
def script(p, s): p.write_text('#!/bin/sh\n' + s); p.chmod(0o755)

fake = T / 'fakebin'; fake.mkdir(); calls = T / 'calls'; state = T / 'mpc'; state.write_text('active'); calls.write_text('')
script(fake / 'systemctl', f'''echo "$*" >> {calls}
case "$1" in stop) echo stopped > {state};; start) [ -f {T}/refuse ] || echo active > {state};; is-active) grep -q active {state};; esac''')
script(fake / 'reboot', f'echo reboot >> {calls}')
script(fake / 'splashctl', f'[ -f {T}/nosplash ] && exit 1\ngrep -q stopped {state} || echo "DREW OVER MPC" >> {calls}\ncp "$3" {T}/now.new && mv {T}/now.new {T}/now.png')
(T / 'sock').write_text(''); fifo = T / 'touch'; os.mkfifo(fifo)
drive = T / 'media/CARD'; app = drive / 'Launchers/ECHOSCAPE Store'
shutil.copytree(HERE / 'dist/Launchers/ECHOSCAPE Store', app); shutil.copy(HERE / 'build/store-x86_64', app / 'bin/store-x86_64')
if q := os.environ.get('QEMU'):     # QEMU=aarch64 or QEMU=arm: the real MPC program, emulated
    script(app / 'bin/store-x86_64', f'exec qemu-{q} -0 "$0" "{app}/bin/store-{dict(aarch64="arm64", arm="arm32")[q]}" "$@"')
env = dict(os.environ, PATH=f'{fake}:/usr/bin:/bin', AZ0X_SCRIPT_SRCDIR=str(app), ECHOSCAPE_RAM=str(T / 'ram'), ECHOSCAPE_MEDIA=str(T / 'media'), ECHOSCAPE_SETTLE='0',
           ECHOSCAPE_SPLASHCTL=str(fake / 'splashctl'), ECHOSCAPE_SPLASH_SOCK=str(T / 'sock'), ECHOSCAPE_TOUCH_DEV=str(fifo), ECHOSCAPE_CONFIRM='8')
if os.path.exists('/root/.ccr/ca-bundle.crt'): env['ECHOSCAPE_STORE_CA'] = '/root/.ccr/ca-bundle.crt'
SH = ['busybox', 'sh'] if shutil.which('busybox') else ['sh']
def press(**e): return subprocess.Popen(SH + [str(app / 'launch.sh')], env=dict(env, **e), cwd=app)
def tile(): return json.loads((app / 'launcher.json').read_text())['name']
def wait(f, s=20):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.05)
    return False
pen = os.open(fifo, os.O_RDWR)
def ev(*l): os.write(pen, b''.join(struct.pack('IIHHi' if os.environ.get('QEMU') == 'arm' else 'LLHHi', 0, 0, *e) for e in l))
def tap(x, y, hold=.12):      # the panel as measured on a Force: turned, 0..1280 by 0..720
    rx, ry = round(y * 1.6), round(720 - x * .5625)
    ev((3, 57, 5), (3, 53, rx), (3, 54, ry), (1, 330, 1), (0, 0, 0)); time.sleep(hold); ev((3, 57, -1), (1, 330, 0), (0, 0, 0)); time.sleep(.4)
def view(k): tap(340 + 108 * k, 86 + 33)     # DISCOVER, INSTALLED, UPDATES, SKINS, PRESETS, CONTROLLERS
def log(): p = app / 'store.log'; return p.read_text(errors='replace') if p.exists() else ''
def shot(n): time.sleep(.5); shutil.copy(T / 'now.png', SHOTS / f'{n}.png')
def opened(**e):
    a = press(**e); time.sleep(.4); return a, press(**e)
def fresh(): calls.write_text(''); (app / 'store.log').unlink(missing_ok=True); (T / 'now.png').unlink(missing_ok=True); state.write_text('active')

if PART == 'store':
    # 1. one press asks, and the tile goes back by itself
    a = press(); time.sleep(.6); check(tile() == 'Saved? Tap to open', 'first press changes the tile'); check('stop' not in calls.read_text(), 'first press leaves MPC running')
    a.wait(12); check(tile().startswith('Echoscape Store'), 'the tile goes back when there is no second press'); check('stop' not in calls.read_text(), 'MPC still running')
    # 2. two presses: MPC stops, first tap lines up the touchscreen, a plugin is installed, updated info, removed
    fresh(); a, b = opened(); check(wait(lambda: (T / 'now.png').exists()), 'second press shows a picture'); check(tile().startswith('Echoscape Store'), 'the tile is back to normal')
    shot('1-first-tap'); tap(900, 700); check(not (app / 'touch.cal').exists(), 'a tap off the circle is not taken'); tap(256, 280); check((app / 'touch.cal').read_text().strip() == '3', 'the tap on the circle lines it up')
    check(wait(lambda: (app / 'catalog-cache.json').exists()), 'the catalog came over HTTPS'); time.sleep(3); shot('2-discover')
    c = press(); check(c.wait(5) == 0, 'a third press does nothing while the store is open')
    cat = json.loads((app / 'catalog-cache.json').read_text()); vst = drive / 'VST2 Plugins'
    tap(700, 86 + 76 + 42)                             # INSTALL on the first card
    check(wait(lambda: list(vst.glob('*/plugin.json')), 60), 'INSTALL puts a plugin on the drive'); got = list(vst.glob('ECHOSCAPE*'))
    check(len(got) == 1 and any(got[0].glob('VST/*')) and not list(vst.rglob('*.part')), f'it is complete: {[g.name for g in got]}'); shot('3-installed')
    view(1); shot('4-installed-tab')         # INSTALLED
    tap(700, 86 + 590); tap(1175, 86 + 76 + 420); check(bool(list(vst.glob('*/plugin.json'))), 'REMOVE asks first'); shot('5-remove'); tap(1175, 86 + 76 + 420)
    check(wait(lambda: not list(vst.glob('*/plugin.json'))), 'the second REMOVE removes it')
    view(3); shot('6-skins'); tap(340, 757); shot('7-contact'); tap(120, 757)
    tap(1137, 43); check(b.wait(30) == 0, 'BACK TO MPC ends it'); cs = calls.read_text()
    check(state.read_text().strip() == 'active' and cs.index('stop acvs') < cs.index('start acvs'), 'MPC runs again'); check('DREW OVER' not in cs, 'never drew while MPC ran'); check(not (T / 'ram/store').exists(), 'RAM copy is gone')
    a.wait(12)
    # 3. leaving in the middle of the biggest download is quick and leaves no half plugin; so is leaving while the network hangs
    i = max((k for k, p in enumerate(cat['plugins']) if p.get('download')), key=lambda k: cat['plugins'][k]['download']['size'])
    fresh(); a, b = opened(); wait(lambda: 'plugins:' in log()); time.sleep(4)
    for _ in range(i // 5): tap(220, 86 + 587)
    tap(700, 86 + 76 + 42 + 93 * (i % 5)); time.sleep(.4); shot('8-downloading'); t = time.time(); tap(1137, 43); b.wait(30)
    check(time.time() - t < 4 and state.read_text().strip() == 'active', f"left during the {cat['plugins'][i]['name']} download in {time.time() - t:.1f} s"); left = vst / cat['plugins'][i]['folder']; files = [x for x in left.rglob('*') if x.is_file()]
    print('      it was', 'complete (fast network)' if (left / 'plugin.json').exists() else 'cancelled')
    check(not list(vst.rglob('*.part')) and (not files or ((left / 'plugin.json').exists() and len(files) >= cat['plugins'][i]['download']['files'])), 'nothing half installed'); a.wait(12)
    fresh(); a, b = opened(HTTPS_PROXY='http://10.255.255.1:9', https_proxy=''); wait(lambda: 'plugins:' in log()); time.sleep(1); t = time.time(); tap(1137, 43); b.wait(30); check(time.time() - t < 4, f'left while the network hangs in {time.time() - t:.1f} s'); a.wait(12)
    fresh(); a, b = opened(HTTPS_PROXY='http://127.0.0.1:9', https_proxy=''); wait(lambda: 'plugins:' in log()); time.sleep(2); shot('9-offline'); tap(1137, 43); b.wait(30); a.wait(12)
elif PART == 'controllers':
    # MIDI controller scripts go to MPC Documents/Devices on the internal drive, not to the card the launcher is on
    import functools, http.server, ssl, threading, zipfile
    crt, key = T / 'crt.pem', T / 'key.pem'
    subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', key, '-out', crt, '-days', '2', '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost'], check=True, capture_output=True)
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *a): pass
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=HERE.parent))
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(crt, key); srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    for k in ('HTTPS_PROXY', 'https_proxy'): env.pop(k, None)
    inside = T / 'internal'; docs = inside / 'MPC Documents'; docs.mkdir(parents=True); dev = docs / 'Devices'
    env.update(ECHOSCAPE_STORE_URL=f'https://localhost:{srv.server_port}/', ECHOSCAPE_STORE_CA=str(crt), ECHOSCAPE_INTERNAL=f'{T}/none:{inside}')
    cat = json.loads((HERE.parent / 'catalog.json').read_text())['controllers']; first = cat[0]
    def files(): return sorted(str(p.relative_to(docs)) for p in docs.rglob('*') if p.is_file())
    def want(c): return sorted(n for n in zipfile.ZipFile(HERE.parent / c['download']['url']).namelist() if n != 'INSTALL.txt')
    def open_page(): fresh(); (app / 'touch.cal').write_text('3\n'); a, b = opened(); wait(lambda: (app / 'catalog-cache.json').exists() and 'plugins:' in log()); time.sleep(3); view(5); return a, b
    def leave(a, b): tap(1137, 43); b.wait(30); a.wait(12)
    a, b = open_page(); shot('c1-controllers'); row = lambda r: 86 + 76 + 42 + 93 * r
    mark = lambda c: f"Devices/ECHOSCAPE/{c['id']}/.echoscape-{c['id']}.json"
    tap(700, row(0)); check(wait(lambda: mark(first) in files()), 'INSTALL writes the script to the internal drive'); time.sleep(1); shot('c2-installed')
    check([f for f in files() if '/.' not in f] == want(first), 'exactly the script and its .ini, no INSTALL.txt'); check(not (drive / 'MPC Documents').exists() and not (drive / 'Devices').exists(), 'nothing on the card')
    ini = next(dev.rglob('*.ini')); good = ini.read_bytes(); ini.write_bytes(good + b'\n; my port\n')
    tap(700, row(0)); check(wait(lambda: ini.read_bytes() == good), 'REINSTALL puts the published script back'); check(wait(lambda: ini.with_name(ini.name + '.old').exists()), 'an edited .ini is kept as .ini.old')
    other = dev / 'Somebody/else.ini'; other.parent.mkdir(); other.write_text('x'); time.sleep(1)
    tap(640, row(1)); check(wait(lambda: mark(cat[1]) in files()), 'a second script installs next to it'); time.sleep(1)
    tap(300, row(0)); tap(1175, 86 + 76 + 420); check(mark(first) in files(), 'REMOVE asks first'); tap(1175, 86 + 76 + 420)
    check(wait(lambda: not (dev / 'ECHOSCAPE' / first['id']).exists()), 'the second REMOVE deletes the script and its folder'); check([f for f in files() if '/.' not in f] == sorted(want(cat[1]) + ['Devices/Somebody/else.ini']), 'other scripts stay')
    view(1); time.sleep(.5); shot('c3-installed-view'); view(5)
    for r in range(len(cat)):
        if r and r % 5 == 0: tap(220, 86 + 587); shot('c4-page2')
        if r != 1: tap(700, row(r % 5)); check(wait(lambda: mark(cat[r]) in files()), f"{cat[r]['name']} installs"); time.sleep(1)
    leave(a, b); print((app / 'skins-report.txt').read_text()[-300:])
    env['ECHOSCAPE_INTERNAL'] = str(T / 'none'); before = files(); a, b = open_page(); tap(700, row(0)); time.sleep(1); shot('c5-no-drive'); check(files() == before, 'no internal drive found: nothing is written'); leave(a, b)
    srv.shutdown()
else:
    # 4. no touches: comes back by itself.  5. killed.  6. crash.  7. no splash, no display.  8. MPC refuses to start.
    fresh(); a, b = opened(ECHOSCAPE_IDLE='3'); check(b.wait(20) == 0 and state.read_text().strip() == 'active', 'no touches: MPC comes back by itself'); a.wait(12)
    for sig in ('TERM', 'KILL'):
        fresh(); a, b = opened(); wait(lambda: (T / 'now.png').exists()); subprocess.run(['pkill', f'-{sig}', '-f', f'{T}/.* --run']); b.wait(20); check(state.read_text().strip() == 'active', f'store killed ({sig}): MPC comes back'); a.wait(12)
    fresh(); a, b = opened(); wait(lambda: (T / 'now.png').exists()); b.terminate(); b.wait(20); check(state.read_text().strip() == 'active', 'launch.sh stopped: MPC comes back'); a.wait(12)
    fresh(); (T / 'nosplash').touch(); a, b = opened(); b.wait(20); check('stop' in calls.read_text() and state.read_text().strip() == 'active', 'picture can\'t be shown: MPC comes back'); (T / 'nosplash').unlink(); a.wait(12)
    fresh(); a, b = opened(ECHOSCAPE_TOUCH_DEV=str(T / 'none')); b.wait(20); check('stop' not in calls.read_text(), 'no touchscreen: MPC is not closed at all'); a.wait(12)
    fresh(); (T / 'refuse').touch(); a, b = opened(ECHOSCAPE_IDLE='1'); b.wait(30); check('reboot' in calls.read_text(), 'MPC will not start: the unit restarts'); (T / 'refuse').unlink(); a.wait(12)
print(log()); shutil.rmtree(T); print(f'{fails} failed'); sys.exit(bool(fails))
