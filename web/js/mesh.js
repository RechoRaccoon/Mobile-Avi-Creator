// The model as one triangle soup with welded connectivity: ray picking, polygon and linked selection, AO and curvature.
import { sub, cross, norm, dot } from './math.js';

export class Model {
  /** d: {pos, nrm?, uv, idx, triMat, triObj, poly?, objects:[{name,path,hidden}]} */
  constructor(d) {
    Object.assign(this, d);
    this.nt = this.idx.length / 3; this.nv = this.pos.length / 3;
    this.sel = new Uint8Array(this.nt); this.hidden = new Uint8Array(this.nt); this.selCount = 0;
    if (!this.uv) this.uv = new Float32Array(this.nv * 2);
    this.bounds(); this.weld();
    if (!this.nrm) this.makeNormals();
    this.connect(); if (!this.poly) this.findQuads(); this.polyLists(); this.buildBVH();
  }
  bounds() {
    const lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9], p = this.pos;
    for (let i = 0; i < p.length; i++) { const a = i % 3; if (p[i] < lo[a]) lo[a] = p[i]; if (p[i] > hi[a]) hi[a] = p[i]; }
    this.lo = lo; this.hi = hi; this.center = lo.map((l, i) => (l + hi[i]) / 2);
    this.size = Math.max(1e-6, Math.hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]));
  }
  /** Importers split vertices at UV seams and hard edges. Welding by position (per object) restores the real topology. */
  weld() {
    const { pos, idx, nv, nt } = this, q = 1 / (this.size * 1e-6), obj = new Int32Array(nv).fill(-1);
    for (let t = 0; t < nt; t++) for (let k = 0; k < 3; k++) obj[idx[t * 3 + k]] = this.triObj[t];
    let cap = 1; while (cap < nv * 2) cap <<= 1;
    const table = new Int32Array(cap).fill(-1), w = this.w = new Uint32Array(nv), kx = new Int32Array(nv), ky = new Int32Array(nv), kz = new Int32Array(nv);
    for (let i = 0; i < nv; i++) {
      kx[i] = Math.round(pos[i * 3] * q); ky[i] = Math.round(pos[i * 3 + 1] * q); kz[i] = Math.round(pos[i * 3 + 2] * q);
      let h = (Math.imul(kx[i], 73856093) ^ Math.imul(ky[i], 19349663) ^ Math.imul(kz[i], 83492791) ^ Math.imul(obj[i], 2654435)) >>> 0;
      for (h ^= h >>> 15; ; h++) {
        const s = h & (cap - 1), j = table[s];
        if (j < 0) { table[s] = i; w[i] = i; break; }
        if (kx[j] === kx[i] && ky[j] === ky[i] && kz[j] === kz[i] && obj[j] === obj[i]) { w[i] = j; break; }
      }
    }
  }
  makeNormals() {
    const { pos, idx, w } = this, n = this.nrm = new Float32Array(this.nv * 3);
    for (let i = 0; i < idx.length; i += 3) {
      const c = this.faceCross(i / 3);
      for (let k = 0; k < 3; k++) { const v = w[idx[i + k]] * 3; n[v] += c[0]; n[v + 1] += c[1]; n[v + 2] += c[2]; }
    }
    for (let i = 0; i < this.nv; i++) { const j = w[i] * 3, u = norm([n[j], n[j + 1], n[j + 2]]); if (w[i] === i) n.set(u, i * 3); else n.copyWithin(i * 3, j, j + 3); }
  }
  P(v) { const p = this.pos; v *= 3; return [p[v], p[v + 1], p[v + 2]]; }
  faceCross(t) { const i = this.idx, a = this.P(i[t * 3]); return cross(sub(this.P(i[t * 3 + 1]), a), sub(this.P(i[t * 3 + 2]), a)); }
  /** Half-edges that share an edge form a ring, so edges with more than two faces still link all of them, as in Blender. */
  connect() {
    const { idx, w, nt } = this, n = nt * 3, ring = this.ring = new Int32Array(n);
    let cap = 1; while (cap < n * 2) cap <<= 1;
    const table = new Int32Array(cap).fill(-1);
    const lo = new Uint32Array(n), hi = new Uint32Array(n);
    for (let e = 0; e < n; e++) {
      const t = e - e % 3, a = w[idx[e]], b = w[idx[t + (e + 1) % 3]];
      lo[e] = Math.min(a, b); hi[e] = Math.max(a, b); ring[e] = e;
      let h = (Math.imul(lo[e], 73856093) ^ Math.imul(hi[e], 19349663)) >>> 0;
      for (h ^= h >>> 15; ; h++) {
        const s = h & (cap - 1), j = table[s];
        if (j < 0) { table[s] = e; break; }
        if (lo[j] === lo[e] && hi[j] === hi[e]) { ring[e] = ring[j]; ring[j] = e; break; }
      }
    }
  }
  /** Does the walk stop between half-edges e and f? Same choices as Blender's Select Linked "Delimit". */
  blocked(e, f, d) {
    const { idx, w, uv, nrm, triMat } = this, te = e / 3 | 0, tf = f / 3 | 0;
    if (d.material && triMat[te] !== triMat[tf]) return true;
    let a = idx[e], b = idx[te * 3 + (e + 1) % 3], c = idx[f], g = idx[tf * 3 + (f + 1) % 3];
    const same = w[a] === w[c]; // both faces run along the edge the same way: opposite orientation
    if (d.normal && same) return true;
    if (!same) { const x = c; c = g; g = x; }
    const uvd = (i, j) => Math.abs(uv[i * 2] - uv[j * 2]) > 1e-5 || Math.abs(uv[i * 2 + 1] - uv[j * 2 + 1]) > 1e-5;
    if (d.uv && (uvd(a, c) || uvd(b, g))) return true;
    const nd = (i, j) => nrm[i * 3] * nrm[j * 3] + nrm[i * 3 + 1] * nrm[j * 3 + 1] + nrm[i * 3 + 2] * nrm[j * 3 + 2] < 0.98;
    return !!(d.sharp && nd(a, c) && nd(b, g));
  }
  /** Blender's "L": every face reachable from this one across shared edges. Hidden faces are never walked. */
  linked(tri, delimit = {}) {
    const seen = new Uint8Array(this.nt), out = [tri], ring = this.ring; seen[tri] = 1;
    for (let i = 0; i < out.length; i++) for (let k = 0; k < 3; k++) {
      const e = out[i] * 3 + k;
      for (let f = ring[e]; f !== e; f = ring[f]) {
        const t = f / 3 | 0;
        if (!seen[t] && !this.hidden[t] && !this.blocked(e, f, delimit)) { seen[t] = 1; out.push(t); }
      }
    }
    return this.wholePolys(out);
  }
  /** Unity only stores triangles; the two halves of a quad sit next to each other and share their longest edge. */
  findQuads() {
    const { nt, idx, w, ring, triMat, triObj } = this, poly = this.poly = new Uint32Array(nt);
    const elen = e => { const t = e - e % 3, a = this.P(idx[e]), b = this.P(idx[t + (e + 1) % 3]); return Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); };
    for (let t = 0; t < nt; t++) {
      poly[t] = t;
      if (t + 1 >= nt || triMat[t] !== triMat[t + 1] || triObj[t] !== triObj[t + 1]) continue;
      for (let k = 0; k < 3; k++) {
        const e = t * 3 + k; let f = ring[e];
        while (f !== e && (f / 3 | 0) !== t + 1) f = ring[f];
        if (f === e) continue;
        const L = elen(e) * 1.02, long = [0, 1, 2].every(i => elen(t * 3 + i) <= L && elen((t + 1) * 3 + i) <= L);
        const na = norm(this.faceCross(t)), nb = norm(this.faceCross(t + 1));
        if (long && dot(na, nb) > 0.7 && !this.blocked(e, f, { uv: true })) { poly[t + 1] = t; t++; }
        break;
      }
    }
  }
  polyLists() {
    const m = this.polyNext = new Int32Array(this.nt), last = new Map();
    for (let t = 0; t < this.nt; t++) { const p = this.poly[t], l = last.get(p); m[t] = l ? l[0] : t; if (l) { m[l[1]] = t; l[1] = t; } else last.set(p, [t, t]); }
  }
  polygon(t) { const o = [t]; for (let u = this.polyNext[t]; u !== t; u = this.polyNext[u]) o.push(u); return o; }
  wholePolys(list) {
    const s = new Set(list);
    for (const t of list) for (let u = this.polyNext[t]; u !== t; u = this.polyNext[u]) s.add(u);
    return [...s];
  }
  select(list, on) { for (const t of list) if (!this.hidden[t]) this.sel[t] = on ? 1 : 0; this.recount(); }
  recount() { let n = 0; for (let i = 0; i < this.nt; i++) n += this.sel[i]; this.selCount = n; }
  grow(dir) {
    const { idx, w, nt, sel, hidden } = this, mark = new Uint8Array(this.nv), want = dir > 0 ? 1 : 0, out = sel.slice();
    for (let t = 0; t < nt; t++) if (!hidden[t] && sel[t] === want) for (let k = 0; k < 3; k++) mark[w[idx[t * 3 + k]]] = 1;
    for (let t = 0; t < nt; t++) if (!hidden[t] && sel[t] !== want && (mark[w[idx[t * 3]]] || mark[w[idx[t * 3 + 1]]] || mark[w[idx[t * 3 + 2]]])) for (const u of this.polygon(t)) out[u] = want;
    this.sel = out; this.recount();
  }
  selected() { const o = []; for (let t = 0; t < this.nt; t++) if (this.sel[t]) o.push(t); return o; }

  buildBVH() {
    const { pos, idx, nt } = this, box = new Float32Array(nt * 6), cen = new Float32Array(nt * 3), order = this.order = new Uint32Array(nt);
    for (let t = 0; t < nt; t++) {
      order[t] = t;
      for (let a = 0; a < 3; a++) {
        const x = pos[idx[t * 3] * 3 + a], y = pos[idx[t * 3 + 1] * 3 + a], z = pos[idx[t * 3 + 2] * 3 + a];
        box[t * 6 + a] = Math.min(x, y, z); box[t * 6 + 3 + a] = Math.max(x, y, z); cen[t * 3 + a] = (x + y + z) / 3;
      }
    }
    const max = Math.max(1, nt * 2), nb = this.nodeBox = new Float32Array(max * 6), nl = this.nodeL = new Int32Array(max), nc = this.nodeC = new Int32Array(max);
    let used = 1; const stack = [[0, 0, nt]];
    while (stack.length) {
      const [n, s, e] = stack.pop(), o = n * 6; let cl = [1e9, 1e9, 1e9], ch = [-1e9, -1e9, -1e9];
      nb.fill(1e9, o, o + 3); nb.fill(-1e9, o + 3, o + 6);
      for (let i = s; i < e; i++) { const t = order[i]; for (let a = 0; a < 3; a++) {
        nb[o + a] = Math.min(nb[o + a], box[t * 6 + a]); nb[o + 3 + a] = Math.max(nb[o + 3 + a], box[t * 6 + 3 + a]);
        const c = cen[t * 3 + a]; if (c < cl[a]) cl[a] = c; if (c > ch[a]) ch[a] = c; } }
      if (e - s <= 4) { nl[n] = s; nc[n] = e - s; continue; }
      let ax = 0; for (let a = 1; a < 3; a++) if (ch[a] - cl[a] > ch[ax] - cl[ax]) ax = a;
      const mid = (cl[ax] + ch[ax]) / 2; let i = s, j = e - 1;
      while (i <= j) { if (cen[order[i] * 3 + ax] < mid) i++; else { const x = order[i]; order[i] = order[j]; order[j--] = x; } }
      if (i === s || i === e) i = (s + e) >> 1;
      const l = used; used += 2; nl[n] = l; nc[n] = 0; stack.push([l, s, i], [l + 1, i, e]);
    }
  }
  /** cull: per-material 0 none, 1 front, 2 back. all: test hidden faces too. */
  raycast(o, d, { cull, max = 1e9, all = false, skip = -1 } = {}) {
    const { pos, idx, order, nodeBox: nb, nodeL: nl, nodeC: nc, hidden, triMat } = this;
    if (!this.nt) return null;
    d = d.map(x => Math.abs(x) < 1e-12 ? 1e-12 : x); const ix = 1 / d[0], iy = 1 / d[1], iz = 1 / d[2], st = [0]; let best = max, hit = -1, hu = 0, hv = 0;
    while (st.length) {
      const n = st.pop(), b = n * 6;
      let t1 = (nb[b] - o[0]) * ix, t2 = (nb[b + 3] - o[0]) * ix, lo = Math.min(t1, t2), hi = Math.max(t1, t2);
      t1 = (nb[b + 1] - o[1]) * iy; t2 = (nb[b + 4] - o[1]) * iy; lo = Math.max(lo, Math.min(t1, t2)); hi = Math.min(hi, Math.max(t1, t2));
      t1 = (nb[b + 2] - o[2]) * iz; t2 = (nb[b + 5] - o[2]) * iz; lo = Math.max(lo, Math.min(t1, t2)); hi = Math.min(hi, Math.max(t1, t2));
      if (!(hi >= Math.max(lo, 0)) || lo > best) continue;
      if (!nc[n]) { st.push(nl[n], nl[n] + 1); continue; }
      for (let i = nl[n], e = i + nc[n]; i < e; i++) {
        const t = order[i]; if ((hidden[t] && !all) || t === skip) continue;
        const A = idx[t * 3] * 3, B = idx[t * 3 + 1] * 3, C = idx[t * 3 + 2] * 3;
        const e1x = pos[B] - pos[A], e1y = pos[B + 1] - pos[A + 1], e1z = pos[B + 2] - pos[A + 2], e2x = pos[C] - pos[A], e2y = pos[C + 1] - pos[A + 1], e2z = pos[C + 2] - pos[A + 2];
        const px = d[1] * e2z - d[2] * e2y, py = d[2] * e2x - d[0] * e2z, pz = d[0] * e2y - d[1] * e2x, det = e1x * px + e1y * py + e1z * pz;
        if (Math.abs(det) < 1e-20) continue;
        if (cull) { const c = cull[triMat[t]]; if ((c === 2 && det < 0) || (c === 1 && det > 0)) continue; }
        const inv = 1 / det, tx = o[0] - pos[A], ty = o[1] - pos[A + 1], tz = o[2] - pos[A + 2], u = (tx * px + ty * py + tz * pz) * inv; if (u < 0 || u > 1) continue;
        const qx = ty * e1z - tz * e1y, qy = tz * e1x - tx * e1z, qz = tx * e1y - ty * e1x, v = (d[0] * qx + d[1] * qy + d[2] * qz) * inv; if (v < 0 || u + v > 1) continue;
        const k = (e2x * qx + e2y * qy + e2z * qz) * inv; if (k > 1e-7 && k < best) { best = k; hit = t; hu = u; hv = v; }
      }
    }
    if (hit < 0) return null;
    return this.surface(hit, 1 - hu - hv, hu, hv, [o[0] + d[0] * best, o[1] + d[1] * best, o[2] + d[2] * best], best);
  }
  surface(tri, a, b, c, p, t) {
    const { idx, nrm, uv } = this, A = idx[tri * 3], B = idx[tri * 3 + 1], C = idx[tri * 3 + 2];
    const mix = (s, n, k) => s[A * n + k] * a + s[B * n + k] * b + s[C * n + k] * c;
    let n = [mix(nrm, 3, 0), mix(nrm, 3, 1), mix(nrm, 3, 2)]; n = dot(n, n) > 1e-8 ? norm(n) : norm(this.faceCross(tri));
    return { tri, p, n, uv: [mix(uv, 2, 0), mix(uv, 2, 1)], t };
  }
  queryBox(lo, hi, cb) {
    const { order, nodeBox: nb, nodeL: nl, nodeC: nc, pos, idx } = this, st = [0]; if (!this.nt) return;
    while (st.length) {
      const n = st.pop(), b = n * 6;
      if (nb[b] > hi[0] || nb[b + 3] < lo[0] || nb[b + 1] > hi[1] || nb[b + 4] < lo[1] || nb[b + 2] > hi[2] || nb[b + 5] < lo[2]) continue;
      if (!nc[n]) { st.push(nl[n], nl[n] + 1); continue; }
      for (let i = nl[n], e = i + nc[n]; i < e; i++) {
        const t = order[i], A = idx[t * 3] * 3, B = idx[t * 3 + 1] * 3, C = idx[t * 3 + 2] * 3; let ok = true;
        for (let a = 0; a < 3 && ok; a++) { const x = pos[A + a], y = pos[B + a], z = pos[C + a]; ok = Math.min(x, y, z) <= hi[a] && Math.max(x, y, z) >= lo[a]; }
        if (ok) cb(t);
      }
    }
  }
  /** Nearest visible surface point within r, optionally limited to triangles that pass a test (which then decides about hidden ones too). */
  closest(p, r, test) {
    let best = null, bd = r * r;
    this.queryBox([p[0] - r, p[1] - r, p[2] - r], [p[0] + r, p[1] + r, p[2] + r], t => {
      if (test ? !test(t) : this.hidden[t]) return;
      const i = this.idx, w = closestBary(p, this.P(i[t * 3]), this.P(i[t * 3 + 1]), this.P(i[t * 3 + 2])), d = (w.p[0] - p[0]) ** 2 + (w.p[1] - p[1]) ** 2 + (w.p[2] - p[2]) ** 2;
      if (d < bd) { bd = d; best = [t, w]; }
    });
    return best && this.surface(best[0], ...best[1].b, best[1].p, Math.sqrt(bd));
  }

  /** Per-vertex curvature: 0.5 flat, above convex, below concave. */
  curvature() {
    if (this.curv) return this.curv;
    const { idx, w, nv, nrm } = this, sum = new Float32Array(nv), cnt = new Float32Array(nv), n = new Float32Array(nv * 3);
    for (let i = 0; i < nv; i++) for (let a = 0; a < 3; a++) n[w[i] * 3 + a] += nrm[i * 3 + a];
    const N = v => norm([n[v * 3], n[v * 3 + 1], n[v * 3 + 2]]);
    for (let e = 0; e < idx.length; e++) {
      const a = w[idx[e]], b = w[idx[e - e % 3 + (e + 1) % 3]], d = sub(this.P(b), this.P(a)), l = Math.hypot(...d); if (l < 1e-9) continue;
      const c = dot(sub(N(b), N(a)), d) / l; sum[a] += c; sum[b] += c; cnt[a]++; cnt[b]++;
    }
    let cur = new Float32Array(nv); for (let i = 0; i < nv; i++) if (w[i] === i) cur[i] = cnt[i] ? sum[i] / cnt[i] : 0;
    const out = new Float32Array(nv); for (let i = 0; i < nv; i++) out[i] = 0.5 + 0.5 * Math.tanh(cur[w[i]] * 2.5);
    return this.curv = out;
  }
  /** Per-vertex ambient occlusion by ray casting, in slices so the UI keeps moving. */
  async occlusion(progress) {
    if (this.ao) return this.ao;
    const { nv, w, nrm } = this, ao = new Float32Array(nv).fill(1), R = 20, far = this.size * 0.12, dirs = [];
    for (let i = 0; i < R; i++) { const z = 1 - (i + 0.5) / R * 0.95, a = i * 2.39996, s = Math.sqrt(1 - z * z); dirs.push([Math.cos(a) * s, Math.sin(a) * s, z]); }
    let last = performance.now();
    for (let i = 0; i < nv; i++) {
      if (w[i] !== i) continue;
      const n = norm([nrm[i * 3], nrm[i * 3 + 1], nrm[i * 3 + 2]]), t = norm(cross(Math.abs(n[1]) < 0.9 ? [0, 1, 0] : [1, 0, 0], n)), b = cross(n, t), p = this.P(i);
      const o = [p[0] + n[0] * this.size * 1e-4, p[1] + n[1] * this.size * 1e-4, p[2] + n[2] * this.size * 1e-4]; let occ = 0;
      for (const d of dirs) { const h = this.raycast(o, [t[0] * d[0] + b[0] * d[1] + n[0] * d[2], t[1] * d[0] + b[1] * d[1] + n[1] * d[2], t[2] * d[0] + b[2] * d[1] + n[2] * d[2]], { max: far, all: true }); if (h) occ += 1 - h.t / far; }
      ao[i] = 1 - occ / R;
      if (performance.now() - last > 24) { progress?.(i / nv); await new Promise(r => setTimeout(r)); last = performance.now(); }
    }
    for (let i = 0; i < nv; i++) ao[i] = ao[w[i]];
    return this.ao = ao;
  }
}

function closestBary(p, a, b, c) {
  const ab = sub(b, a), ac = sub(c, a), ap = sub(p, a), d1 = dot(ab, ap), d2 = dot(ac, ap), R = (u, v, w) => ({ b: [u, v, w], p: [a[0] * u + b[0] * v + c[0] * w, a[1] * u + b[1] * v + c[1] * w, a[2] * u + b[2] * v + c[2] * w] });
  if (d1 <= 0 && d2 <= 0) return R(1, 0, 0);
  const bp = sub(p, b), d3 = dot(ab, bp), d4 = dot(ac, bp); if (d3 >= 0 && d4 <= d3) return R(0, 1, 0);
  const vc = d1 * d4 - d3 * d2; if (vc <= 0 && d1 >= 0 && d3 <= 0) { const v = d1 / (d1 - d3 || 1); return R(1 - v, v, 0); }
  const cp = sub(p, c), d5 = dot(ab, cp), d6 = dot(ac, cp); if (d6 >= 0 && d5 <= d6) return R(0, 0, 1);
  const vb = d5 * d2 - d1 * d6; if (vb <= 0 && d2 >= 0 && d6 <= 0) { const w = d2 / (d2 - d6 || 1); return R(1 - w, 0, w); }
  const va = d3 * d6 - d5 * d4; if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { const w = (d4 - d3) / (d4 - d3 + d5 - d6 || 1); return R(0, 1 - w, w); }
  const s = 1 / (va + vb + vc || 1), v = vb * s, w = vc * s; return R(1 - v - w, v, w);
}
