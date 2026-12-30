// Avatar packages from Unity, GLB/VRM/OBJ/FBX models, and the texture zip that goes back to Unity.
import { S, ROLES, propOf, tex, ensure, pristine, shown, say } from './doc.js';
import * as D from './doc.js';
import * as G from './engine.js';
import { free } from './gl.js';
import { DB, inflate, deflate } from './db.js';
import { openZip, ZipWriter, encodePNG } from './zip.js';
import { uid, norm, cross, mmul, xf, minv } from './math.js';

const isImg = n => /\.(png|jpe?g|webp|bmp|gif)$/i.test(n);
export async function importFiles(files) {
  files = [...files]; say.busy('Import');
  try {
    const main = files.find(f => /\.(zip|glb|vrm|gltf|obj|fbx)$/i.test(f.name)) || files[0], ext = main.name.split('.').pop().toLowerCase(), loose = files.filter(f => isImg(f.name)).map(f => ({ name: f.name, blob: f })), name = main.name.replace(/\.[^.]+$/, '');
    const head = new Uint8Array(await main.slice(0, 20).arrayBuffer()), sig = String.fromCharCode(...head);
    if (sig.startsWith('PK')) {
      const z = await openZip(main), mf = z.names.find(n => /(^|\/)manifest\.json$/.test(n));
      if (mf) { const m = JSON.parse(await z.text(mf)); if (m.app === 'avi-creator' && m.mesh) return await fromPackage(z, m, mf.slice(0, -13)); if (m.app === 'avi-creator') throw new Error('This zip only holds textures. Import it in Unity.'); }
      const model = z.names.find(n => /\.(fbx|glb|vrm|obj)$/i.test(n)); if (!model) throw new Error('No model in this zip');
      for (const n of z.names) if (isImg(n)) loose.push({ name: n.split('/').pop(), blob: await z.read(n) }); return await fromModel(model.split('.').pop().toLowerCase(), await z.bytes(model), name, loose);
    }
    if (sig.startsWith('glTF')) return await fromModel('glb', await main.arrayBuffer(), name, loose); if (sig.startsWith('Kaydara')) return await fromModel('fbx', await main.arrayBuffer(), name, loose);
    if (ext === 'obj') return await fromModel('obj', await main.arrayBuffer(), name, loose); throw new Error('Cannot read .' + ext);
  } finally { say.done(); }
}
const clampSize = n => Math.min(4096, Math.max(16, n));
async function makeTexture(name, role, blob, images, extra = {}) {
  const b = await createImageBitmap(blob), ow = b.width, oh = b.height; b.close();
  const t = { id: uid(), name, role, ow, oh, w: clampSize(ow), h: clampSize(oh), bg: [...(ROLES[role] || ROLES.data).bg], layers: [{ id: uid(), type: 'base', name: 'Original', visible: true, opacity: 1, blend: 0, px: uid() }], ...extra }; images.set(t.id, blob); return t;
}
/* ---------- layers painted in Avi Creator Essentials ---------- */
const ACE_BLEND = [0, 1, 2, 3, 10, 11, 6, 7, 8, 9, 4, 5, 12, 19, 20, 21, 22, 23]; // its blend modes, in its order
/** The colour matching table, from the two areas' histograms: brightness and the two colour channels, 256 steps each. */
export function matchLut(src, ref) {
  const cdf = (h, o) => { const s = [], c = []; for (let i = 0; i < 256; i++) { let a = 0, n = 0; for (let d = -2; d <= 2; d++) { const j = i + d; if (j < 0 || j > 255) continue; a += h[o + j] * (3 - Math.abs(d)); n += 3 - Math.abs(d); } s.push(a / n); } const sum = s.reduce((a, b) => a + b, 0); let acc = 0; for (let i = 0; i < 256; i++) { acc += s[i]; c.push(sum > 0 ? acc / sum : (i + 1) / 256); } return c; };
  const out = []; for (let ch = 0; ch < 3; ch++) { const a = cdf(src, ch * 256), b = cdf(ref, ch * 256); let last = 0; for (let i = 0; i < 256; i++) { const p = (i ? a[i - 1] + a[i] : a[0]) / 2; let v = 1; for (let k = 0; k < 256; k++) if (b[k] >= p) { const lo = k ? b[k - 1] : 0, t = b[k] - lo > 1e-7 ? (p - lo) / (b[k] - lo) : 0.5; v = Math.min(1, Math.max(0, (k - 0.5 + t) / 255)); break; } last = Math.max(last, v); out.push(+last.toFixed(4)); } } return out;
}
async function storePixels(pid, blob, w, h, ch, flip) {
  let b = await createImageBitmap(blob, { imageOrientation: 'flipY', premultiplyAlpha: ch === 1 ? 'none' : 'premultiply', colorSpaceConversion: 'none', resizeWidth: w, resizeHeight: h, resizeQuality: 'high' });
  if (flip) { const c = new OffscreenCanvas(w, h), g = c.getContext('2d'); g.scale(-1, 1); g.drawImage(b, -w, 0); b.close(); b = await createImageBitmap(c, { premultiplyAlpha: 'premultiply' }); }
  const px = new G.Px(uid(), w, h, ch); try { px.fromImage(b); const list = [...px.dirty]; for (let i = 0; i < list.length; i += 32) { const t = await px.read(list.slice(i, i + 32)); await DB.putMany(await Promise.all(t.map(async ({ i, d }) => [`${pid}/px/${px.id}/${i}`, d.some(x => x) ? await deflate(d) : null]))); } return px.id; } finally { b.close(); px.free(); }
}
async function mirrored(blob) { const b = await createImageBitmap(blob, { premultiplyAlpha: 'none', colorSpaceConversion: 'none' }), c = new OffscreenCanvas(b.width, b.height), g = c.getContext('2d'); g.scale(-1, 1); g.drawImage(b, -b.width, 0); b.close(); return c.convertToBlob({ type: 'image/png' }); }
async function savedLayers(z, root, pid, t, list, images) {
  const out = [], v4 = a => [0, 1, 2, 3].map(i => +(a?.[i] ?? 0)), png = async f => { const b = f && await z.read(root + f); return b ? new Blob([b], { type: 'image/png' }) : null; };
  for (const a of list) {
    const l = { id: uid(), name: a.name || 'Layer', visible: a.visible !== false, opacity: Math.min(1, Math.max(0, a.opacity ?? 1)), blend: ACE_BLEND[a.blend] || 0 };
    if (a.kind === 'base') { Object.assign(l, { type: 'base', px: uid() }); if (a.flip) images.set(t.id, await mirrored(images.get(t.id))); }
    else if (a.kind === 'fill') Object.assign(l, { type: 'fill', fill: { kind: 'solid', color: a.color.slice(0, 3) }, opacity: l.opacity * (a.color[3] ?? 1) });
    else if (a.kind === 'adjust') {
      l.type = 'adjust'; l.adj = [0, 0, 0, 0]; l.below = !!a.clip; const q = a.adjust || {};
      if (a.mode === 0) l.ace = { kind: 'recolor', v: [v4(a.color), v4(q.srcMean)] }; else if (a.mode === 1) l.ace = { kind: 'hsl', v: [[a.hsl[0] / 360, a.hsl[1], a.hsl[2], 0]] };
      else if (q.refValid && q.srcHist?.length === 768 && q.refHist?.length === 768) l.ace = { kind: 'lut', id: uid(), v: [], lut: matchLut(q.srcHist, q.refHist) }; else if (q.refValid) l.ace = { kind: 'match', v: [v4(q.srcMean), v4(q.srcStd), v4(q.refMean), v4(q.refStd)] };
    } else { const b = await png(a.file); if (!b) continue; Object.assign(l, { type: 'paint', px: await storePixels(pid, b, t.w, t.h, 4, a.flip) }); }
    const k = await png(a.mask); if (k) l.mask = { px: await storePixels(pid, k, t.w, t.h, 1, a.flip), on: a.maskOn !== false }; out.push(l);
  } return out;
}
async function fromPackage(z, m, root) {
  const buf = await z.bytes(root + m.mesh.file), nv = m.mesh.vertexCount, ni = m.mesh.indexCount; if (!buf) throw new Error('Mesh missing');
  const pos = new Float32Array(buf.slice(0, nv * 12)), nrm = new Float32Array(buf.slice(nv * 12, nv * 24)), uv = new Float32Array(buf.slice(nv * 24, nv * 32)), idx = new Uint32Array(buf.slice(nv * 32, nv * 32 + ni * 4));
  const triMat = new Uint16Array(ni / 3), triObj = new Uint16Array(ni / 3); for (const s of m.submeshes) { triMat.fill(s.material, s.start / 3, (s.start + s.count) / 3); triObj.fill(s.object, s.start / 3, (s.start + s.count) / 3); }
  const images = new Map(), textures = [], map = new Map(), pid = uid(); let n = 0, kept = 0;
  for (const [i, t] of m.textures.entries()) {
    say.busy('Import ' + Math.round(n++ / m.textures.length * 100) + '%'); const blob = await z.read(root + t.file); if (!blob) continue;
    try { const o = await makeTexture(t.name, t.role || 'data', new Blob([blob], { type: 'image/' + t.file.split('.').pop() }), images, { guid: t.guid, path: t.path, srgb: t.srgb });
      if (t.layers?.length) { if (t.width) { o.w = clampSize(t.width); o.h = clampSize(t.height); } const l = await savedLayers(z, root, pid, o, t.layers, images); if (l.length) { o.layers = l; o.saved = o.alphaPaint = true; o.clear = l[0].type !== 'base'; kept += l.length; } } textures.push(o); map.set(i, o.id); } catch (e) { console.warn('texture', t.name, e); }
  }
  const materials = m.materials.map(a => ({ id: uid(), name: a.name, cull: a.cull ?? 2, mode: a.mode || 0, cutoff: a.cutoff ?? 0.5, color: a.color, emissionColor: a.emissionColor, guid: a.guid, path: a.path, fileId: a.fileId, shader: a.shader, slots: a.slots, props: a.textures.filter(p => map.has(p.tex)).map(p => ({ prop: p.prop, role: p.role || 'data', tex: map.get(p.tex), st: p.st || [1, 1, 0, 0] })) }));
  if (kept) setTimeout(() => say.toast(kept + ' layers from Avi Creator Essentials'), 600);
  return finish({ id: pid, name: m.name, avatar: m.avatar, materials, textures }, { pos, nrm, uv, idx, triMat, triObj, objects: m.objects.map(o => ({ name: o.name, path: o.path, hidden: o.active === false })), hideMat: m.materials.flatMap((a, i) => a.hidden ? [i] : []) }, images);
}
async function finish(p, mesh, images) { if (!mesh.idx.length) throw new Error('No triangles found'); if (!p.materials.length) p.materials.push({ id: uid(), name: 'Material', cull: 0, mode: 0, props: [] }); return D.createProject(p, mesh, images); }

/* ---------- other model formats ---------- */
async function fromModel(ext, buf, name, loose) {
  const images = new Map(), textures = [], find = n => { n = n.replace(/\\/g, '/').split('/').pop().toLowerCase(); return loose.find(f => f.name.toLowerCase() === n) || loose.find(f => f.name.toLowerCase().replace(/\.\w+$/, '') === n.replace(/\.\w+$/, '')); };
  const r = ext === 'obj' ? obj(new TextDecoder().decode(buf)) : ext === 'fbx' ? await fbx(buf) : gltf(buf), done = new Map();
  const addTex = async (key, nm, role, blob) => { if (done.has(key)) return done.get(key); const t = await makeTexture(nm.replace(/\.\w+$/, ''), role, blob, images); textures.push(t); done.set(key, t.id); return t.id; };
  const materials = []; for (const a of r.materials) {
    const m = { id: uid(), name: a.name || 'Material', cull: a.cull || 0, mode: a.mode || 0, cutoff: a.cutoff ?? 0.5, color: a.color, emissionColor: a.emissionColor, props: [] };
    for (const [role, t] of Object.entries(a.tex || {})) { let f = t.blob ? t : find(t.name || ''); if (!f) continue; try { m.props.push({ prop: ROLES[role].prop, role, tex: await addTex(t.key ?? f.name, t.name || f.name, role, f.blob), st: [1, 1, 0, 0] }); } catch (e) { console.warn(e); } }
    if (!m.props.length) { const f = loose.find(f => { const x = f.name.toLowerCase(), y = m.name.toLowerCase(); return x.includes(y) || (loose.length === 1); }); if (f) m.props.push({ prop: '_MainTex', role: 'color', tex: await addTex(f.name, f.name, 'color', f.blob), st: [1, 1, 0, 0] }); } materials.push(m);
  }
  return finish({ name, materials, textures }, r.mesh, images);
}
class Soup { // collects geometry; n-gons keep one polygon id so quads and n-gons select as a whole
  pos = []; nrm = []; uv = []; idx = []; mat = []; ob = []; poly = []; objects = []; hasN = true;
  build() { const m = { pos: Float32Array.from(this.pos), uv: Float32Array.from(this.uv), idx: Uint32Array.from(this.idx), triMat: Uint16Array.from(this.mat), triObj: Uint16Array.from(this.ob), objects: this.objects }; if (this.hasN && this.nrm.length === this.pos.length) m.nrm = Float32Array.from(this.nrm); if (this.poly.length) m.poly = Uint32Array.from(this.poly); return m; }
}
function gltf(buf) {
  const v = new DataView(buf), jl = v.getUint32(12, true), j = JSON.parse(new TextDecoder().decode(new Uint8Array(buf, 20, jl))), bin = 20 + jl + 8, s = new Soup();
  const acc = i => { const a = j.accessors[i], bv = j.bufferViews[a.bufferView], n = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16 }[a.type], C = { 5120: Int8Array, 5121: Uint8Array, 5122: Int16Array, 5123: Uint16Array, 5125: Uint32Array, 5126: Float32Array }[a.componentType], o = new Float64Array(a.count * n), z = C.BYTES_PER_ELEMENT, st = bv.byteStride || z * n, at = bin + (bv.byteOffset || 0) + (a.byteOffset || 0), rd = { 5120: 'getInt8', 5121: 'getUint8', 5122: 'getInt16', 5123: 'getUint16', 5125: 'getUint32', 5126: 'getFloat32' }[a.componentType], k = a.normalized ? 1 / { 5120: 127, 5121: 255, 5122: 32767, 5123: 65535 }[a.componentType] : 1; for (let e = 0; e < a.count; e++) for (let c = 0; c < n; c++) o[e * n + c] = v[rd](at + e * st + c * z, true) * k; return o; };
  const trs = n => { if (n.matrix) return n.matrix; const [x, y, z, w] = n.rotation || [0, 0, 0, 1], [a, b, c] = n.scale || [1, 1, 1], t = n.translation || [0, 0, 0]; return [(1 - 2 * (y * y + z * z)) * a, 2 * (x * y + z * w) * a, 2 * (x * z - y * w) * a, 0, 2 * (x * y - z * w) * b, (1 - 2 * (x * x + z * z)) * b, 2 * (y * z + x * w) * b, 0, 2 * (x * z + y * w) * c, 2 * (y * z - x * w) * c, (1 - 2 * (x * x + y * y)) * c, 0, ...t, 1]; };
  const world = [], par = {}; j.nodes?.forEach((n, i) => n.children?.forEach(c => { par[c] = i; })); const W = i => world[i] ||= i in par ? mmul(W(par[i]), trs(j.nodes[i])) : trs(j.nodes[i]);
  const none = j.materials?.length || 0; let useNone = false;
  j.nodes?.forEach((n, ni) => {
    if (n.mesh == null) return; const oi = s.objects.push({ name: n.name || j.meshes[n.mesh].name || 'Mesh' }) - 1, sk = n.skin != null && j.skins[n.skin], ibm = sk && sk.inverseBindMatrices != null && acc(sk.inverseBindMatrices), J = sk && sk.joints.map((b, i) => ibm ? mmul(W(b), ibm.slice(i * 16, i * 16 + 16)) : W(b));
    for (const p of j.meshes[n.mesh].primitives) {
      if ((p.mode ?? 4) !== 4) continue; const P = acc(p.attributes.POSITION), N = p.attributes.NORMAL != null && acc(p.attributes.NORMAL), T = p.attributes.TEXCOORD_0 != null && acc(p.attributes.TEXCOORD_0), JI = J && p.attributes.JOINTS_0 != null && acc(p.attributes.JOINTS_0), JW = JI && acc(p.attributes.WEIGHTS_0), at = s.pos.length / 3; if (!N) s.hasN = false;
      for (let i = 0; i < P.length / 3; i++) { let m = W(ni); if (JI) { m = new Array(16).fill(0); for (let k = 0; k < 4; k++) { const w = JW[i * 4 + k]; if (w) { const q = J[JI[i * 4 + k]]; for (let e = 0; e < 16; e++) m[e] += q[e] * w; } } } const a = xf(m, [P[i * 3], P[i * 3 + 1], P[i * 3 + 2]]); s.pos.push(a[0], a[1], a[2]); if (N) { const b = norm(xf(m, [N[i * 3], N[i * 3 + 1], N[i * 3 + 2]], 0)); s.nrm.push(...b); } s.uv.push(T ? T[i * 2] : 0, T ? 1 - T[i * 2 + 1] : 0); }
      const I = p.indices != null ? acc(p.indices) : Float64Array.from({ length: P.length / 3 }, (_, i) => i); for (const i of I) s.idx.push(at + i); for (let i = 0; i < I.length / 3; i++) { s.mat.push(p.material ?? none); s.ob.push(oi); } if (p.material == null) useNone = true;
    }
  });
  const img = t => { if (!t) return null; const x = j.textures[t.index], i = x.source ?? x.extensions?.EXT_texture_webp?.source; if (i == null) return null; const im = j.images[i]; if (im.bufferView == null) return { name: im.uri || im.name || '' }; const b = j.bufferViews[im.bufferView]; return { key: i, name: im.name || 'Texture ' + i, blob: new Blob([new Uint8Array(buf, bin + (b.byteOffset || 0), b.byteLength)], { type: im.mimeType }) }; };
  const materials = (j.materials || []).map(m => { const p = m.pbrMetallicRoughness || {}, t = {}, a = img(p.baseColorTexture), e = img(m.emissiveTexture), n = img(m.normalTexture); if (a) t.color = a; if (e) t.emission = e; if (n) t.normal = n; return { name: m.name, cull: m.doubleSided ? 0 : 2, mode: { MASK: 1, BLEND: 2 }[m.alphaMode] || 0, cutoff: m.alphaCutoff, color: p.baseColorFactor, emissionColor: [...(m.emissiveFactor || [1, 1, 1]), 1], tex: t }; }); if (useNone) materials.push({ name: 'Default' });
  return { mesh: s.build(), materials };
}
function obj(txt) {
  const s = new Soup(), P = [], T = [], N = [], mats = [], key = new Map(); let m = 0, o = 0, poly = 0; s.objects.push({ name: 'Object' }); const mi = n => { let i = mats.findIndex(x => x.name === n); if (i < 0) i = mats.push({ name: n }) - 1; return i; };
  for (const ln of txt.split('\n')) {
    const a = ln.trim().split(/\s+/); if (a[0] === 'v') P.push([+a[1], +a[2], +a[3]]); else if (a[0] === 'vt') T.push([+a[1], +a[2]]); else if (a[0] === 'vn') N.push([+a[1], +a[2], +a[3]]); else if (a[0] === 'usemtl') m = mi(a.slice(1).join(' ')); else if (a[0] === 'o' || a[0] === 'g') { o = s.objects.push({ name: a[1] || 'Object' }) - 1; }
    else if (a[0] === 'f') { if (!mats.length) m = mi('Material'); const v = a.slice(1).map(c => { const k = o + '|' + c; if (key.has(k)) return key.get(k); const [p, t, n] = c.split('/').map(Number), g = (l, i) => l[i < 0 ? l.length + i : i - 1], q = g(P, p), i = s.pos.length / 3; s.pos.push(...q); s.uv.push(...(t ? g(T, t) : [0, 0])); if (n) s.nrm.push(...g(N, n)); else s.hasN = false; key.set(k, i); return i; }); poly = s.mat.length; for (let i = 1; i + 1 < v.length; i++) { s.idx.push(v[0], v[i], v[i + 1]); s.mat.push(m); s.ob.push(o); s.poly.push(poly); } }
  }
  return { mesh: s.build(), materials: mats };
}
/** Binary FBX: meshes, polygons, normals, UVs, materials and texture links, in the pose the file stores. */
async function fbx(buf) {
  const v = new DataView(buf), u8 = new Uint8Array(buf), td = new TextDecoder(), ver = v.getUint32(23, true), big = ver >= 7500; let at = 27; const jobs = [];
  const u = () => { const x = big ? Number(v.getBigUint64(at, true)) : v.getUint32(at, true); at += big ? 8 : 4; return x; };
  const prop = () => {
    const t = String.fromCharCode(u8[at++]); const get = (f, n) => { const x = v[f](at, true); at += n; return x; };
    if (t === 'Y') return get('getInt16', 2); if (t === 'C') return u8[at++]; if (t === 'I') return get('getInt32', 4); if (t === 'F') return get('getFloat32', 4); if (t === 'D') return get('getFloat64', 8); if (t === 'L') return Number(get('getBigInt64', 8));
    if (t === 'S' || t === 'R') { const n = get('getUint32', 4), b = u8.subarray(at, at + n); at += n; return t === 'S' ? td.decode(b) : b; }
    const n = get('getUint32', 4), enc = get('getUint32', 4), cl = get('getUint32', 4), C = { f: Float32Array, d: Float64Array, l: BigInt64Array, i: Int32Array, b: Uint8Array, c: Uint8Array }[t]; if (!C) throw new Error('FBX property ' + t); const raw = u8.slice(at, at + cl); at += cl; const o = { a: null }; jobs.push((async () => { const d = enc ? await inflate(raw, 'deflate') : raw; o.a = new C(d.buffer, d.byteOffset, n); })()); return o;
  };
  const node = () => { const end = u(), np = u(); u(); const nl = u8[at++], name = td.decode(u8.subarray(at, at + nl)); at += nl; if (!end) return null; const n = { name, p: [], c: [] }; for (let i = 0; i < np; i++) n.p.push(prop()); while (at < end) { const c = node(); if (!c) break; n.c.push(c); } at = end; return n; };
  const top = []; while (at < buf.byteLength - 160) { const n = node(); if (!n) break; top.push(n); } await Promise.all(jobs);
  const T = n => top.find(x => x.name === n), C = (n, k) => n?.c.find(x => x.name === k), objs = T('Objects')?.c || [], byId = new Map(objs.map(o => [o.p[0], o])), up = new Map(), dn = new Map();
  for (const c of T('Connections')?.c || []) { const [, a, b, pr] = c.p; (up.get(a) || up.set(a, []).get(a)).push(b); (dn.get(b) || dn.set(b, []).get(b)).push([a, pr]); }
  const P70 = (n, k) => C(n, 'Properties70')?.c.find(x => x.p[0] === k)?.p.slice(4), D2 = Math.PI / 180;
  const rot = ([x, y, z]) => { const r = (a, i) => { const c = Math.cos(a * D2), s = Math.sin(a * D2); return i === 0 ? [1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1] : i === 1 ? [c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1] : [c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; }; return mmul(r(z, 2), mmul(r(y, 1), r(x, 0))); }, tr = t => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, t[0], t[1], t[2], 1], sc = s => [s[0], 0, 0, 0, 0, s[1], 0, 0, 0, 0, s[2], 0, 0, 0, 0, 1], neg = t => t.map(x => -x), Z = [0, 0, 0];
  const local = m => { const g = (k, d) => P70(m, k) || d, rp = g('RotationPivot', Z), sp = g('ScalingPivot', Z); return [tr(g('Lcl Translation', Z)), tr(g('RotationOffset', Z)), tr(rp), rot(g('PreRotation', Z)), rot(g('Lcl Rotation', Z)), minv(rot(g('PostRotation', Z))), tr(neg(rp)), tr(g('ScalingOffset', Z)), tr(sp), sc(g('Lcl Scaling', [1, 1, 1])), tr(neg(sp))].reduce(mmul); };
  const wm = new Map(), W = id => { if (wm.has(id)) return wm.get(id); const p = (up.get(id) || []).find(x => byId.get(x)?.name === 'Model'), m = local(byId.get(id)), w = p != null ? mmul(W(p), m) : m; wm.set(id, w); return w; };
  const gs = T('GlobalSettings'), gp = (k, d) => P70(gs, k)?.[0] ?? d, unit = gp('UnitScaleFactor', 1) / 100, upAx = gp('UpAxis', 1); let root = sc([unit, unit, unit]); if (upAx === 2) root = mmul(root, rot([-90, 0, 0]));
  const s = new Soup(), mats = [], mid = new Map(), nm = o => String(o.p[1]).split('\0')[0], matOf = id => { if (mid.has(id)) return mid.get(id); const o = byId.get(id), t = {}; for (const [a, pr] of dn.get(id) || []) { const x = byId.get(a); if (x?.name !== 'Texture') continue; const role = /diffuse|basecolor|base_color/i.test(pr || '') ? 'color' : /emiss/i.test(pr || '') ? 'emission' : /normal|bump/i.test(pr || '') ? 'normal' : null; if (!role) continue; const file = C(x, 'RelativeFilename')?.p[0] || C(x, 'FileName')?.p[0] || nm(x), vid = (dn.get(a) || []).map(q => byId.get(q[0])).find(q => q?.name === 'Video'), ct = C(vid, 'Content')?.p[0]; t[role] = { name: file.split(/[\\/]/).pop(), key: file, ...(ct?.length ? { blob: new Blob([ct]) } : {}) }; } const i = mats.push({ name: nm(o), tex: t }) - 1; mid.set(id, i); return i; };
  for (const g of objs) {
    if (g.name !== 'Geometry' || !C(g, 'Vertices')) continue; const mo = (up.get(g.p[0]) || []).find(x => byId.get(x)?.name === 'Model'); if (mo == null) continue; const model = byId.get(mo), geo = [tr(P70(model, 'GeometricTranslation') || Z), rot(P70(model, 'GeometricRotation') || Z), sc(P70(model, 'GeometricScaling') || [1, 1, 1])].reduce(mmul), M = mmul(mmul(root, W(mo)), geo), im = minv(M);
    const NM = [im[0], im[4], im[8], 0, im[1], im[5], im[9], 0, im[2], im[6], im[10], 0, 0, 0, 0, 1], V = C(g, 'Vertices').p[0].a, I = C(g, 'PolygonVertexIndex').p[0].a, oi = s.objects.push({ name: nm(model) }) - 1, ms = (dn.get(mo) || []).filter(x => byId.get(x[0])?.name === 'Material').map(x => matOf(x[0]));
    const layer = (n, d, ix, k) => { const l = C(g, n); if (!l) return null; const data = C(l, d)?.p[0]?.a, map = C(l, 'MappingInformationType')?.p[0], ref = C(l, 'ReferenceInformationType')?.p[0], id = C(l, ix)?.p[0]?.a; return data && ((c, vi, p) => { let i = map === 'ByPolygonVertex' ? c : /Vert/.test(map) ? vi : map === 'ByPolygon' ? p : 0; if (/Index/.test(ref) && id) i = id[i]; return i < 0 ? null : Array.from(data.subarray(i * k, i * k + k)); }); };
    const NN = layer('LayerElementNormal', 'Normals', 'NormalsIndex', 3), UV = layer('LayerElementUV', 'UV', 'UVIndex', 2), lm = C(g, 'LayerElementMaterial'), ma = lm && C(lm, 'Materials')?.p[0]?.a, bp = C(lm, 'MappingInformationType')?.p[0] === 'ByPolygon'; if (!NN) s.hasN = false;
    let c0 = 0, pi = 0; const key = new Map(); for (let c = 0; c < I.length; c++) {
      if (I[c] >= 0) continue; const f = []; for (let k = c0; k <= c; k++) { const vi = I[k] < 0 ? ~I[k] : I[k], n = NN?.(k, vi, pi), t = UV?.(k, vi, pi) || [0, 0], q = vi + '|' + (n ? n.map(x => x.toFixed(4)) : '') + '|' + t.map(x => x.toFixed(6)); let i = key.get(q); if (i == null) { i = s.pos.length / 3; const a = xf(M, [V[vi * 3], V[vi * 3 + 1], V[vi * 3 + 2]]); s.pos.push(a[0], a[1], a[2]); s.uv.push(t[0], t[1]); if (n) s.nrm.push(...norm(xf(NM, n, 0))); key.set(q, i); } f.push(i); }
      let mt = ms[ma ? ma[bp ? pi : 0] : 0] ?? ms[0]; if (mt == null) { mt = mats.findIndex(x => x.name === 'Default'); if (mt < 0) mt = mats.push({ name: 'Default' }) - 1; } const id = s.mat.length; for (let k = 1; k + 1 < f.length; k++) { s.idx.push(f[0], f[k], f[k + 1]); s.mat.push(mt); s.ob.push(oi); s.poly.push(id); } c0 = c + 1; pi++;
    }
  }
  return { mesh: s.build(), materials: mats };
}

/* ---------- export ---------- */
const safe = s => s.replace(/[^\w\- .()]/g, '_').slice(0, 60);
async function finalPNG(tx) {
  await ensure(tx); const st = S.stacks.get(tx.id), glows = S.p.materials.filter(m => propOf(m, 'emission')?.tex === tx.id).map(m => S.stacks.get(propOf(m, 'color')?.tex)?.glow).filter(Boolean);
  if (tx.role === 'emission' && glows.length) { const t = G.addGlow(st.comp, glows, tx.w, tx.h), d = G.readAll(t, tx.w, tx.h); free(t); return encodePNG(d, tx.w, tx.h); }
  return encodePNG(G.readAll(st.comp, tx.w, tx.h), tx.w, tx.h);
}
/** Every texture of every material at full size, plus a manifest Unity uses to put each one back. */
export async function exportZip() {
  const p = S.p, z = new ZipWriter(), names = new Set(), out = [], extra = new Map(); D.commit(); say.busy('Export');
  try {
    // glow layers need an emission texture to land in
    for (const m of p.materials) { const c = propOf(m, 'color'), t = c && tex(c.tex); if (t?.layers.some(l => l.glow && l.visible) && !propOf(m, 'emission')) { const e = p.materials.find(o => propOf(o, 'color')?.tex === t.id && propOf(o, 'emission')); extra.set(t.id, e ? propOf(e, 'emission').tex : null); } }
    const fileFor = n => { let f = safe(n) || 'Texture', i = 2; while (names.has(f.toLowerCase())) f = safe(n) + '_' + i++; names.add(f.toLowerCase()); return f; }, all = [...p.textures]; let k = 0;
    for (const t of all) {
      say.busy('Export ' + Math.round(k++ / all.length * 100) + '%'); if (!p.materials.some(m => m.props.some(x => x.tex === t.id))) continue; await new Promise(r => setTimeout(r));
      const owners = p.materials.filter(m => propOf(m, 'emission')?.tex === t.id), glow = owners.some(m => tex(propOf(m, 'color')?.tex)?.layers.some(l => l.glow && l.visible)); if (glow) for (const m of owners) { const c = propOf(m, 'color'); if (c) await ensure(tex(c.tex)); }
      const same = pristine(t) && !glow; let blob = same ? await DB.get(`${p.id}/img/${t.id}`) : null, ext = 'png'; if (blob) { const h = new Uint8Array(await blob.slice(0, 4).arrayBuffer()); if (h[0] === 0xff) ext = 'jpg'; else if (h[0] !== 0x89) blob = null; } if (!blob) blob = await finalPNG(t);
      const file = `textures/${fileFor(t.name)}.${ext}`; await z.add(file, blob); out.push({ id: t.id, file, name: t.name, guid: t.guid || '', path: t.path || '', role: t.role, edited: !same, isNew: !!t.isNew, srgb: t.srgb ?? !['normal', 'metallic', 'occlusion'].includes(t.role), width: t.w, height: t.h });
    }
    for (const [cid, eid] of extra) if (!eid) { const t = tex(cid), st = await ensure(t), id = uid(), file = `textures/${fileFor(t.name + '_Emission')}.png`; await z.add(file, await encodePNG(G.readAll(st.glow, t.w, t.h), t.w, t.h)); out.push({ id, file, name: t.name + '_Emission', guid: '', path: t.path || '', role: 'emission', edited: true, isNew: true, srgb: true, width: t.w, height: t.h }); extra.set(cid, id); }
    const has = new Set(out.map(o => o.id)), mats = p.materials.map(m => { const c = propOf(m, 'color'), l = m.props.filter(x => has.has(x.tex)).map(x => ({ prop: x.prop, role: x.role, tex: x.tex, st: x.st })), e = !propOf(m, 'emission') && c && extra.get(c.tex); if (e) l.push({ prop: '_EmissionMap', role: 'emission', tex: e, st: c.st }); return { name: m.name, guid: m.guid || '', path: m.path || '', fileId: m.fileId || '', shader: m.shader || '', slots: m.slots || [], textures: l }; });
    await z.add('manifest.json', JSON.stringify({ app: 'avi-creator', version: 1, kind: 'textures', name: p.name, avatar: p.avatar || null, textures: out, materials: mats }, null, 1)); return { name: safe(p.name) + '_textures.zip', blob: z.blob(), count: out.length };
  } finally { say.done(); }
}
export async function exportOne(tx) { say.busy('Export'); try { return { name: safe(tx.name) + '.png', blob: await finalPNG(tx) }; } finally { say.done(); } }

/* ---------- a figure to try the app without an avatar ---------- */
export async function demo() {
  const s = new Soup(); s.objects = [{ name: 'Body' }, { name: 'Horns' }]; const mats = [{ name: 'Body', cull: 2 }, { name: 'Horns', cull: 2 }];
  const blob = (o, m, box, c, r, n = 40, bend = p => p) => { const at = s.pos.length / 3, k = n >> 1; for (let y = 0; y <= k; y++) for (let x = 0; x <= n; x++) { const a = x / n * 6.28318, b = y / k * Math.PI, d = [Math.sin(b) * Math.sin(a), -Math.cos(b), Math.sin(b) * Math.cos(a)], N = norm([d[0] / r[0], d[1] / r[1], d[2] / r[2]]), q = bend([c[0] + d[0] * r[0], c[1] + d[1] * r[1], c[2] + d[2] * r[2]], d); s.pos.push(...q.map(v => Math.round(v * 1e6) / 1e6)); s.nrm.push(...N); s.uv.push(box[0] + x / n * box[2], box[1] + y / k * box[3]); } for (let y = 0; y < k; y++) for (let x = 0; x < n; x++) { const a = at + y * (n + 1) + x, b = a + 1, e = a + n + 1, f = e + 1, id = s.mat.length; const t = []; if (y) t.push([a, b, f]); if (y < k - 1) t.push([a, f, e]); for (const q of t) { s.idx.push(...q); s.mat.push(m); s.ob.push(o); s.poly.push(id); } } };
  blob(0, 0, [0.02, 0.52, 0.46, 0.46], [0, 1.42, 0], [0.27, 0.25, 0.24], 72); blob(0, 0, [0.52, 0.52, 0.46, 0.46], [0, 0.86, 0], [0.2, 0.34, 0.15], 56);
  for (const q of [-1, 1]) { const u = q < 0 ? 0.02 : 0.27; blob(0, 0, [u, 0.27, 0.22, 0.22], [q * 0.33, 0.95, 0], [0.065, 0.26, 0.065], 28, p => [p[0] + (1.2 - p[1]) * q * 0.18, p[1], p[2]]); blob(0, 0, [u, 0.02, 0.22, 0.22], [q * 0.11, 0.34, 0], [0.09, 0.36, 0.09], 28); blob(0, 0, [u + 0.5, 0.02, 0.22, 0.22], [q * 0.11, 0.05, 0.05], [0.08, 0.055, 0.14], 24); blob(1, 1, [q < 0 ? 0.02 : 0.52, 0.02, 0.46, 0.96], [q * 0.15, 1.72, 0.02], [0.05, 0.17, 0.05], 24, p => [p[0] + (p[1] - 1.6) ** 2 * q * 2, p[1], p[2]]); }
  const tx = (name, bg) => ({ id: uid(), name, role: 'color', w: 2048, h: 2048, bg, isNew: true, layers: [{ id: uid(), type: 'fill', name: 'Fill 1', visible: true, opacity: 1, blend: 0, px: uid(), fill: { kind: 'solid', color: bg } }, { id: uid(), type: 'paint', name: 'Paint 1', visible: true, opacity: 1, blend: 0, px: uid() }] });
  const t = [tx('Body', [0.93, 0.9, 0.88]), tx('Horns', [0.2, 0.2, 0.24])]; const materials = mats.map((m, i) => ({ id: uid(), ...m, mode: 0, props: [{ prop: '_MainTex', role: 'color', tex: t[i].id, st: [1, 1, 0, 0] }] })); return finish({ name: 'Demo', materials, textures: t }, s.build(), new Map());
}
