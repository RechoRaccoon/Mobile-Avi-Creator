// The project: materials, textures, layers, undo, saving, and keeping the right pixels on the GPU.
import { gl, free } from './gl.js';
import * as G from './engine.js';
import { E, Px } from './engine.js';
import { DB, deflate, inflate } from './db.js';
import { Model } from './mesh.js';
import { uid, sub, len, lerp, lerp3, dist, clamp, norm, cross, dot } from './math.js';

export const ROLES = {
  color: { label: 'Color', prop: '_MainTex', bg: [1, 1, 1] }, emission: { label: 'Emission', prop: '_EmissionMap', bg: [0, 0, 0] },
  normal: { label: 'Normal', prop: '_BumpMap', bg: [0.5, 0.5, 1] }, metallic: { label: 'Metallic', prop: '_MetallicGlossMap', bg: [0, 0, 0] },
  occlusion: { label: 'Occlusion', prop: '_OcclusionMap', bg: [1, 1, 1] }, data: { label: 'Texture', prop: '', bg: [0, 0, 0] },
};
export const S = { p: null, model: null, mat: 0, txId: null, stacks: new Map(), disp: new Map(), stroke: null, dirtyView: true, dirtyUI: true, images: new Map() };
export const redraw = () => { S.dirtyView = true; };
const listeners = new Set(); export const onChange = f => listeners.add(f); let changeQ = false;
export const changed = () => { redraw(); if (!changeQ) { changeQ = true; queueMicrotask(() => { changeQ = false; for (const f of listeners) f(); }); } };
export const say = { busy() {}, done() {}, toast() {} }; // the UI replaces these

export const tex = id => S.p?.textures.find(t => t.id === id);
export const curTex = () => tex(S.txId);
export const curMat = () => S.p?.materials[S.mat];
export const layers = () => curTex()?.layers || [];
export const curLayer = () => { const t = curTex(); if (!t) return null; return t.layers.find(l => l.id === S.p.cur[t.id]) || t.layers[t.layers.length - 1] || null; };
export function setLayer(id) { const t = curTex(); if (S.p.cur[t.id] !== id) S.onMask = false; S.p.cur[t.id] = id; changed(); }
export const propOf = (mat, role) => mat.props.find(p => p.role === role && p.tex);
const key = (...a) => [S.p.id, ...a].join('/');

/* ---------- painting context: which triangles use this texture, and where ---------- */
export function ctxOf(tx) {
  const st = S.p.materials.map(m => { const p = m.props.find(p => p.tex === tx.id); return p && p.st; }), model = S.model; let tris;
  return { model, w: tx.w, h: tx.h, st, tris: () => tris ||= (() => { const o = []; for (let t = 0; t < model.nt; t++) if (st[model.triMat[t]]) o.push(t); return o; })(), accepts: t => st[model.triMat[t]] && !model.hidden[t] && (!model.selCount || model.sel[t]) };
}

/* ---------- pixels in and out ---------- */
const isGen = l => l.type === 'path' || (l.type === 'fill' && l.fill.kind !== 'solid');
export const bitmap = (blob, flip = true) => createImageBitmap(blob, { premultiplyAlpha: 'none', colorSpaceConversion: 'none', imageOrientation: flip ? 'flipY' : 'from-image' });
async function loadPx(tx, id, ch, straight) {
  if (E.px.has(id)) return E.px.get(id);
  const px = new Px(id, tx.w, tx.h, ch, straight); px.owner = tx.id;
  if (straight) { const b = await bitmap(await DB.get(key('img', tx.id))); px.fromImage(b); b.close(); px.dirty.clear(); px.noSave = true; }
  else {
    const keys = await DB.keys(key('px', id, '')), vals = await DB.values(key('px', id, ''));
    for (let i = 0; i < keys.length; i += 16) px.write(await Promise.all(keys.slice(i, i + 16).map(async (k, j) => ({ i: +k.split('/').pop(), d: await inflate(vals[i + j]) }))));
    px.dirty.clear();
  }
  return px;
}
export function newPx(tx, ch = 4) { const px = new Px(uid(), tx.w, tx.h, ch); px.owner = tx.id; return px; }
async function loadLayers(tx) {
  for (const l of tx.layers) {
    if (l.type === 'base') await loadPx(tx, l.px, 4, true);
    else if (isGen(l)) await regen(tx, l);
    else if (l.px) await loadPx(tx, l.px, 4);
    if (l.mask) await loadPx(tx, l.mask.px, 1);
  }
}
const loading = new Map();
/** Makes sure a texture's whole layer stack is on the GPU. */
export function ensure(tx) {
  const s = S.stacks.get(tx.id); if (s && !loading.has(tx.id)) { s.used = performance.now(); return Promise.resolve(s); }
  if (!loading.has(tx.id)) loading.set(tx.id, (async () => {
    try {
      const st = G.newStack(ctxOf(tx)); st.used = performance.now(); await loadLayers(tx); G.composite(tx, st, G.allTiles(tx.w, tx.h)); S.stacks.set(tx.id, st);
      const d = S.disp.get(tx.id); if (d) { free(d); S.disp.delete(tx.id); }
      loading.delete(tx.id); await trim(tx.id); redraw(); return st;
    } catch (e) { loading.delete(tx.id); throw e; }
  })());
  return loading.get(tx.id);
}
export const ready = tx => S.stacks.has(tx.id) && !loading.has(tx.id);
const usage = () => { let n = 0; for (const p of E.px.values()) n += p.bytes; for (const s of S.stacks.values()) n += s.w * s.h * (s.glow ? 12.6 : 7.4); return n; };
async function trim(keep) {
  while (usage() > E.budget) {
    const old = [...S.stacks].filter(([id]) => id !== keep && id !== S.txId && !loading.has(id)).sort((a, b) => a[1].used - b[1].used)[0]; if (!old) return;
    await evict(old[0]);
  }
}
async function evict(id) {
  await save(true); const s = S.stacks.get(id); if (!s) return; const tx = tex(id);
  if (tx) S.disp.set(id, G.shrink(s.comp, S.dispMax)); if (s.glow) { const g = G.shrink(s.glow, S.dispMax); free(S.disp.get(id + 'g')); S.disp.set(id + 'g', g); }
  G.freeStack(s); S.stacks.delete(id); for (const p of [...E.px.values()]) if (p.owner === id) p.free();
}
export const shown = id => id && (S.stacks.get(id)?.comp || S.disp.get(id));
export const shownGlow = id => id && (S.stacks.has(id) ? S.stacks.get(id).glow : S.disp.get(id + 'g'));
export function refresh(tx, tiles) { const s = S.stacks.get(tx.id); if (s) G.composite(tx, s, tiles || G.allTiles(tx.w, tx.h), S.stroke?.tx === tx.id ? S.stroke : null); redraw(); }

/* ---------- generated layers ---------- */
export async function imageTex(id) { // imported images used by fills, brushes and references
  if (!id) return null; if (S.images.has(id)) return S.images.get(id);
  const b = await bitmap(await DB.get(key('ref', id))), t = G.imageTexture(b); b.close(); S.images.set(id, t); return t;
}
export async function regen(tx, l, force) {
  const h = JSON.stringify(l.type === 'path' ? l.paths : l.fill); let px = E.px.get(l.px);
  if (!px) { px = new Px(l.px, tx.w, tx.h); px.owner = tx.id; } px.noSave = true;
  if (px.hash === h && !force) return; px.hash = h;
  if (l.type === 'path') return renderPaths(tx, l);
  await needs(l.fill); const im = l.fill.kind === 'image' ? await imageTex(l.fill.image) : null; if (px.hash === h && E.px.has(l.px)) G.generate(ctxOf(tx), px, l.fill, im);
}
async function needs(g) {
  if (['edges', 'cavity', 'wear'].includes(g.kind)) S.model.curvature();
  if (g.kind === 'ao' && !S.model.ao) { say.busy('AO'); try { await S.model.occlusion(p => say.busy('AO ' + Math.round(p * 100) + '%')); } finally { say.done(); } }
}
export async function genMask(tx, l, g) { await needs(g); const im = g.kind === 'image' ? await imageTex(g.image) : null, px = E.px.get(l.mask.px); G.generate(ctxOf(tx), px, g, im); refresh(tx); }

/** Smooth curve through the points, pulled onto the surface. Corner points keep a sharp angle. */
export function pathCurve(model, path, test) {
  const P = path.pts, n = P.length; if (n < 2) return P.map(p => ({ p: p.p, n: p.n, w: p.w, seg: 0 }));
  const segs = path.closed && n > 2 ? n : n - 1, at = i => P[(i + n) % n], has = i => path.closed && n > 2 ? true : i >= 0 && i < n, out = [];
  const tan = (i, side) => {
    const a = at(i); if (a.corner || !has(i - 1) || !has(i + 1)) { const j = side > 0 ? i + 1 : i - 1; const b = has(j) ? at(j) : a; return sub(side > 0 ? b.p : a.p, side > 0 ? a.p : b.p); }
    const b = at(i - 1), c = at(i + 1), l0 = Math.sqrt(dist(a.p, b.p)) || 1e-6, l1 = Math.sqrt(dist(c.p, a.p)) || 1e-6, L = side > 0 ? l1 : l0; // centripetal
    return [0, 1, 2].map(k => ((a.p[k] - b.p[k]) / l0 - (c.p[k] - b.p[k]) / (l0 + l1) + (c.p[k] - a.p[k]) / l1) * L);
  };
  for (let i = 0; i < segs; i++) {
    const a = at(i), b = at(i + 1), d = dist(a.p, b.p), k = clamp(Math.ceil(d / Math.max(path.size * 0.35, model.size * 0.0008)), 6, 80), t0 = tan(i, 1), t1 = tan(i + 1, -1);
    for (let j = 0; j < k + (i === segs - 1 ? 1 : 0); j++) {
      const t = j / k, t2 = t * t, t3 = t2 * t, q = [0, 1, 2].map(x => (2 * t3 - 3 * t2 + 1) * a.p[x] + (t3 - 2 * t2 + t) * t0[x] + (3 * t2 - 2 * t3) * b.p[x] + (t3 - t2) * t1[x]);
      const h = j === 0 ? a : j === k ? b : model.closest(q, d * 0.6 + model.size * 0.01, test);
      out.push({ p: h ? h.p : q, n: h ? h.n : norm(lerp3(a.n, b.n, t)), w: lerp(a.w, b.w, t), seg: i });
    }
  }
  return out;
}
export function pathDabs(path, curve) {
  const L = [0]; for (let i = 1; i < curve.length; i++) L.push(L[i - 1] + dist(curve[i].p, curve[i - 1].p)); const T = L[L.length - 1] || 1, tp = path.closed ? 0 : (path.taper || 0) * 0.5;
  const rad = i => path.size * curve[i].w * (tp ? Math.sqrt(clamp(Math.min(L[i], T - L[i]) / (T * tp))) * 0.98 + 0.02 : 1), out = [];
  if (!path.tip && (path.spacing || 0) <= 0.5) { if (curve.length === 1) return [{ a: curve[0].p, b: curve[0].p, ra: path.size, rb: path.size, n: curve[0].n }]; for (let i = 1; i < curve.length; i++) out.push({ a: curve[i - 1].p, b: curve[i].p, ra: rad(i - 1), rb: rad(i), n: curve[i].n }); return out; }
  let next = 0; for (let i = 0; i < curve.length; i++) if (L[i] >= next || curve.length === 1) { const a = curve[Math.max(0, i - 1)], b = curve[Math.min(curve.length - 1, i + 1)], n = curve[i].n, d = sub(b.p, a.p), t = norm(sub(d, n.map(x => x * dot(d, n)))); out.push({ a: curve[i].p, b: curve[i].p, ra: rad(i), rb: rad(i), n, t: len(t) > 0.5 ? t : [1, 0, 0] }); next = L[i] + Math.max(rad(i) * 2 * (path.spacing || 0.2), T / 3000); }
  return out;
}
export const tips = { get: () => null }; // brush tip textures, filled in by tools
export function renderPaths(tx, l) {
  const px = E.px.get(l.px), ctx = ctxOf(tx), st = S.stacks.get(tx.id) || { off: null }, before = px.tiles || new Set(), touched = new Set(), test = t => !!ctx.st[S.model.triMat[t]]; px.clear(0);
  ctx.accepts = test;
  for (const p of l.paths) {
    if (!p.pts.length) continue; const tiles = new Set(), curve = pathCurve(S.model, p, test); G.strokeBegin(tx.w, tx.h);
    let d = pathDabs(p, curve); if (p.mirror) d = d.concat(d.map(mirrorDab)); const br = { hardness: p.hardness, tip: tips.get(p.tip) };
    G.strokeDabs(ctx, d, br, null, tiles); G.bake(px, tiles, { sm: 1, color: p.color, opacity: p.opacity }, st); for (const t of tiles) touched.add(t);
  }
  px.tiles = touched; return new Set([...before, ...touched]);
}
export const mirrorDab = d => { const m = v => v && [-v[0], v[1], v[2]]; return { ...d, a: m(d.a), b: m(d.b), n: m(d.n), t: m(d.t), tri: -1, occ: false }; };

/* ---------- undo ---------- */
export const H = {
  list: [], at: 0, group: null, lock: Promise.resolve(),
  push(e) { if (this.group) { this.group.push(e); return; } this.list.length = this.at; this.list.push([e]); this.at++; this.trim(); touch(); changed(); },
  begin() { this.group ||= []; }, end() { const g = this.group; this.group = null; if (g?.length) { this.list.length = this.at; this.list.push(g); this.at++; this.trim(); touch(); changed(); } },
  trim() { let n = 0; for (let i = this.list.length - 1; i >= 0; i--) { for (const e of this.list[i]) n += e.bytes || 0; if (n > E.budget * 0.35 || this.list.length - i > 200) { this.list.splice(0, i + 1); this.at -= i + 1; break; } } },
  run(dir) { return this.lock = this.lock.then(() => this.step(dir)).catch(e => console.error(e)); },
  async step(dir) {
    if (S.stroke || this.group) return; const i = dir < 0 ? this.at - 1 : this.at; if (i < 0 || i >= this.list.length) return; this.at += dir;
    const es = this.list[i]; for (const e of dir < 0 ? [...es].reverse() : es) await this.apply(e, dir); touch(); changed(); return true;
  },
  async apply(e, dir) {
    if (e.t === 'meta') { await restore(dir < 0 ? e.a : e.b); }
    else if (e.t === 'geo') { const s = dir < 0 ? e.a : e.b; S.model.sel = s.sel.slice(); S.model.hidden = s.hidden.slice(); S.model.recount(); S.geoChanged = true; }
    else if (e.t === 'px') {
      const tx = tex(e.tx); if (!tx) return; await ensure(tx); const px = E.px.get(e.px) || await loadPx(tx, e.px, e.ch); const old = await e.tiles, now = await px.read(old.map(t => t.i)); px.write(old); e.tiles = Promise.resolve(now); refresh(tx, px.tilesOf(old.map(t => t.i)));
    }
  },
};
const META = ['materials', 'textures']; const snap = () => JSON.stringify(Object.fromEntries(META.map(k => [k, S.p[k]])));
async function restore(json) {
  const o = JSON.parse(json), was = new Map(S.p.textures.map(t => [t.id, JSON.stringify(t)])); for (const k of META) S.p[k] = o[k];
  if (!tex(S.txId)) S.txId = propOf(curMat(), 'color')?.tex || S.p.textures[0]?.id;
  for (const t of S.p.textures) if (was.get(t.id) !== JSON.stringify(t)) {
    const st = S.stacks.get(t.id); if (st && (st.w !== t.w || st.h !== t.h)) { await save(true); dropStack(t.id); await ensure(t); }
    else if (st) { await loadLayers(t); refresh(t); } else await ensure(t);
  }
}
function dropStack(id) { const s = S.stacks.get(id); if (s) { G.freeStack(s); S.stacks.delete(id); } for (const p of [...E.px.values()]) if (p.owner === id) p.free(); }
let editing = null;
/** Every change to layers or materials goes through here, so all of it can be undone. live: slider drags join into one step. */
export function edit(f, live) { if (live) { editing ??= snap(); f(); touch(); changed(); return; } const a = editing ?? snap(); editing = null; const r = f?.(); const b = snap(); if (a !== b) H.push({ t: 'meta', a, b, bytes: a.length * 4 }); return r; }
export const commit = () => { if (editing) edit(); };
export function recordPx(tx, px, tiles) { const list = new Set(); const tmp = px.dirty; px.dirty = list; px.touch(tiles); px.dirty = tmp; const e = { t: 'px', tx: tx.id, px: px.id, ch: px.ch, bytes: 0 }; for (const i of list) { const r = px.rect(i); e.bytes += r[2] * r[3] * px.ch; } e.tiles = px.read(list); return e; }
export const geoSnap = () => ({ sel: S.model.sel.slice(), hidden: S.model.hidden.slice() });
export function geoEdit(f) { const a = geoSnap(); f(S.model); S.model.recount(); const b = geoSnap(); S.geoChanged = true; H.push({ t: 'geo', a, b, bytes: a.sel.length * 4 }); }

/* ---------- layers ---------- */
const NAMES = { paint: 'Paint', fill: 'Fill', path: 'Path', adjust: 'Adjust', group: 'Folder', base: 'Original' };
export function addLayer(type, extra = {}, tx = curTex()) {
  const cur = tx.layers.find(l => l.id === S.p.cur[tx.id]), n = tx.layers.filter(l => l.type === type).length + 1;
  const l = { id: uid(), type, name: NAMES[type] + ' ' + n, visible: true, opacity: 1, blend: 0, ...extra };
  if (type === 'paint' || type === 'path' || type === 'fill') l.px ||= newPx(tx).id;
  if (cur && type !== 'group') { if (cur.type === 'group') l.group = cur.id; else if (cur.group) l.group = cur.group; }
  edit(() => { const at = type === 'group' && cur?.group ? tx.layers.find(x => x.id === cur.group) : cur, i = at ? tx.layers.indexOf(at) + (at.type === 'group' && l.group ? 0 : 1) : tx.layers.length; tx.layers.splice(i, 0, l); S.p.cur[tx.id] = l.id; }); S.onMask = false; return l;
}
export async function delLayer(l) { const tx = curTex(); edit(() => { const i = tx.layers.indexOf(l); tx.layers = tx.layers.filter(x => x !== l && x.group !== l.id); S.p.cur[tx.id] = (tx.layers[Math.max(0, i - 1)] || tx.layers[0])?.id; }); S.onMask = false; refresh(tx); }
export async function dupLayer(l) {
  const tx = curTex(), c = JSON.parse(JSON.stringify(l)); c.id = uid(); c.name += '*';
  const cp = async (id, ch) => { const s = E.px.get(id), d = newPx(tx, ch); G.copyTiles(s.tex, d.tex, G.allTiles(tx.w, tx.h)); d.touchAll(); return d.id; };
  if (c.type === 'base') { const px = newPx(tx); G.composite(tx, S.stacks.get(tx.id), G.allTiles(tx.w, tx.h), null, { list: [l], px }); px.touchAll(); c.type = 'paint'; c.px = px.id; delete c.adj; delete c.adj2; c.opacity = 1; } else if (c.px && !isGen(c)) c.px = await cp(l.px, 4); else if (c.px) c.px = uid(); if (c.mask) c.mask.px = await cp(l.mask.px, 1);
  edit(() => { tx.layers.splice(tx.layers.indexOf(l) + 1, 0, c); S.p.cur[tx.id] = c.id; }); if (isGen(c)) await regen(tx, c); refresh(tx);
}
/** Merges layers into one paint layer. */
export function mergeLayers(list) {
  const tx = curTex(), st = S.stacks.get(tx.id), px = newPx(tx), keep = list[0]; G.composite(tx, st, G.allTiles(tx.w, tx.h), null, { list, px }); px.touchAll();
  const l = { id: uid(), type: 'paint', name: keep.name, visible: true, opacity: 1, blend: 0, px: px.id, glow: list.some(x => x.glow) || undefined, group: keep.group };
  edit(() => { const i = tx.layers.indexOf(keep), gone = new Set(list); const g = list.length && S.p.cur[tx.id]; tx.layers.splice(i, 0, l); tx.layers = tx.layers.filter(x => !gone.has(x) && !(x.type === 'group' && x.id === g)); if (!tx.layers.some(x => x.id === l.group)) delete l.group; S.p.cur[tx.id] = l.id; }); refresh(tx);
}
export function mergeDown(l) {
  const tx = curTex(); if (l.type === 'group') { const kids = tx.layers.filter(x => x.group === l.id && x.type !== 'group'); if (kids.length) mergeLayers(kids); return; }
  const i = tx.layers.indexOf(l), below = tx.layers[i - 1]; if (!below || below.type === 'base' || below.type === 'group') return say.toast('Nothing to merge'); mergeLayers([below, l]);
}
/** Turns fills and paths into plain pixels. */
export function rasterize(l) { mergeLayers([l]); }
/** Puts a layer (a folder brings its content) directly above `below`, or at the very bottom. */
export function moveLayer(l, below, group) {
  const tx = curTex(), mv = l.type === 'group' ? [...tx.layers.filter(x => x.group === l.id), l] : [l]; if (mv.includes(below)) return;
  edit(() => { const rest = tx.layers.filter(x => !mv.includes(x)); rest.splice(below ? rest.indexOf(below) + 1 : 0, 0, ...mv); tx.layers = rest; if (l.type !== 'group') { if (group) l.group = group; else delete l.group; } }); refresh(tx);
}
export function addMask(l, fill = 1) { const tx = curTex(), px = newPx(tx, 1); px.clear(fill); px.touchAll(); edit(() => { l.mask = { px: px.id, on: true }; }); S.onMask = true; refresh(tx); }

/* ---------- textures and materials ---------- */
export async function setTexture(id, mat = S.mat) { S.mat = mat; if (S.txId !== id) S.onMask = false; S.txId = id; const p = curMat().props.find(p => p.tex === id); if (p) S.role = p.role; changed(); const t = tex(id); if (t) { await ensure(t); changed(); } return t; }
export function texFor(mi) { const m = S.p.materials[mi], r = S.role && S.role !== 'data' ? S.role : 'color'; if (m.props.some(p => p.tex === S.txId)) return S.txId; return propOf(m, r)?.tex || (r === 'color' || r === 'emission' ? addTexture(mi, r).id : propOf(m, 'color')?.tex || addTexture(mi, 'color').id); }
export function addTexture(mi, role, name) {
  const m = S.p.materials[mi], main = propOf(m, 'color'), like = main && tex(main.tex), t = { id: uid(), name: name || (m.name + '_' + ROLES[role].label).replace(/[^\w\- .]/g, '_'), role, w: like?.w || 2048, h: like?.h || 2048, bg: [...ROLES[role].bg], layers: [], isNew: true };
  if (role === 'color' && m.color) t.bg = m.color.slice(0, 3); t.layers.push({ id: uid(), type: 'paint', name: 'Paint 1', visible: true, opacity: 1, blend: 0, px: newPx(t).id });
  edit(() => { S.p.textures.push(t); const old = m.props.find(p => p.role === role); if (old) old.tex = t.id; else m.props.push({ prop: ROLES[role].prop, role, tex: t.id, st: [...(main?.st || [1, 1, 0, 0])] }); S.p.cur[t.id] = t.layers[0].id; }); return t;
}
export async function resizeTexture(tx, w, h) {
  if (w === tx.w && h === tx.h) return; say.busy('Resize'); await ensure(tx); const st = S.stacks.get(tx.id), nt = { ...tx, w, h }, map = new Map(), base = new Set();
  for (const l of tx.layers) for (const [id, ch] of [[l.px, 4], [l.mask?.px, 1]]) { if (!id || isGen(l) && ch === 4) continue; if (l.type === 'base' && ch === 4) { base.add(id); continue; } const s = E.px.get(id), d = newPx(nt, ch); G.resample(s, d, st.off); map.set(id, d); }
  await save(true); const keep = [...map.values()]; for (const d of keep) d.owner = 'moving';
  dropStack(tx.id); for (const d of keep) d.owner = tx.id;
  edit(() => { tx.w = w; tx.h = h; for (const l of tx.layers) { if (map.has(l.px)) l.px = map.get(l.px).id; else if (base.has(l.px) || isGen(l)) l.px = uid(); if (l.mask) l.mask.px = map.get(l.mask.px).id; } });
  await ensure(tx); say.done(); changed();
}
export async function addImage(blob) { const id = uid(); await DB.put(key('ref', id), blob); return id; }
export const pristine = t => { const l = t.layers[0]; return !t.saved && t.layers.length === 1 && l.type === 'base' && l.visible && l.opacity === 1 && !l.mask && !(l.adj || []).some(x => x) && !(l.adj2 || []).some(x => x) && t.w === t.ow && t.h === t.oh; };

/* ---------- saving ---------- */
let timer = 0, saving = null, again = false; export const touch = () => { S.unsaved = true; clearTimeout(timer); timer = setTimeout(() => save(), 1200); };
export const project = () => ({ ...S.p, updated: Date.now(), mat: S.mat, tx: S.txId, role: S.role });
export function save(force) {
  if (!S.p) return Promise.resolve(); if (saving) { again = true; return saving; } if (S.stroke && !force) { touch(); return Promise.resolve(); }
  return saving = (async () => {
    do {
      again = false; const pid = S.p.id;
      for (const px of [...E.px.values()]) {
        if (px.noSave || !px.dirty.size) { px.dirty.clear(); continue; }
        const list = [...px.dirty]; px.dirty.clear();
        for (let i = 0; i < list.length; i += 32) { const t = await px.read(list.slice(i, i + 32)); await DB.putMany(await Promise.all(t.map(async ({ i, d }) => [`${pid}/px/${px.id}/${i}`, d.some(x => x) ? await deflate(d) : null]))); }
      }
      const rec = project(); if (S.snapshot) rec.thumb = await S.snapshot(); await DB.putProject(rec); await DB.put(`${pid}/geo`, geoSnap()); S.p.thumb = rec.thumb; S.unsaved = false;
    } while (again);
  })().catch(e => { console.error('save', e); if (!gl.isContextLost()) say.toast('Save failed: ' + e.message); }).finally(() => { saving = null; });
}
export async function closeProject() {
  if (!S.p) return; clearTimeout(timer); await save(true);
  for (const id of [...S.stacks.keys()]) dropStack(id); for (const p of [...E.px.values()]) p.free(); for (const t of S.disp.values()) free(t); for (const t of S.images.values()) free(t);
  S.disp.clear(); S.images.clear(); S.p = S.model = null; S.txId = null; H.list = []; H.at = 0; changed();
}
export async function copyProject(id) {
  const p = await DB.project(id), n = uid(); for (const k of await DB.keys(id + '/')) await DB.put(n + k.slice(id.length), await DB.get(k)); await DB.putProject({ ...p, id: n, name: p.name + ' 2', updated: Date.now() }); return n;
}
/** mesh and images are written once, at import. */
export async function createProject(p, mesh, images) {
  p.id ||= uid(); p.updated = Date.now(); p.cur = {}; p.refs ||= []; p.colors ||= [];
  await DB.put(p.id + '/mesh', mesh); for (const [tid, blob] of images) await DB.put(`${p.id}/img/${tid}`, blob); await DB.putProject(p); return p.id;
}
export async function openProject(id) {
  await closeProject(); say.busy('Open'); try {
    const p = await DB.project(id), mesh = await DB.get(id + '/mesh'); await new Promise(r => setTimeout(r, 20));
    S.model = new Model(mesh); const geo = await DB.get(id + '/geo'); if (geo && geo.sel.length === S.model.nt) { S.model.sel = geo.sel; S.model.hidden = geo.hidden; S.model.recount(); }
    else for (let t = 0; t < S.model.nt; t++) if (mesh.objects[S.model.triObj[t]]?.hidden || mesh.hideMat?.includes(S.model.triMat[t])) S.model.hidden[t] = 1;
    S.p = p; S.mat = Math.min(p.mat || 0, p.materials.length - 1); S.role = p.role || 'color'; S.geoChanged = true; S.onMask = false;
    const live = new Set(); for (const t of p.textures) for (const l of t.layers) { live.add(l.px); if (l.mask) live.add(l.mask.px); }
    for (const px of new Set((await DB.keys(id + '/px/')).map(k => k.split('/')[2]))) if (!live.has(px)) await DB.delPrefix(`${id}/px/${px}/`);
    const vis = p.textures.filter(t => t.role !== 'data'); S.dispMax = vis.length > 24 ? 512 : vis.length > 10 ? 1024 : 2048; let n = 0;
    S.txId = p.tx && tex(p.tx) ? p.tx : propOf(curMat(), 'color')?.tex || texFor(S.mat);
    for (const t of vis) {
      say.busy('Open ' + Math.round(n++ / vis.length * 100) + '%'); if (t.id === S.txId) continue;
      if (pristine(t)) { const b = await bitmap(await DB.get(key('img', t.id))), full = G.imageTexture(b); b.close(); S.disp.set(t.id, G.shrink(full, S.dispMax)); free(full); }
      else await ensure(t);
    }
    await ensure(curTex()); changed();
  } finally { say.done(); }
}
