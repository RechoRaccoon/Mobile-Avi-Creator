// Touch input and every tool. One finger on the model uses the tool, one finger beside it orbits,
// two fingers pan and zoom, three fingers orbit. Two-finger tap undoes, three-finger tap redoes.
import { gl, texture } from './gl.js';
import * as G from './engine.js';
import { E } from './engine.js';
import * as D from './doc.js';
import { S, H, say, curTex, curLayer, redraw, changed } from './doc.js';
import * as View from './view.js';
import { V, cam, LOOK } from './view.js';
import { add, sub, mul, mad, dot, cross, norm, len, dist, lerp, clamp, hex } from './math.js';

export const T = {
  tool: 'brush', color: [0.9, 0.15, 0.25], color2: [1, 1, 1],
  brush: { size: 0.012, opacity: 1, flow: 1, hardness: 1, spacing: 0.15, tip: '', angle: 0, follow: false, jSize: 0, jAngle: 0, scatter: 0, stab: 0.3, string: 0, pressure: true, lock: false },
  erase: { size: 0.02, opacity: 1, flow: 1, hardness: 1 }, smudge: { size: 0.02, opacity: 0.7, hardness: 0.3, mode: 'smudge' },
  fill: { mode: 'poly', tol: 0.12, erase: false, radial: false, fade: false }, select: { mode: 'linked', sub: false, through: false, delim: { uv: false, sharp: false, material: false, normal: false } },
  path: { size: 0.006, hardness: 1, opacity: 1, tip: '', spacing: 0.2, taper: 0 }, sym: false, stencil: null, stencilMode: 'brush', auto: true, twoOrbit: false, fingerNav: false,
};
const KEEP = Object.keys(T);
export function loadPrefs() { try { const o = JSON.parse(localStorage.getItem('tools') || '{}'); for (const k of KEEP) if (k in o) T[k] = o[k] && typeof o[k] === 'object' && !Array.isArray(o[k]) ? { ...T[k], ...o[k] } : o[k]; Object.assign(LOOK, JSON.parse(localStorage.getItem('look') || '{}')); } catch { } T.stencil = null; }
export function savePrefs() { try { localStorage.setItem('tools', JSON.stringify(Object.fromEntries(KEEP.map(k => [k, T[k]])))); localStorage.setItem('look', JSON.stringify(LOOK)); } catch { } }
export const ui = { hud() { }, sizeBy() { }, sizeText() { return ''; }, stencil() { }, stencilMoved() { }, overlay: null, haptic() { }, canvasDown() { }, toolChanged() { }, ring: null, refAt() { return null; }, refMatrix() { } };
export const opts = () => T.tool === 'erase' ? T.erase : T.tool === 'smudge' ? T.smudge : T.tool === 'path' ? T.path : T.brush;
export const radius = o => (o || opts()).size * S.model.size;

/* ---------- brush tips ---------- */
const TIPN = 128; export const TIPS = {
  square: (x, y) => Math.max(Math.abs(x), Math.abs(y)) < 0.72 ? 1 : 0,
  chalk: (x, y, r) => Math.hypot(x, y) < 0.85 + r() * 0.12 && r() > 0.28 + Math.hypot(x, y) * 0.35 ? 1 : 0,
  splat: null, spray: (x, y, r) => r() > 0.93 + 0.06 * Math.hypot(x, y) && Math.hypot(x, y) < 0.95 ? 1 : 0,
  bristle: (x, y) => Math.hypot(x, y) < 0.9 ? clamp(Math.sin(y * 38 + Math.sin(y * 91) * 2) * 0.9 + 0.35) : 0,
  star: (x, y) => { const a = Math.atan2(x, y), k = Math.PI / 5, m = Math.abs(((a % (2 * k)) + 3 * k) % (2 * k) - k); return Math.hypot(x, y) < 0.38 / Math.cos(k - m) * lerp(1, 0.98, m) * (1 + (1 - m / k) * -0.02) + (k - (k - m)) * 0.75 * 0.95 ? 1 : 0; },
  heart: (x, y) => { const X = x * 1.25, Y = y * 1.25 + 0.12; return (X * X + Y * Y - 0.6) ** 3 - 1.3 * X * X * Y * Y * Y < 0 ? 1 : 0; },
  leaf: (x, y) => Math.abs(y) < 0.38 * Math.cos(x * 1.6) && Math.abs(x) < 0.95 ? 1 : 0, dash: (x, y) => Math.abs(x) < 0.8 && Math.abs(y) < 0.22 ? 1 : 0, ring: (x, y) => { const d = Math.hypot(x, y); return d < 0.9 && d > 0.62 ? 1 : 0; },
};
{ const c = [[0, 0, 0.42]]; let s = 7; const r = () => (s = s * 16807 % 2147483647) / 2147483647; for (let i = 0; i < 26; i++) { const a = r() * 6.283, d = 0.35 + r() * 0.55; c.push([Math.cos(a) * d, Math.sin(a) * d, 0.02 + r() * 0.13 * (1.2 - d)]); } TIPS.splat = (x, y) => c.some(([a, b, q]) => Math.hypot(x - a, y - b) < q) ? 1 : 0; }
export function tipPixels(name, n = TIPN) { let s = 1234; const r = () => (s = s * 16807 % 2147483647) / 2147483647, o = new Uint8Array(n * n), k = 3; for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) { let v = 0; for (let j = 0; j < k; j++) for (let i = 0; i < k; i++) v += TIPS[name]((x + (i + 0.5) / k) / n * 2 - 1, (y + (j + 0.5) / k) / n * 2 - 1, r); o[y * n + x] = v / k / k * 255; } return o; }
const tipTex = {}; export function makeTip(id, data, n) { const t = texture(n, n, gl.R8, { linear: true, levels: Math.log2(n) + 1 | 0 }); gl.bindTexture(gl.TEXTURE_2D, t); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, n, gl.RED, gl.UNSIGNED_BYTE, data); gl.generateMipmap(gl.TEXTURE_2D); return tipTex[id] = t; }
D.tips.get = id => !id ? null : tipTex[id] || (TIPS[id] ? makeTip(id, tipPixels(id), TIPN) : null);

/* ---------- strokes ---------- */
let stroke = null, lastPaint = null; // where the last stroke ended, for Shift lines
const density = tx => { const c = D.ctxOf(tx), m = S.model; let a = 0, b = 0; for (const t of c.tris()) { const s = c.st[m.triMat[t]], q = [0, 1, 2].map(k => m.idx[t * 3 + k]), x = i => m.uv[q[i] * 2] * s[0] * tx.w / tx.h, y = i => m.uv[q[i] * 2 + 1] * s[1]; a += Math.abs((x(1) - x(0)) * (y(2) - y(0)) - (x(2) - x(0)) * (y(1) - y(0))); b += len(m.faceCross(t)); } return Math.sqrt(a / (b || 1)) || 1; };
/** The layer or mask a tool will write to. Painting on something without pixels adds a paint layer above it. */
function targetLayer(kind) {
  let l = curLayer(); if (!l) return D.addLayer('paint'); if (S.onMask && l.mask) return l;
  if (l.type === 'paint') { if (!l.visible) { say.toast('Layer is hidden'); return null; } return l; }
  if (kind === 'erase') { say.toast('Pick a paint layer'); return null; } return D.addLayer('paint');
}
export function matAt(h) { return S.model.triMat[h.tri]; }
async function openTarget(st, hit, kind) {
  if (!hit.uvOnly && T.auto) { const id = D.texFor(matAt(hit)); if (id !== S.txId || S.mat !== matAt(hit)) await D.setTexture(id, matAt(hit)); }
  const tx = curTex(); if (!D.ready(tx)) { say.busy('Load'); try { await D.ensure(tx); } finally { say.done(); } }
  if (st.cancelled) return false; H.begin(); const l = targetLayer(kind); if (!l) { H.end(); return false; }
  st.tx = tx; st.l = l; st.mask = S.onMask && !!l.mask; st.px = E.px.get(st.mask ? l.mask.px : l.px); st.ctx = D.ctxOf(tx); st.tiles = new Set(); st.flat = V.uvMode;
  if (st.flat) { st.ctx.flat = true; if (S.model.selCount) st.ctx.flatSel = S.model.selected().filter(t => st.ctx.st[S.model.triMat[t]]); }
  return true;
}
const flatVP = () => { const a = View.asp(), s = View.uvScale(), x = 2 * s / V.w, y = 2 * s / V.h; return [x, 0, 0, 0, 0, y, 0, 0, 0, 0, 1, 0, -cam.uv.x * a * x, -cam.uv.y * y, 0, 1]; };
function look(st) { if (st.flat) return { vp: flatVP(), near: 0.1, far: 10, depth: E.white, dir: [0, 0, 1], flat: true }; return View.strokeView(); }
const colorHist = () => { const p = S.p, c = hex(T.color); p.colors = [c, ...(p.colors || []).filter(x => x !== c)].slice(0, 40); };

async function brushStart(x, y, pr, hit, kind) {
  const o = opts(), st = stroke = { kind, raw: [], pos: [x, y], hist: [], curve: [], ended: false, ready: false, start: performance.now(), sx: x, sy: y, moved: 0, o, last: null, acc: 0 }; feed(st, x, y, pr);
  if (kind === 'clone' && !T.cloneSrc) { T.cloneSrc = hit.p; ui.haptic(); say.toast('Source set'); stroke = null; return; }
  try { if (!await openTarget(st, hit, kind)) { if (stroke === st) stroke = null; return; } } catch (e) { if (stroke === st) stroke = null; say.toast(e.message); return; }
  st.view = look(st); st.br = { hardness: o.hardness ?? 1, tip: D.tips.get(o.tip) }; st.r = st.flat ? radius(o) * density(st.tx) : radius(o);
  if (kind === 'smudge') { st.ready = true; st.recorded = new Set(); return; }
  if (kind === 'brush' && T.stencil) { const r = S.p.refs.find(r => r.id === T.stencil); if (r) st.br.project = { vp: st.view.vp, m: ui.refMatrix(r), tex: await D.imageTex(r.img) }; }
  if (kind === 'clone') { const s = View.project(T.cloneSrc); if (!s || st.flat) { stroke = null; H.end(); return; } st.br.project = { vp: st.view.vp, m: [1, 0, 0, 0, 1, 0, (s[0] - x) / V.w, -(s[1] - y) / V.h, 1], tex: st.view.color }; }
  if (st.cancelled) return;
  const st3 = kind === 'blur'; G.strokeBegin(st.tx.w, st.tx.h, !!st.br.project || st3, st3 ? S.stacks.get(st.tx.id).comp : null);
  S.stroke = st.live = { tx: st.tx.id, layer: st.l.id, sm: st3 ? 3 : kind === 'erase' && !st.mask ? 2 : 1, mask: st.mask, maskValue: kind === 'erase' ? 0 : lum(T.color), opacity: o.opacity, color: T.color, useCol: !!st.br.project, lock: !!o.lock && !st.mask, blurR: 1 + 3 * o.opacity };
  if (st3) st.live.opacity = 1; st.ready = true;
}
const lum = c => c[0] * 0.3 + c[1] * 0.59 + c[2] * 0.11;
function feed(st, x, y, pr) { // stabilizer: pulled string, then a moving average
  const b = T.brush, L = b.string * 90; st.rawPos = [x, y, pr];
  if (L > 0) { const dx = x - st.pos[0], dy = y - st.pos[1], d = Math.hypot(dx, dy); if (d > L) st.pos = [x - dx / d * L, y - dy / d * L]; } else st.pos = [x, y];
  st.hist.push([...st.pos, pr]); const n = 1 + Math.round(b.stab * b.stab * 46); while (st.hist.length > n) st.hist.shift();
  const m = [0, 0, 0]; for (const h of st.hist) for (let k = 0; k < 3; k++) m[k] += h[k] / st.hist.length; st.raw.push(m);
}
function dabsAt(st, x, y, pr, out) {
  const hit = View.pick(x, y); if (!hit || (!hit.uvOnly && !st.ctx.st[S.model.triMat[hit.tri]])) { st.last = null; return; }
  const o = st.o, press = o.pressure && pr > 0 ? pr : 1; let r = st.r * press; const n = hit.n, sweep = !st.br.tip && (o.flow ?? 1) >= 1 && !(o.jSize > 0) && !(o.scatter > 0) && st.kind !== 'smudge' && (o.spacing ?? 0) <= 0.5;
  st.cursor = { p: hit.p, r, n };
  const facing = st.flat ? 1 : Math.max(0.15, Math.abs(dot(n, norm(sub(V.eye, hit.p))))), near = st.last && dist(st.last.p, hit.p) < Math.max(r * 1.2, 8 * st.stepWorld(hit.p) / facing) && dot(st.last.n, n) > -0.2;
  if (sweep) { out.push(near ? { a: st.last.p, b: hit.p, ra: st.last.r, rb: r, n, tri: hit.tri, occ: true } : { a: hit.p, b: hit.p, ra: r, rb: r, n, tri: hit.tri, occ: true }); st.last = { p: hit.p, n, r, x, y }; return; }
  if (!near) { st.acc = 0; out.push(dab(st, hit, r, null, x, y)); st.last = { p: hit.p, n, r, x, y }; return; }
  const d = dist(st.last.p, hit.p); st.acc += d; const gap = Math.max(r * 2 * (st.kind === 'smudge' ? 0.12 : o.spacing ?? 0.15), S.model.size * 1e-5) * (st.flat ? 1 : 1);
  if (st.acc >= gap) { st.acc = 0; out.push(dab(st, hit, r, st.from ? sub(hit.p, st.from) : null, x, y)); st.from = hit.p; }
  st.last = { p: hit.p, n, r, x, y };
}
function dab(st, hit, r, dir, x, y) {
  const o = st.o, n = hit.n, R = st.flat ? [1, 0, 0] : V.right, base = o.follow && dir && len(dir) > 1e-9 ? dir : R; let t = norm(sub(base, mul(n, dot(base, n)))); if (len(t) < 0.5) t = norm(cross([0, 1, 0], n));
  const a = (o.angle || 0) * Math.PI / 180 + (Math.random() - 0.5) * 6.283 * (o.jAngle || 0), b = cross(n, t); t = norm(add(mul(t, Math.cos(a)), mul(b, Math.sin(a)))); let p = hit.p;
  if (o.scatter > 0) p = add(p, add(mul(t, (Math.random() * 2 - 1) * r * 2 * o.scatter), mul(b, (Math.random() * 2 - 1) * r * 2 * o.scatter)));
  r *= 1 - Math.random() * (o.jSize || 0); return { a: p, b: p, ra: r, rb: r, n, t, flow: o.flow ?? 1, tri: hit.tri, occ: true, x, y };
}
function walk(st) { // smoothed points -> quadratic curve -> evenly stepped surface hits
  const out = []; st.stepWorld ||= p => st.flat ? 4 / View.uvScale() : 4 / View.pxPerUnit(p); const px = st.flat ? st.r * View.uvScale() : st.r * View.pxPerUnit(st.last?.p || st.cursor?.p || S.model.center), step = clamp(px * 0.25, 1.2, 7);
  const line = (a, c, b) => { const L = Math.hypot(c[0] - a[0], c[1] - a[1]) + Math.hypot(b[0] - c[0], b[1] - c[1]), n = Math.min(400, Math.ceil(L / step)); for (let i = 1; i <= n; i++) { const t = i / n, u = 1 - t, q = k => u * u * a[k] + 2 * u * t * c[k] + t * t * b[k]; dabsAt(st, q(0), q(1), q(2), out); } };
  for (const p of st.raw) {
    const l = st.tail; if (!l) { st.tail = p; st.mid = p; dabsAt(st, p[0], p[1], p[2], out); continue; } if (Math.hypot(p[0] - l[0], p[1] - l[1]) < 0.4) continue;
    const m = [(l[0] + p[0]) / 2, (l[1] + p[1]) / 2, (l[2] + p[2]) / 2]; line(st.mid, l, m); st.mid = m; st.tail = p;
  }
  st.raw.length = 0; if (st.ended && st.tail && st.mid !== st.tail) { line(st.mid, st.tail, st.tail); st.mid = st.tail; } return out;
}
function strokeTick() {
  const st = stroke; if (!st || !st.ready) return;
  if (!st.ended && !st.fed && st.hist.length) feed(st, ...st.rawPos); st.fed = false; // keep catching up while the finger rests
  if (st.ended && !st.flushed) { st.flushed = true; const s = T.brush.string; T.brush.string = 0; for (let i = 0, n = st.hist.length; i < n; i++) feed(st, ...st.rawPos); T.brush.string = s; }
  let dabs = walk(st); if (dabs.length) { if (st.kind === 'smudge') smudgeDabs(st, dabs); else { const all = T.sym && !st.flat ? dabs.concat(dabs.map(D.mirrorDab)) : dabs, touched = G.strokeDabs(st.ctx, all, st.br, st.view, st.tiles); G.composite(st.tx, S.stacks.get(st.tx.id), touched, st.live); } redraw(); ui.dirty = true; }
  if (st.ended) strokeEnd(st); else if (dabs.length) ui.strokeFrame?.();
}
function smudgeDabs(st, dabs) {
  const stack = S.stacks.get(st.tx.id); if (st.flat) return;
  for (const d of dabs) {
    const p = st.prev; st.prev = d; if (!p || st.mask) continue; View.captureTo(st.view.color, null);
    const m = G.smudge(st.ctx, st.px, d, st.view.color, [(d.x - p.x) / V.w, -(d.y - p.y) / V.h], clamp(st.o.opacity, 0, 0.97), st.o.hardness ?? 0.3, st.view, st.tiles, tiles => { const n = new Set([...tiles].filter(t => !st.recorded.has(t))); if (n.size) { H.push(D.recordPx(st.tx, st.px, n)); for (const t of st.px.tilesOf(storage(st.px, n))) st.recorded.add(t); } });
    if (m.size) G.composite(st.tx, stack, m, null);
  }
}
const storage = (px, tiles) => { const o = px.dirty; px.dirty = new Set(); px.touch(tiles); const r = px.dirty; px.dirty = o; return r; };
function strokeEnd(st) {
  stroke = null; S.stroke = null; if (st.cursor) lastPaint = { p: st.cursor.p, flat: st.flat };
  if (st.live) { if (st.tiles.size) { H.push(D.recordPx(st.tx, st.px, st.tiles)); G.bake(st.px, st.tiles, st.live, S.stacks.get(st.tx.id)); G.composite(st.tx, S.stacks.get(st.tx.id), st.tiles, null); if (st.kind === 'brush' && !st.br.project) colorHist(); } }
  H.end(); D.touch(); changed();
}
function strokeCancel() {
  const st = stroke; if (!st) return; stroke = null; S.stroke = null; st.cancelled = true;
  if (st.kind === 'smudge') { const n = H.group?.length; H.end(); if (n) H.run(-1); return; }
  if (st.ready || st.tx) { const g = H.group; H.group = null; if (g?.length) { H.list.length = H.at; H.list.push(g); H.at++; H.run(-1); } if (st.tiles?.size) G.composite(st.tx, S.stacks.get(st.tx.id), st.tiles, null); } redraw();
}

/* ---------- fill ---------- */
export function trisFor(mode, tri) {
  const m = S.model; if (mode === 'poly') return m.polygon(tri); if (mode === 'linked') return m.linked(tri, T.select.delim); if (mode === 'island') return m.linked(tri, { uv: true, material: true });
  const c = D.ctxOf(curTex()); return c.tris();
}
async function oneShot(hit, kind, run) { // open the target, draw into the stroke buffer, bake
  const st = {}; if (!await openTarget(st, hit, kind)) return; const flat = st.flat; if (flat) { st.ctx.flat = false; st.flat = false; }
  G.strokeBegin(st.tx.w, st.tx.h, !!st.useCol || run.length > 1); const live = { sm: kind === 'erase' && !st.mask ? 2 : 1, mask: st.mask, maskValue: kind === 'erase' ? 0 : lum(T.color), opacity: T.brush.opacity, color: T.color, useCol: run.length > 1, lock: T.brush.lock && !st.mask };
  await run(st, live); if (st.tiles.size) { H.push(D.recordPx(st.tx, st.px, st.tiles)); G.bake(st.px, st.tiles, live, S.stacks.get(st.tx.id)); D.refresh(st.tx, st.tiles); if (kind !== 'erase') colorHist(); ui.haptic(); } H.end(); changed();
}
let fillBusy = false, fillSeen = null;
export async function fillAt(hit, dragging) {
  if (fillBusy) return; const f = T.fill, tri = hit.uvOnly ? View.pickUV(...hit.uv) : hit.tri; if (tri < 0 && f.mode !== 'color') return; if (f.mode === 'poly') { const p = S.model.poly[tri]; if (dragging && fillSeen?.has(p)) return; (fillSeen ||= new Set()).add(p); }
  fillBusy = true; const kind = f.erase ? 'erase' : 'brush';
  try {
    if (hit.uvOnly && tri >= 0 && f.mode !== 'color') hit = { ...hit, tri };
    await oneShot(hit, kind, async st => {
      if (f.mode === 'color') return flood(st, hit);
      let list = trisFor(f.mode, tri).filter(st.ctx.accepts); G.strokeFill(st.ctx, list, st.tiles);
      if (T.sym && f.mode !== 'material') { const c = S.model.surface(tri, 1 / 3, 1 / 3, 1 / 3, null, 0), i = S.model.idx, P = [0, 1, 2].map(k => S.model.P(i[tri * 3 + k])), q = [0, 1, 2].map(k => (P[0][k] + P[1][k] + P[2][k]) / 3), h = S.model.closest([-q[0], q[1], q[2]], S.model.size * 0.01); if (h && c) G.strokeFill(st.ctx, trisFor(f.mode, h.tri).filter(st.ctx.accepts), st.tiles); }
    });
  } finally { fillBusy = false; }
}
function flood(st, hit) { // paint bucket: similar colour connected in the texture
  const { w, h } = st.tx, stack = S.stacks.get(st.tx.id), px = G.readAll(stack.comp, w, h), out = new Uint8Array(w * h), c = st.ctx, uv = hit.uvOnly ? hit.uv : [hit.uv[0] * c.st[matAt(hit)][0] + c.st[matAt(hit)][2], hit.uv[1] * c.st[matAt(hit)][1] + c.st[matAt(hit)][3]], fr = x => x - Math.floor(x);
  const X = Math.min(w - 1, fr(uv[0]) * w | 0), Y = Math.min(h - 1, fr(uv[1]) * h | 0), s = (Y * w + X) * 4, R = px[s], Gc = px[s + 1], B = px[s + 2], tol = (T.fill.tol * 441) ** 2 + 1; const ok = i => !out[i] && (px[i * 4] - R) ** 2 + (px[i * 4 + 1] - Gc) ** 2 + (px[i * 4 + 2] - B) ** 2 <= tol;
  const q = [Y * w + X]; let x0 = X, x1 = X, y0 = Y, y1 = Y; if (!ok(q[0])) return;
  const run = () => { while (q.length) { let i = q.pop(); if (!ok(i)) continue; const y = i / w | 0, r = y * w; let a = i, b = i; while (a > r && ok(a - 1)) a--; while (b < r + w - 1 && ok(b + 1)) b++; x0 = Math.min(x0, a - r); x1 = Math.max(x1, b - r); y0 = Math.min(y0, y); y1 = Math.max(y1, y); let u = false, d = false; for (let k = a; k <= b; k++) { out[k] = 255; if (y > 0) { const n = ok(k - w); if (n && !u) q.push(k - w); u = n; } if (y < h - 1) { const n = ok(k + w); if (n && !d) q.push(k + w); d = n; } } } };
  // hop over UV seams: wherever a filled texel touches a seam, continue on the other side of it
  const seams = uvSeams(c, w, h); run(); for (let again = true; again;) { again = false; for (let i = 0; i < seams.length; i += 2) { const A = seams[i], B = seams[i + 1]; if (out[A] && ok(B)) q.push(B); else if (out[B] && ok(A)) q.push(A); else continue; run(); again = true; } }
  if (S.model.selCount) { G.strokeFill(c, S.model.selected().filter(c.accepts), new Set()); const sel = readMask(w, h); for (let i = 0; i < out.length; i++) if (!sel[i * 4]) out[i] = 0; }
  G.markUV(st.tiles, w, h, x0 / w, y0 / h, (x1 + 1) / w, (y1 + 1) / h); G.strokeMaskUpload(w, h, out, st.tiles);
}
/** Pairs of texels that touch on the model but not in the texture. */
function uvSeams(c, w, h) {
  const m = S.model, o = [], fr = x => x - Math.floor(x), uv = i => { const t = i / 3 | 0, s = c.st[m.triMat[t]], v = m.idx[i]; return [m.uv[v * 2] * s[0] + s[2], m.uv[v * 2 + 1] * s[1] + s[3]]; }, nx = e => e - e % 3 + (e + 1) % 3, pv = e => e - e % 3 + (e + 2) % 3;
  for (let e = 0; e < m.idx.length; e++) {
    if (!c.accepts(e / 3 | 0)) continue; for (let f = m.ring[e]; f !== e; f = m.ring[f]) {
      if (f < e || !c.accepts(f / 3 | 0) || !m.blocked(e, f, { uv: true })) continue; const flip = m.w[m.idx[e]] === m.w[m.idx[f]], a = uv(e), b = uv(nx(e)), p = uv(pv(e)); let x = uv(nx(f)), y = uv(f); const q = uv(pv(f)); if (flip) [x, y] = [y, x];
      const n = clamp(Math.ceil(Math.hypot((b[0] - a[0]) * w, (b[1] - a[1]) * h) / 1.5), 1, 400), at = (A, B, C, t) => { const u = A[0] + (B[0] - A[0]) * t, v = A[1] + (B[1] - A[1]) * t, l = Math.hypot((C[0] - u) * w, (C[1] - v) * h) || 1, k = Math.min(0.5, 1.2 / l); return Math.min(h - 1, fr(v + (C[1] - v) * k) * h | 0) * w + Math.min(w - 1, fr(u + (C[0] - u) * k) * w | 0); };
      for (let i = 0; i < n; i++) { const t = (i + 0.5) / n; o.push(at(a, b, p, t), at(x, y, q, t)); }
    }
  }
  return o;
}
function readMask(w, h) { const t = texture(w, h); G.copyTiles(G.strokeTextures().strokeTex, t, G.allTiles(w, h)); const d = G.readAll(t, w, h); gl.deleteTexture(t); return d; }
let grad = null;
async function gradApply(a, b) {
  const f = T.fill, c0 = [...T.color, 1], c1 = f.fade ? [...T.color, 0] : [...T.color2, 1]; if (dist(a.p, b.p) < S.model.size * 1e-4) return;
  await oneShot(a, 'brush', async (st, live) => { live.maskValue = 1; G.strokeFill(st.ctx, st.ctx.tris().filter(st.ctx.accepts), st.tiles, { a: a.p, b: b.p, c0, c1, radial: f.radial }); });
}
/** Projects a whole reference image onto the visible surface as a decal. */
export async function stampRef(r) {
  if (V.uvMode) return; const h = View.pick(r.x, r.y) || { tri: S.model.triMat.indexOf(S.mat) }; if (h.tri < 0) return; const img = await D.imageTex(r.img);
  await oneShot(h, 'brush', async (st, live) => { st.view = View.strokeView(); live.maskValue = 1; G.strokeProjectAll(st.ctx, st.ctx.tris().filter(st.ctx.accepts), st.tiles, { vp: st.view.vp, m: ui.refMatrix(r), tex: img }, st.view); });
}

/* ---------- select ---------- */
let sel = null;
function selApply(tris) { S.model.select(tris, !T.select.sub); S.geoChanged = true; redraw(); }
function selAt(hit) {
  const s = T.select, tri = hit.uvOnly ? View.pickUV(...hit.uv) : hit.tri; if (tri < 0) return;
  if (s.mode === 'linked') { if (sel.done) return; sel.done = true; selApply(S.model.linked(tri, s.delim)); ui.haptic(); }
  else if (s.mode === 'poly') selApply(S.model.polygon(tri));
  else if (s.mode === 'brush') { const r = radius(T.brush), o = [], m = S.model; if (hit.uvOnly) return selApply(m.polygon(tri)); m.queryBox(hit.p.map(x => x - r), hit.p.map(x => x + r), t => { if (m.hidden[t]) return; const h = m.idx, c = [0, 1, 2].map(k => (m.pos[h[t * 3] * 3 + k] + m.pos[h[t * 3 + 1] * 3 + k] + m.pos[h[t * 3 + 2] * 3 + k]) / 3); if (dist(c, hit.p) < r && dot(norm(m.faceCross(t)), hit.n) > -0.2) o.push(...m.polygon(t)); }); o.push(...m.polygon(tri)); selApply(o); }
}
function selRegion(poly) {
  const m = S.model, o = [], inside = (x, y) => { let c = false; for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) if ((poly[i][1] > y) !== (poly[j][1] > y) && x < (poly[j][0] - poly[i][0]) * (y - poly[i][1]) / (poly[j][1] - poly[i][1]) + poly[i][0]) c = !c; return c; }, cull = View.cullList(), ctx = V.uvMode && D.ctxOf(curTex());
  for (let t = 0; t < m.nt; t++) {
    if (m.hidden[t]) continue; const i = m.idx;
    if (V.uvMode) { const s = ctx.st[m.triMat[t]]; if (!s) continue; let u = 0, v = 0; for (let k = 0; k < 3; k++) { u += (m.uv[i[t * 3 + k] * 2] * s[0] + s[2]) / 3; v += (m.uv[i[t * 3 + k] * 2 + 1] * s[1] + s[3]) / 3; } if (inside(...View.fromUV(u, v))) o.push(t); continue; }
    const c = [0, 1, 2].map(k => (m.pos[i[t * 3] * 3 + k] + m.pos[i[t * 3 + 1] * 3 + k] + m.pos[i[t * 3 + 2] * 3 + k]) / 3), p = View.project(c); if (!p || !inside(p[0], p[1])) continue;
    if (!T.select.through) { const d = norm(sub(c, V.eye)), f = dot(m.faceCross(t), d), q = cull[m.triMat[t]]; if ((q === 2 && f > 0) || (q === 1 && f < 0)) continue; const L = dist(c, V.eye), h = m.raycast(V.eye, d, { cull, max: L - m.size * 0.0015, skip: t }); if (h) continue; } o.push(t);
  }
  selApply(m.wholePolys(o)); ui.haptic();
}
/** What L, H and friends act on when the select tool is out: the part under the mouse. */
export function linkedAtMouse(off) { const h = mouse.over && View.pick(mouse.x, mouse.y); if (!h || h.uvOnly) return; const l = trisFor('linked', h.tri); D.geoEdit(m => { for (const t of l) if (!m.hidden[t]) m.sel[t] = off ? 0 : 1; }); }
export const selOps = {
  all: () => D.geoEdit(m => { for (let t = 0; t < m.nt; t++) m.sel[t] = m.hidden[t] ? 0 : 1; }), none: () => S.model.selCount && D.geoEdit(m => m.sel.fill(0)), invert: () => D.geoEdit(m => { for (let t = 0; t < m.nt; t++) m.sel[t] = m.hidden[t] || m.sel[t] ? 0 : 1; }),
  grow: () => D.geoEdit(m => m.grow(1)), shrink: () => D.geoEdit(m => m.grow(-1)), hide: () => { if (!S.model.selCount) return say.toast('Nothing selected'); D.geoEdit(m => { for (let t = 0; t < m.nt; t++) if (m.sel[t]) { m.hidden[t] = 1; m.sel[t] = 0; } }); },
  isolate: () => { if (!S.model.selCount) return say.toast('Nothing selected'); D.geoEdit(m => { for (let t = 0; t < m.nt; t++) if (!m.sel[t]) m.hidden[t] = 1; else m.sel[t] = 0; }); }, show: () => D.geoEdit(m => { m.sel.fill(0); for (let t = 0; t < m.nt; t++) if (m.hidden[t]) { m.hidden[t] = 0; m.sel[t] = 1; } }),
  hideWhere: (test, on) => D.geoEdit(m => { for (let t = 0; t < m.nt; t++) if (test(t)) { m.hidden[t] = on ? 1 : 0; if (on) m.sel[t] = 0; } }), selectWhere: test => D.geoEdit(m => { for (let t = 0; t < m.nt; t++) m.sel[t] = !m.hidden[t] && test(t) ? 1 : 0; }),
};

/* ---------- path ---------- */
export const P = { i: -1, pt: -1, curves: null, drag: null };
export const pathLayer = () => { const l = curLayer(); return l?.type === 'path' ? l : null; };
export const curPath = () => pathLayer()?.paths[P.i] || null;
export function syncPath(l = pathLayer()) { const tx = curTex(); if (!l || !D.ready(tx)) return; P.curves = null; const px = E.px.get(l.px); px.hash = JSON.stringify(l.paths); D.refresh(tx, D.renderPaths(tx, l)); ui.dirty = true; }
export function pathEdit(f, live) { const l = pathLayer(); if (!l) return; D.edit(() => f(l), live); P.sync = true; P.curves = null; ui.dirty = true; }
const curves = () => { const l = pathLayer(); if (!l) return []; return P.curves ||= l.paths.map(p => D.pathCurve(S.model, p, null)); };
async function pathDown(x, y, hit) {
  const l = pathLayer(), near = (p, r) => { const s = View.project(p); return s && Math.hypot(s[0] - x, s[1] - y) < r; }; P.drag = null;
  if (l) {
    const order = [P.i, ...l.paths.keys()].filter((v, i, a) => v >= 0 && a.indexOf(v) === i);
    for (const i of order) { let b = -1, bd = 24; l.paths[i]?.pts.forEach((q, k) => { const s = View.project(q.p); if (s) { const d = Math.hypot(s[0] - x, s[1] - y); if (d < bd) { bd = d; b = k; } } }); if (b >= 0) { P.i = i; P.pt = b; P.drag = { i, k: b }; ui.haptic(); changed(); return; } }
    for (const i of order) { const c = curves()[i]; if (!c) continue; const j = c.findIndex(q => near(q.p, 12)); if (j >= 0 && l.paths[i].pts.length > 1) { const was = P.i === i; P.i = i; P.pt = -1; if (was) { const k = c[j].seg + 1; pathEdit(l => l.paths[i].pts.splice(k, 0, { p: c[j].p, n: c[j].n, w: c[j].w })); P.pt = k; P.drag = { i, k }; } ui.haptic(); changed(); return; } }
  }
  if (!hit || hit.uvOnly) return; const mi = matAt(hit); if (l && curPath() && !D.ctxOf(curTex()).st[mi]) return say.toast('Other material');
  H.begin(); try { let L = l; if (!L) { const id = T.auto ? D.texFor(mi) : S.txId; if (id !== S.txId || (T.auto && S.mat !== mi)) await D.setTexture(id, mi); if (!D.ready(curTex())) await D.ensure(curTex()); L = pathLayer() || D.addLayer('path', { paths: [] }); P.i = -1; }
    if (P.i < 0 || !L.paths[P.i] || L.paths[P.i].closed) { P.i = L.paths.length; pathEdit(l => l.paths.push({ pts: [], closed: false, color: [...T.color], mirror: T.sym, ...T.path, size: T.path.size * S.model.size, spacing: T.path.spacing })); }
    pathEdit(l => { const p = l.paths[P.i], q = { p: hit.p, n: hit.n, w: 1 }; if (P.pt === 0 && p.pts.length > 1) p.pts.unshift(q); else { p.pts.push(q); P.pt = p.pts.length - 1; } }); P.drag = { i: P.i, k: P.pt }; colorHist(); } finally { H.end(); } ui.haptic();
}
function pathMove(x, y) { const d = P.drag; if (!d) return; const h = View.pick(x, y); if (!h || h.uvOnly) return; if (!D.ctxOf(curTex()).st[matAt(h)]) return; pathEdit(l => { const q = l.paths[d.i].pts[d.k]; q.p = h.p; q.n = h.n; }, true); }

/* ---------- colour picking ---------- */
export function pickColor(x, y) {
  const r = ui.refAt(x, y); if (r) return r; const h = View.pick(x, y); if (!h) return null; let tx = curTex(), uv = h.uv;
  if (!h.uvOnly) { const m = S.p.materials[matAt(h)], p = m.props.find(p => p.tex === S.txId) || D.propOf(m, S.role === 'data' ? 'color' : S.role) || D.propOf(m, 'color'); if (!p) return (m.color || [1, 1, 1]).slice(0, 3); tx = D.tex(p.tex); uv = [uv[0] * p.st[0] + p.st[2], uv[1] * p.st[1] + p.st[3]]; }
  const t = tx && D.shown(tx.id); return t ? G.pixel(t, uv[0], uv[1]).slice(0, 3) : null;
}

/* ---------- input ---------- */
// Hold-to-pick must not fire just because loading a texture kept the finger's movement waiting in the queue.
let frames = 0; const holdTimer = f => { frames = 0; const arm = ms => { const due = performance.now() + ms; clearTimeout(hold); hold = setTimeout(() => { if (performance.now() - due > 60 || frames < 14 || (stroke && !stroke.ready)) return arm(300); f(); }, ms); }; arm(550); return hold; };
const ptr = new Map(); let mode = null, g = null, hold = 0, tap = null; export const input = { get mode() { return mode; }, loupe: null, region: null, get stroke() { return stroke; }, get grad() { return grad; } };
/* Left paints, right orbits, middle pans, the wheel zooms; the rest follows Substance Painter. Alt: left orbits, middle pans, right zooms. Ctrl: right drags size and hardness,
   left drags flow and angle. Shift: left draws a straight line from the last stroke (with Ctrl in 15 degree steps), right turns the light.
   S moves the stencil: left turns, middle moves, right scales it. */
export const mouse = { x: 0, y: 0, over: false, shift: false, ctrl: false, s: false, k: null };
const mouseKind = e => { const b = e.button, st = mouse.s && ui.stencil(); if (st) return ['sturn', 'smove', 'sscale'][b]; if (e.altKey) return ['orbit', 'pan', 'zoom'][b]; if (b === 1) return 'pan'; if (b === 2) return e.ctrlKey || e.metaKey ? 'size' : e.shiftKey ? 'light' : 'orbit'; return (e.ctrlKey || e.metaKey) && !e.shiftKey && ['brush', 'erase', 'smudge'].includes(T.tool) ? 'flow' : null; };
function mouseMove(k, dx, dy) {
  const o = opts();
  if (k === 'pan') pan(dx, dy); else if (k === 'zoom') zoom(Math.exp((dx - dy) * 0.006), mouse.x, mouse.y);
  else if (k === 'size') { ui.sizeBy(Math.exp(dx * 0.01)); if ('hardness' in o) o.hardness = clamp(o.hardness - dy * 0.005); ui.hud(`${ui.sizeText()}  ${Math.round((o.hardness ?? 1) * 100)}%`); }
  else if (k === 'flow') { if ('flow' in o) o.flow = clamp(o.flow + dx * 0.005, 0.01, 1); if ('angle' in o) o.angle = ((o.angle - dy + 540) % 360) - 180; ui.hud(`${Math.round((o.flow ?? 1) * 100)}%  ${Math.round(o.angle || 0)}°`); }
  else if (k === 'light') { LOOK.light = ((LOOK.light + dx * 0.5 + 540) % 360) - 180; LOOK.lightY = clamp(LOOK.lightY - dy * 0.4, -80, 89); redraw(); }
  else if (k[0] === 's') { mouse.used = true; const r = ui.stencil(); if (r) { if (k === 'sturn') r.rot += dx * 0.01; else if (k === 'smove') { r.x += dx; r.y += dy; } else r.w = clamp(r.w * Math.exp((dx - dy) * 0.006), 40, 4000); ui.stencilMoved(); } } ui.dirty = true;
}
/** Screen points of a Shift line from the last stroke to x, y. */
function lineTo(x, y, snap) {
  if (!lastPaint || lastPaint.flat !== V.uvMode || !['brush', 'erase'].includes(T.tool)) return null; const a = V.uvMode ? View.fromUV(lastPaint.p[0] / View.asp(), lastPaint.p[1]) : View.project(lastPaint.p); if (!a) return null;
  if (snap) { const L = Math.hypot(x - a[0], y - a[1]), q = Math.PI / 12, n = Math.round(Math.atan2(y - a[1], x - a[0]) / q) * q, d = L * Math.cos(Math.atan2(y - a[1], x - a[0]) - n); x = a[0] + Math.cos(n) * d; y = a[1] + Math.sin(n) * d; } return [[a[0], a[1]], [x, y]];
}
const start1 = (e, x, y) => {
  const isMouse = e.pointerType === 'mouse'; if (isMouse) { const k = mouseKind(e); if (k === 'orbit') { mode = 'orbit'; return beginNav(); } if (k) { mode = 'mouse'; mouse.k = k; if (k === 'pan' || k === 'zoom') beginNav(); return; } }
  if (isMouse && e.shiftKey) { const l = lineTo(x, y, e.ctrlKey || e.metaKey); if (l) { const hit = View.pick(...l[1]) || View.pick(...l[0]); if (hit) { mode = 'stroke'; brushStart(l[0][0], l[0][1], 1, hit, T.tool); if (stroke) { const b = [l[1][0], l[1][1], 1]; stroke.raw = [[...l[0], 1], b]; stroke.pos = [b[0], b[1]]; stroke.hist = [[...b]]; stroke.rawPos = b; } return; } } }
  const t = T.tool, pr = e.pointerType === 'pen' && T.brush.pressure ? Math.max(0.02, e.pressure) : 1; if (t === 'nav' || (T.fingerNav && e.pointerType === 'touch') || (!isMouse && (x < 14 || x > V.w - 14))) { mode = 'orbit'; return beginNav(); }
  if (t === 'pick') { mode = 'pick'; return loupe(x, y); } if (t === 'select' && (T.select.mode === 'box' || T.select.mode === 'lasso')) { mode = 'region'; input.region = [[x, y]]; return; }
  const hit = View.pick(x, y);
  if (t === 'path' && !V.uvMode) { const l = pathLayer(); const nearH = l && (l.paths.some(p => p.pts.some(q => { const s = View.project(q.p); return s && Math.hypot(s[0] - x, s[1] - y) < 24; }))); if (hit || nearH) { mode = 'path'; tap.path = pathDown(x, y, hit); return; } }
  if (isMouse && (!hit || t === 'path')) { mode = 'wait'; return; } // left never turns the view; a stroke begins once it reaches the model
  if (!hit || t === 'path') { mode = 'orbit'; return beginNav(); }
  if (t === 'select') { mode = 'select'; sel = { snap: D.geoSnap() }; selAt(hit); return; }
  if (t === 'fill') { if (T.fill.mode === 'grad') { mode = 'grad'; grad = { a: hit, b: hit, ax: x, ay: y, bx: x, by: y }; return; } mode = 'fill'; fillSeen = null; tap.hit = hit; return; }
  mode = 'stroke'; brushStart(x, y, pr, hit, t === 'smudge' ? T.smudge.mode : t); if (t === 'brush' && !isMouse) hold = holdTimer(() => { if (mode === 'stroke' && ptr.size === 1 && tap && tap.move < 3.5) { strokeCancel(); mode = 'pick'; ui.haptic(); loupe(tap.x, tap.y); } });
};
function loupe(x, y) { const c = pickColor(x, y); input.loupe = { x, y, c: c || input.loupe?.c || T.color }; ui.dirty = true; }
function beginNav() { cam.vy = cam.vp = 0; if (S.model && !V.uvMode) { View.updateCam(); const h = View.pick(V.w / 2, V.h / 2); if (h) { cam.dist = Math.max(dist(h.p, V.eye), S.model.size * 0.002); cam.target = h.p.map((c, i) => V.eye[i] - V.dir[i] * cam.dist); } else { const d = dot(sub(V.eye, S.model.center), V.dir); if (d > 0) { cam.dist = d; cam.target = mad(V.eye, V.dir, -d); } } View.setPivot(LOOK.pivotPoint && h ? h.p : null); } }
const cen = () => { let x = 0, y = 0; for (const p of ptr.values()) { x += p.x; y += p.y; } return [x / ptr.size, y / ptr.size]; };
const spread = () => { const c = cen(); let d = 0; for (const p of ptr.values()) d += Math.hypot(p.x - c[0], p.y - c[1]); return d / ptr.size; };
const resetG = () => { g = { c: cen(), s: spread(), n: ptr.size }; };
export function orbit(dx, dy) { View.turn(cam.yaw - dx * 0.0085, clamp(cam.pitch + dy * 0.0085, -1.55, 1.55)); ui.dirty = true; }
function pan(dx, dy) { if (V.uvMode) { const s = View.uvScale(); cam.uv.x -= dx / (s * View.asp()); cam.uv.y += dy / s; } else { const k = 1 / View.pxPerUnit(cam.target); cam.target = add(cam.target, add(mul(V.right, -dx * k), mul(V.up, dy * k))); } redraw(); ui.dirty = true; }
export function zoom(k, x, y) {
  if (V.uvMode) { const a = View.toUV(x, y); cam.uv.z = clamp(cam.uv.z * k, 0.3, 80); const b = View.toUV(x, y); cam.uv.x += a[0] - b[0]; cam.uv.y += a[1] - b[1]; }
  else { const s = S.model.size, d = clamp(cam.dist / k, s * 0.004, s * 6), q = d / cam.dist, u = 1 / View.pxPerUnit(cam.target), p = add(cam.target, add(mul(V.right, (x - V.w / 2) * u), mul(V.up, (V.h / 2 - y) * u))); cam.target = add(p, mul(sub(cam.target, p), q)); cam.dist = d; } redraw(); ui.dirty = true;
}
function down(e) {
  if (!S.model) return; ui.canvasDown(); try { V.canvas.setPointerCapture(e.pointerId); } catch { } const x = e.offsetX, y = e.offsetY; ptr.set(e.pointerId, { x, y, px: x, py: y }); clearTimeout(hold);
  if (ptr.size === 1) { tap = { t: performance.now(), n: 1, move: 0, x, y }; mode = null; if (e.pointerType === 'mouse') { e.preventDefault(); mouse.x = x; mouse.y = y; } if (S.busy) { mode = 'orbit'; return beginNav(); } start1(e, x, y); return; }
  tap.n = Math.max(tap.n, ptr.size);
  if (ptr.size === 2 && mode !== 'nav') { // a second finger turns whatever just started into navigation
    const fresh = performance.now() - tap.t < 260 || tap.move < 10;
    if (mode === 'stroke') { if (fresh) strokeCancel(); else if (stroke) stroke.ended = true; } else if (mode === 'select') { if (fresh) { S.model.sel = sel.snap.sel; S.model.recount(); S.geoChanged = true; } else commitSel(); } else if (mode === 'path') { D.commit(); P.drag = null; if (fresh) tap.path?.then(() => H.run(-1)); } input.region = null; input.loupe = null; grad = null; mode = 'nav'; beginNav();
  } resetG();
}
function commitSel() { const b = D.geoSnap(); H.push({ t: 'geo', a: sel.snap, b, bytes: b.sel.length * 4 }); sel = null; }
function move(e) {
  const x = e.offsetX, y = e.offsetY; if (e.pointerType !== 'touch') { if (!(mode === 'mouse' && mouse.k !== 'pan')) { mouse.x = x; mouse.y = y; } mouse.over = true; mouse.shift = e.shiftKey; mouse.ctrl = e.ctrlKey || e.metaKey; ui.dirty = true; }
  const p = ptr.get(e.pointerId); if (!p) return; tap.move = Math.max(tap.move, Math.hypot(x - tap.x, y - tap.y)); const dx = x - p.x, dy = y - p.y;
  if (mode === 'stroke' && stroke) { const ev = e.getCoalescedEvents?.() || [], pen = e.pointerType === 'pen' && T.brush.pressure; for (const c of ev.length ? ev : [e]) if (!stroke.ended) { feed(stroke, c.offsetX ?? x, c.offsetY ?? y, pen ? Math.max(0.02, c.pressure) : 1); stroke.fed = true; } p.x = x; p.y = y; return; }
  p.x = x; p.y = y;
  if (mode === 'wait') { if (['brush', 'erase', 'smudge'].includes(T.tool) && View.pick(x, y)) start1(e, x, y); return; }
  if (mode === 'mouse') return mouseMove(mouse.k, dx, dy);
  if (mode === 'orbit') { if (V.uvMode) pan(dx, dy); else { orbit(dx, dy); const k = 0.6; cam.vy = lerp(cam.vy, dx, k); cam.vp = lerp(cam.vp, dy, k); cam.vt = performance.now(); } }
  else if (mode === 'nav' && ptr.size >= 2) { const c = cen(), s = spread(), mx = c[0] - g.c[0], my = c[1] - g.c[1]; if (g.n === ptr.size && tap.move > 5) { if (V.uvMode || (ptr.size === 2) !== T.twoOrbit) pan(mx, my); else orbit(mx, my); if (g.s > 8 && ptr.size === 2) zoom(s / g.s, c[0], c[1]); } resetG(); }
  else if (mode === 'pick') loupe(x, y); else if (mode === 'region') { if (T.select.mode === 'lasso') input.region.push([x, y]); else input.region = [input.region[0], [x, input.region[0][1]], [x, y], [input.region[0][0], y]]; ui.dirty = true; }
  else if (mode === 'select') { const h = View.pick(x, y); if (h) selAt(h); } else if (mode === 'fill' && T.fill.mode === 'poly' && tap.move > 8) { if (tap.hit) { fillAt(tap.hit, true); tap.hit = null; } const h = View.pick(x, y); if (h) fillAt(h, true); }
  else if (mode === 'grad') { const h = View.pick(x, y); if (h) grad.b = h; grad.bx = x; grad.by = y; ui.dirty = true; } else if (mode === 'path') pathMove(x, y);
}
function up(e) {
  if (!ptr.has(e.pointerId)) return; ptr.delete(e.pointerId); clearTimeout(hold); if (ptr.size) { if (mode === 'nav') resetG(); return; }
  const quick = performance.now() - tap.t < 320 && tap.move < 12, m = mode; mode = null;
  if (m === 'mouse') { ui.hud(''); savePrefs(); ui.toolChanged(); if (mouse.k[0] === 's') D.touch(); mouse.k = null; }
  else if (m === 'nav') { if (quick) { H.run(tap.n >= 3 ? 1 : -1); ui.haptic(); } } else if (m === 'stroke') { if (stroke) { if (e.type === 'pointercancel') strokeCancel(); else stroke.ended = true; } }
  else if (m === 'pick') { if (input.loupe) { T.color = input.loupe.c.slice(0, 3); input.loupe = null; ui.haptic(); ui.picked?.(); } } else if (m === 'region') { const r = input.region; input.region = null; if (r && r.length > 2) { sel = { snap: D.geoSnap() }; selRegion(r); commitSel(); } else if (quick) selOps.none(); }
  else if (m === 'select') commitSel(); else if (m === 'fill') { if (tap.hit) fillAt(tap.hit); } else if (m === 'grad') { const q = grad; grad = null; if (q) gradApply(q.a, q.b); } else if (m === 'path') { D.commit(); P.drag = null; }
  if (m === 'orbit' && performance.now() - (cam.vt || 0) > 60) cam.vy = cam.vp = 0; ui.dirty = true; changed();
}
export function initInput(c) {
  c.addEventListener('pointerdown', down); c.addEventListener('pointermove', move); for (const n of ['pointerup', 'pointercancel']) c.addEventListener(n, up); c.addEventListener('touchstart', e => e.preventDefault(), { passive: false }); /* no touch slop: the first pixels of a stroke count */ c.addEventListener('contextmenu', e => e.preventDefault());
  c.addEventListener('pointerleave', () => { mouse.over = false; ui.dirty = true; });
  c.addEventListener('wheel', e => { e.preventDefault(); if (S.model) zoom(Math.exp(-clamp(e.deltaY * (e.deltaMode === 1 ? 33 : 1), -300, 300) * 0.0012), e.offsetX, e.offsetY); }, { passive: false });
}
export function tick() {
  frames++;
  strokeTick(); if (P.sync && !S.stroke) { P.sync = false; syncPath(); }
  if (!ptr.size && (Math.abs(cam.vy) > 0.05 || Math.abs(cam.vp) > 0.05)) { orbit(cam.vy, cam.vp); cam.vy *= 0.9; cam.vp *= 0.9; }
}
let last = 'erase'; export const lastTool = () => last;
export function setTool(t) { if (t !== T.tool && t !== 'pick' && T.tool !== 'pick') last = T.tool; if (T.tool === 'path' && t !== 'path') { P.pt = -1; } T.tool = t; if (t === 'path') P.i = pathLayer() ? pathLayer().paths.length - 1 : -1; savePrefs(); ui.toolChanged(); ui.dirty = true; changed(); }

/* ---------- 2D overlay: cursor, handles, loupe ---------- */
export function drawOverlay(c) {
  const d = Math.min(V.dpr, 2), w = V.w, h = V.h; c.setTransform(d, 0, 0, d, 0, 0); c.clearRect(0, 0, w, h); if (!S.model) return; View.updateCam(); c.lineWidth = 1.5;
  const line = (pts, close) => { c.beginPath(); let pen = false; for (const p of pts) { if (!p) { pen = false; continue; } pen ? c.lineTo(p[0], p[1]) : c.moveTo(p[0], p[1]); pen = true; } if (close) c.closePath(); c.lineWidth = 3; c.strokeStyle = 'rgba(0,0,0,.55)'; c.stroke(); c.lineWidth = 1.5; c.strokeStyle = '#fff'; c.stroke(); };
  const ring = (p, n, r) => { const t = norm(cross(Math.abs(n[1]) < 0.9 ? [0, 1, 0] : [1, 0, 0], n)), b = cross(n, t), o = []; for (let i = 0; i <= 40; i++) { const a = i / 40 * 6.2832; o.push(View.project(add(p, add(mul(t, Math.cos(a) * r), mul(b, Math.sin(a) * r))))); } line(o); };
  const flatRing = (x, y, r) => line(Array.from({ length: 41 }, (_, i) => [x + Math.cos(i / 40 * 6.2832) * r, y + Math.sin(i / 40 * 6.2832) * r]));
  if (T.sym && !V.uvMode) { const s = S.model.size, m = S.model, y = m.center[1], z = m.center[2]; c.setLineDash([4, 5]); const o = []; for (const [Y, Z] of [[m.lo[1], m.lo[2]], [m.hi[1], m.lo[2]], [m.hi[1], m.hi[2]], [m.lo[1], m.hi[2]], [m.lo[1], m.lo[2]]]) o.push(View.project([0, Y, Z])); c.lineWidth = 1; c.strokeStyle = 'rgba(255,255,255,.4)'; c.beginPath(); let p = false; for (const q of o) if (q) { p ? c.lineTo(q[0], q[1]) : c.moveTo(q[0], q[1]); p = true; } c.stroke(); c.setLineDash([]); }
  if (stroke) { const k = stroke.cursor; if (k) { if (stroke.flat) { const q = View.fromUV(k.p[0] / View.asp(), k.p[1]); flatRing(q[0], q[1], k.r * View.uvScale()); } else { ring(k.p, k.n, k.r); if (T.sym) ring([-k.p[0], k.p[1], k.p[2]], [-k.n[0], k.n[1], k.n[2]], k.r); } } if (T.brush.string > 0 && stroke.rawPos) line([stroke.pos, stroke.rawPos]); }
  let cur = '';
  if (mouse.over && !stroke && (mode === null || mode === 'mouse')) { // the brush under the mouse or pen
    const brushy = ['brush', 'erase', 'smudge', 'path'].includes(T.tool), hit = View.pick(mouse.x, mouse.y); cur = !hit ? 'default' : brushy ? 'none' : 'crosshair';
    if (brushy && hit) { const r = T.tool === 'path' && curPath() ? curPath().size : radius(); if (V.uvMode) flatRing(mouse.x, mouse.y, r * density(curTex()) * View.uvScale()); else { ring(hit.p, hit.n, r); if (T.sym) ring([-hit.p[0], hit.p[1], hit.p[2]], [-hit.n[0], hit.n[1], hit.n[2]], r); } c.fillStyle = '#fff'; c.fillRect(mouse.x - 1, mouse.y - 1, 2, 2); }
    if (mouse.shift) { const l = lineTo(mouse.x, mouse.y, mouse.ctrl); if (l) line(l); }
  } if (V.canvas.style.cursor !== cur) V.canvas.style.cursor = cur;
  if (ui.ring) { const r = radius(), hit = View.pick(w / 2, h / 2); if (V.uvMode) flatRing(w / 2, h / 2, r * density(curTex()) * View.uvScale()); else if (hit) ring(hit.p, hit.n, T.tool === 'path' && curPath() ? curPath().size : r); else flatRing(w / 2, h / 2, (T.tool === 'path' && curPath() ? curPath().size : r) * View.pxPerUnit(S.model.center)); }
  if (T.tool === 'smudge' && T.smudge.mode === 'clone' && T.cloneSrc) { const s = View.project(T.cloneSrc); if (s) line([[s[0] - 9, s[1]], [s[0] + 9, s[1]], null, [s[0], s[1] - 9], [s[0], s[1] + 9]]); }
  if (T.tool === 'path' && !V.uvMode && pathLayer()) {
    const l = pathLayer(); curves().forEach((k, i) => { const on = i === P.i; if (k.length > 1) { c.globalAlpha = on ? 1 : 0.45; line(k.map(q => View.project(q.p))); c.globalAlpha = 1; } });
    l.paths.forEach((p, i) => p.pts.forEach((q, k) => { const s = View.project(q.p); if (!s) return; const on = i === P.i && k === P.pt, r = on ? 7 : i === P.i ? 5 : 3.5; c.fillStyle = on ? '#fff' : '#000'; c.strokeStyle = on ? '#000' : '#fff'; c.lineWidth = 2; c.beginPath(); if (q.corner) { c.moveTo(s[0], s[1] - r - 1); c.lineTo(s[0] + r + 1, s[1]); c.lineTo(s[0], s[1] + r + 1); c.lineTo(s[0] - r - 1, s[1]); c.closePath(); } else c.rect(s[0] - r, s[1] - r, r * 2, r * 2); c.fill(); c.stroke(); }));
  }
  if (input.region) line(input.region, true); if (grad) { line([[grad.ax, grad.ay], [grad.bx, grad.by]]); for (const [x, y, q] of [[grad.ax, grad.ay, T.color], [grad.bx, grad.by, T.color2]]) { c.fillStyle = hex(q); c.strokeStyle = '#fff'; c.fillRect(x - 7, y - 7, 14, 14); c.strokeRect(x - 7, y - 7, 14, 14); } }
  const L = input.loupe; if (L) { const x = clamp(L.x, 46, w - 46), y = L.y > 130 ? L.y - 84 : L.y + 84; c.fillStyle = hex(L.c); c.fillRect(x - 38, y - 38, 76, 38); c.fillStyle = hex(T.color); c.fillRect(x - 38, y, 76, 38); c.lineWidth = 2; c.strokeStyle = '#fff'; c.strokeRect(x - 38, y - 38, 76, 76); line([[L.x - 8, L.y], [L.x + 8, L.y], null, [L.x, L.y - 8], [L.x, L.y + 8]]); }
}
