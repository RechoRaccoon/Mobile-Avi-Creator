// Installs the APK on a running emulator or phone and paints, exports, restarts and reopens, through real touches.
// usage: node tools/test/android.js app.apk
const { execFileSync, spawnSync } = require('child_process'), fs = require('fs'), PKG = 'RechoRaccoon.MobileAviCreatorAlpha', ACT = PKG + '/com.rechoraccoon.avicreator.MainActivity';
const adb = (...a) => execFileSync('adb', a, { maxBuffer: 1 << 28 }), sh = c => adb('shell', c).toString().trim(), sleep = ms => new Promise(r => setTimeout(r, ms)); let bad = 0, n = 0;
const ok = (c, m, x = '') => { if (!c) bad++; console.log(c ? 'ok  ' : 'FAIL', m, x === '' ? '' : JSON.stringify(x)); };
const shot = name => { fs.writeFileSync('/tmp/s.png', adb('exec-out', 'screencap', '-p')); const r = spawnSync('python3', ['-c', 'import sys;from PIL import Image;i=Image.open("/tmp/s.png").convert("RGB");i.thumbnail((400,900));i.save("/tmp/s.jpg",quality=60)']); if (r.status === 0) console.log(`SHOT ${name} ${fs.readFileSync('/tmp/s.jpg').toString('base64')}`); };
let ws, id = 0; const wait = new Map();
async function attach() {
  for (let i = 0; i < 60; i++) {
    try {
      const pid = sh(`pidof ${PKG}`); adb('forward', 'tcp:9222', `localabstract:webview_devtools_remote_${pid}`); const l = await (await fetch('http://127.0.0.1:9222/json')).json();
      ws = new WebSocket(l.find(p => p.type === 'page').webSocketDebuggerUrl); await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; }); ws.onmessage = m => { const d = JSON.parse(m.data); wait.get(d.id)?.(d); wait.delete(d.id); }; return;
    } catch { await sleep(1000); }
  } throw new Error('no page');
}
const ev = async f => { const d = await new Promise(r => { wait.set(++id, r); ws.send(JSON.stringify({ id, method: 'Runtime.evaluate', params: { expression: typeof f === 'string' ? f : `(${f})()`, awaitPromise: true, returnByValue: true } })); }); if (d.result?.exceptionDetails) throw new Error(d.result.exceptionDetails.exception?.description || 'eval'); return d.result?.result?.value; };
const until = async (f, s = 60) => { for (let i = 0; i < s * 2; i++) { try { const v = await ev(f); if (v) return v; } catch { } await sleep(500); } return false; };
const start = async () => { sh(`am start -n ${ACT} --ez inspect true`); await attach(); ok(await until('!!window.app && !!document.querySelector("#home.show")', 90), 'app starts'); };
const at = async sel => ev(`(() => { const e = ${sel}; e.scrollIntoView({ block: 'nearest', inline: 'nearest' }); const r = e.getBoundingClientRect(), k = devicePixelRatio; return [(r.x + r.width / 2) * k, (r.y + r.height / 2) * k].map(Math.round); })()`), tap = async sel => { const [x, y] = await at(sel); sh(`input tap ${x} ${y}`); await sleep(700); };
const text = t => `[...document.querySelectorAll('button,#home *')].reverse().find(e => e.textContent.trim() === '${t}')`;
(async () => {
  adb('install', '-r', process.argv[2]); console.log(sh('dumpsys package com.google.android.webview | grep versionName | head -1')); if (sh('getprop ro.kernel.qemu') === '1' || sh('getprop ro.boot.qemu') === '1') { sh('settings put secure immersive_mode_confirmations confirmed'); sh('settings put global hide_error_dialogs 1'); } sh('am broadcast -a android.intent.action.CLOSE_SYSTEM_DIALOGS >/dev/null 2>&1 || true'); await start(); await sleep(3000); shot('home');
  await tap(text('Demo')); ok(await until('!!app.S.p && !app.S.busy'), 'demo opens'); await sleep(2000);
  console.log(await ev(() => { const g = document.getElementById('gl').getContext('webgl2'), r = document.documentElement; return JSON.stringify([innerWidth, innerHeight, devicePixelRatio, g.getParameter(g.VERSION), r.style.getPropertyValue('--st'), navigator.userAgent]); }));
  const k = await ev('devicePixelRatio'), c = await ev('app.K.T.color = [1, 0, 0]; app.K.T.brush.size = .03; app.View.updateCam(); app.View.project([0, .95, .1]).slice(0, 2)'), o = await ev('(r => [r.x, r.y])(app.V.canvas.getBoundingClientRect())'), X = Math.round((c[0] + o[0]) * k), Y = Math.round((c[1] + o[1]) * k);
  sh(`input swipe ${X - 100} ${Y} ${X + 100} ${Y} 900`); await until('!app.K.input.stroke'); await sleep(800); const px = await ev(`app.K.pickColor(${c[0]}, ${c[1]})`); ok(px && px[0] > .95 && px[1] < .05, 'a swipe paints the body', px); shot('painted');
  await sleep(4000); await tap('document.querySelector("[data-k=menu]")'); shot('menu'); await tap(text('Export for Unity')); ok(await until('!app.S.busy && !document.querySelector("#busy.show")'), 'export finishes'); await sleep(2500);
  const list = sh('ls "/sdcard/Download/Avi Creator/"'); ok(/_textures\.zip/.test(list), 'zip is in Downloads', list); adb('pull', '/sdcard/Download/Avi Creator/' + list.split('\n').find(f => /_textures/.test(f)).trim(), '/tmp/o.zip'); const z = spawnSync('python3', ['-c', 'import zipfile;z=zipfile.ZipFile("/tmp/o.zip");assert z.testzip() is None;print(z.namelist())']); ok(z.status === 0, 'and intact', String(z.stdout).trim());
  // killed without warning, then opened again
  sh(`am force-stop ${PKG}`); await sleep(1500); await start(); shot('projects'); await tap('document.querySelector("#home .card img")'); ok(await until('!!app.S.p && !app.S.busy', 30), 'the project opens'); await sleep(4000); shot('reopened');
  const p2 = await ev(`(app.View.updateCam(), app.S.p) ? app.K.pickColor(...app.View.project([0, .95, .1]).slice(0, 2)) : null`); ok(p2 && p2[0] > .95 && p2[1] < .05, 'the paint is still there after a restart', p2);
  const v = await ev(async () => { try { const x = await app.TL.exportVideo({ fps: 60, seconds: 2 }, () => { }); return [x.type, x.size]; } catch (e) { return String(e); } }); console.log('timelapse', JSON.stringify(v));
  // held sideways
  sh('settings put system accelerometer_rotation 0'); sh('settings put system user_rotation 1'); ok(await until('innerWidth > innerHeight && document.body.classList.contains("wide")', 20), 'turns to landscape'); await sleep(2500);
  const q = await ev('app.K.setTool("brush"); app.K.T.color = [0, 0, 1]; app.View.updateCam(); (r => { const c = app.View.project([0, .95, .1]); return [c[0], c[1], r.x, r.y]; })(app.V.canvas.getBoundingClientRect())'), U = Math.round((q[0] + q[2]) * k), W = Math.round((q[1] + q[3]) * k);
  sh(`input swipe ${U - 60} ${W} ${U + 60} ${W} 900`); await until('!app.K.input.stroke'); await sleep(800); const p3 = await ev(`app.K.pickColor(${q[0]}, ${q[1]})`); ok(p3 && p3[2] > .95 && p3[0] < .05, 'a swipe paints there too', p3); await tap('document.querySelector("[data-k=layers]")'); shot('landscape'); await tap('document.querySelector("[data-k=layers]")');
  sh('settings put system user_rotation 0'); ok(await until('!document.body.classList.contains("wide")', 20), 'and back'); await sleep(1500);
  sh('input keyevent BACK'); await sleep(1500); ok(await ev('!!document.querySelector("#home.show")'), 'back returns to the projects');
  const gl = sh('logcat -d -s AviCreator:* | grep -c "GL ERROR" || true'); ok(gl === '0', 'no graphics errors', gl);
})().catch(e => { console.log('FAIL', e.stack); bad++; try { shot('crash'); } catch { } }).finally(() => { console.log(sh('logcat -d -s AviCreator:* AndroidRuntime:E | grep -v "performance warning\|RENDER WARNING" | cut -c1-300 | sort -u -k7 | tail -40')); process.exit(bad ? 1 : 0); });
