// Runs the app in headless Chromium with real touch events. Usage: node tools/test/run.js [name...]
const { chromium } = require('playwright'), http = require('http'), fs = require('fs'), path = require('path');
const ROOT = path.join(__dirname, '../../web'), OUT = process.env.OUT || path.join(require('os').tmpdir(), 'avi-shots'); fs.mkdirSync(OUT, { recursive: true });
const TYPE = { html: 'text/html', js: 'text/javascript', css: 'text/css' };
exports.start = async name => {
  const srv = http.createServer((q, r) => { const f = path.join(ROOT, q.url === '/' ? 'index.html' : q.url.split('?')[0]); fs.readFile(f, (e, d) => { r.writeHead(e ? 404 : 200, { 'content-type': TYPE[f.split('.').pop()] || 'application/octet-stream' }); r.end(d); }); }); await new Promise(r => srv.listen(0, '127.0.0.1', r));
  const b = await chromium.launch({ executablePath: process.env.CHROME || undefined, args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] }), cx = await b.newContext({ viewport: { width: 400, height: 860 }, hasTouch: true, deviceScaleFactor: 1, acceptDownloads: true }), p = await cx.newPage(), errs = [];
  p.on('console', m => { if (['error', 'warning'].includes(m.type()) && !/ReadPixels|favicon|404|queueSerial/.test(m.text())) errs.push(m.text().slice(0, 400)); }); p.on('pageerror', e => errs.push('PAGE ' + (e.stack || e).slice(0, 500)));
  await p.goto(`http://127.0.0.1:${srv.address().port}/`); await p.waitForFunction(() => window.app && document.querySelector('#home.show'));
  const cdp = await cx.newCDPSession(p), T = (type, pts) => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: pts.map((q, i) => ({ x: q[0], y: q[1], id: i })) }); let fails = 0;
  const t = {
    p, errs, idle: () => p.waitForFunction(() => app.S.p && !app.S.busy && !app.K.input.stroke && !app.S.stroke && !app.D.H.group, null, { timeout: 40000 }), sleep: ms => p.waitForTimeout(ms),
    demo: async () => { await p.getByText('Demo', { exact: true }).click(); await t.idle(); await t.sleep(150); },
    drag: async (pts, ms = 12) => { await T('touchStart', [pts[0]]); for (const q of pts.slice(1)) { await T('touchMove', [q]); await t.sleep(ms); } await T('touchEnd', []); await t.sleep(80); await t.idle(); },
    multi: async frames => { await T('touchStart', frames[0].slice(0, 1)); for (let i = 2; i <= frames[0].length; i++) await T('touchStart', frames[0].slice(0, i)); for (const f of frames.slice(1)) { await T('touchMove', f); await t.sleep(16); } await T('touchEnd', []); await t.sleep(250); },
    tap: async (x, y) => t.drag([[x, y]]), T, key: async k => { await p.locator(`#dock [data-k=${k}]`).click(); await t.sleep(130); }, btn: async l => { await p.getByRole('button', { name: l, exact: true }).first().click(); await t.sleep(120); }, tool: async k => { await p.evaluate(k => app.K.setTool(k), k); await t.sleep(60); },
    ev: (f, a) => p.evaluate(f, a), shot: n => p.screenshot({ path: `${OUT}/${name}-${n}.png` }),
    /** colour of the flattened texture under a screen point */
    at: (x, y) => p.evaluate(([x, y]) => { const c = app.K.pickColor(x, y); return c && c.map(v => Math.round(v * 255)); }, [x, y]),
    ok: (c, m, x = '') => { if (!c) fails++; console.log(`${c ? 'ok  ' : 'FAIL'} ${name}: ${m}`, c ? '' : JSON.stringify(x)); }, near: (a, b, e = 4) => !!a && a.every((v, i) => Math.abs(v - b[i]) <= e),
    end: async () => { t.ok(!errs.length, 'no console errors', [...new Set(errs)].slice(0, 4)); await b.close(); srv.close(); return fails; },
  }; return t;
};
exports.line = (a, b, n = 14) => Array.from({ length: n + 1 }, (_, i) => [a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n]); exports.OUT = OUT;
