// Runs the app in headless Chromium with real touch events. Usage: node tools/test/run.js [name...]
const { chromium } = require('playwright'), http = require('http'), fs = require('fs'), path = require('path');
const ROOT = path.join(__dirname, '../../web'), OUT = process.env.OUT || path.join(require('os').tmpdir(), 'avi-shots'); fs.mkdirSync(OUT, { recursive: true });
const TYPE = { html: 'text/html', js: 'text/javascript', css: 'text/css' };
// Android's driver skips a draw that samples any level of the texture it draws into, or an integer texture as a float one. Desktop Chrome is laxer.
const STRICT = () => {
  const G = WebGL2RenderingContext.prototype, wrap = (n, f) => { const o = G[n]; G[n] = function (...a) { f.call(this, a); return o.apply(this, a); }; }; let unit = 0, fb = null, prog = null; const bound = [], att = new Map(), units = new Map();
  wrap('activeTexture', ([u]) => { unit = u - 33984; }); wrap('bindTexture', ([t, x]) => { if (t === 3553) bound[unit] = x; }); wrap('bindFramebuffer', ([t, f]) => { if (t !== 36008) fb = f; }); wrap('framebufferTexture2D', ([, a, , x]) => { if (!att.has(fb)) att.set(fb, {}); att.get(fb)[a] = x; }); wrap('useProgram', ([p]) => { prog = p; }); wrap('deleteTexture', ([t]) => { bound.forEach((b, i) => { if (b === t) bound[i] = null; }); });
  const ints = new WeakSet(); wrap('texStorage2D', ([, , f]) => { if (f === 33335) ints.add(bound[unit]); });
  const samplers = (g, p) => { if (!units.has(p)) { const l = []; for (let i = 0; i < g.getProgramParameter(p, 35718); i++) { const a = g.getActiveUniform(p, i); if ([35678, 36298].includes(a.type)) l.push([g.getUniform(p, g.getUniformLocation(p, a.name)), a.type === 36298, a.name]); } units.set(p, l); } return units.get(p); };
  for (const n of ['drawArrays', 'drawElements', 'drawArraysInstanced']) wrap(n, function () { const a = fb ? Object.values(att.get(fb) || {}) : []; for (const [u, int, name] of samplers(this, prog)) if (!bound[u] || a.includes(bound[u]) || ints.has(bound[u]) !== int) console.error('unsafe texture in ' + name + (bound[u] ? '' : ' (none)') + new Error().stack.split('\n').slice(2, 5).join('|')); });
};
exports.start = async name => {
  const srv = http.createServer((q, r) => { const f = path.join(ROOT, q.url === '/' ? 'index.html' : q.url.split('?')[0]); fs.readFile(f, (e, d) => { r.writeHead(e ? 404 : 200, { 'content-type': TYPE[f.split('.').pop()] || 'application/octet-stream' }); r.end(d); }); }); await new Promise(r => srv.listen(0, '127.0.0.1', r));
  const b = await chromium.launch({ executablePath: process.env.CHROME || undefined, args: [...(process.env.CHROME_ARGS || '').split(' ').filter(Boolean), '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] }), cx = await b.newContext({ viewport: { width: 400, height: 948 }, hasTouch: true, deviceScaleFactor: 1, acceptDownloads: true }), p = await cx.newPage(), errs = [];
  p.on('console', m => { if (['error', 'warning'].includes(m.type()) && !/ReadPixels|favicon|404|queueSerial/.test(m.text())) errs.push(m.text().slice(0, 400)); }); p.on('pageerror', e => errs.push('PAGE ' + (e.stack || e).slice(0, 500)));
  await p.addInitScript(STRICT); await p.goto(`http://127.0.0.1:${srv.address().port}/`); await p.waitForFunction(() => window.app && document.querySelector('#home.show'));
  const cdp = await cx.newCDPSession(p), send = (type, pts) => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: pts.map((q, i) => ({ x: q[0], y: q[1], id: i })) }); let fails = 0, off = [0, 0];
  const T = async (type, pts) => { if (type === 'touchStart') await where(); return send(type, pts.map(q => [q[0] + off[0], q[1] + off[1]])); }, where = async () => { off = await p.evaluate(() => { const r = app.V.canvas.getBoundingClientRect(); return [r.x, r.y]; }); return off; }; // tests give points on the stage
  const t = {
    p, errs, idle: () => p.evaluate(() => app.D.H.lock).then(() => p.waitForFunction(() => app.S.p && !app.S.busy && !app.K.input.stroke && !app.S.stroke && !app.D.H.group, null, { timeout: 40000 })), sleep: ms => p.waitForTimeout(ms),
    demo: async () => { await p.getByText('Demo', { exact: true }).click(); await t.idle(); await t.sleep(150); await where(); }, where, page: send,
    drag: async (pts, ms = 12) => { await T('touchStart', [pts[0]]); for (const q of pts.slice(1)) { await T('touchMove', [q]); await t.sleep(ms); } await T('touchEnd', []); await t.sleep(80); await t.idle(); },
    multi: async frames => { await T('touchStart', frames[0].slice(0, 1)); for (let i = 2; i <= frames[0].length; i++) await T('touchStart', frames[0].slice(0, i)); for (const f of frames.slice(1)) { await T('touchMove', f); await t.sleep(16); } await T('touchEnd', []); await t.sleep(250); },
    tap: async (x, y) => t.drag([[x, y]]), T, key: async k => { await p.locator(`[data-k=${k}]`).click(); await t.sleep(130); }, btn: async l => { await p.getByRole('button', { name: l, exact: true }).first().click(); await t.sleep(120); }, tool: async k => { await p.evaluate(k => app.K.setTool(k), k); await t.sleep(60); },
    ev: (f, a) => p.evaluate(f, a), shot: n => p.screenshot({ path: `${OUT}/${name}-${n}.png` }),
    /** colour of the flattened texture under a screen point */
    at: (x, y) => p.evaluate(([x, y]) => { const c = app.K.pickColor(x, y); return c && c.map(v => Math.round(v * 255)); }, [x, y]),
    ok: (c, m, x = '') => { if (!c) fails++; console.log(`${c ? 'ok  ' : 'FAIL'} ${name}: ${m}`, c ? '' : JSON.stringify(x)); }, near: (a, b, e = 4) => !!a && a.every((v, i) => Math.abs(v - b[i]) <= e),
    end: async () => { t.ok(!errs.length, 'no console errors', [...new Set(errs)].slice(0, 4)); await b.close(); srv.close(); return fails; },
  }; return t;
};
exports.line = (a, b, n = 14) => Array.from({ length: n + 1 }, (_, i) => [a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n]); exports.OUT = OUT;
