// Camera and rendering: flat, shaded, emissive and Poiyomi-style looks, selection overlay, wireframe, and the 2D UV view.
import { gl, program, texture, target, free, depthTarget } from './gl.js';
import { S, propOf, shown, shownGlow, curTex, ctxOf, redraw } from './doc.js';
import { E } from './engine.js';
import { perspective, lookAt, mmul, minv, xf, norm, sub, add, mul, mad, cross, dist, clamp, dot } from './math.js';

export const cam = { yaw: 0, pitch: 0.05, dist: 3, target: [0, 1, 0], fov: 35, uv: { x: 0.5, y: 0.5, z: 1 }, vy: 0, vp: 0 };
export const V = { w: 1, h: 1, dpr: 1, uvMode: false, vp: null, inv: null, eye: null, near: 0.01, far: 100, canvas: null };
export const LOOK = { pivotPoint: false, mode: 'poiyomi', bg: 0.13, wire: false, light: 35, lightY: 40, shadow: 0.45, soft: 0.12, edge: 0.45, rim: 0.12, outline: 0, spec: 0.3, emission: 1, bloom: 0.6, ambient: 0.35, uvWire: true, normals: true };

const VS = `layout(location=0) in vec3 aP;layout(location=1) in vec3 aN;layout(location=2) in vec2 aU;uniform mat4 uVP;uniform vec4 uST;uniform float uPush,uZ;uniform int uFlat;uniform vec4 uUV;out vec3 vP;out vec3 vN;out vec2 vU;
void main(){vP=aP;vN=aN;vU=aU*uST.xy+uST.zw;if(uFlat==1){gl_Position=vec4((vU-uUV.xy)*uUV.zw,0,1);return;}gl_Position=uVP*vec4(aP+aN*uPush,1);gl_Position.z-=uZ*gl_Position.w;}`;
const FS = `in vec3 vP;in vec3 vN;in vec2 vU;out vec4 o;uniform sampler2D uC,uE,uG,uNM,uMM;uniform vec4 uTint,uETint;uniform vec4 uSTC,uSTE,uSTN,uSTM;uniform vec3 uEye,uL;uniform int uMode,uHasC,uHasE,uHasG,uHasN,uHasM,uAlpha,uOnly;uniform float uCut,uShadow,uSoft,uEdge,uRim,uSpec,uEm,uAmb;
vec2 T(vec4 s){return vU*s.xy+s.zw;}
void main(){if(uOnly==1&&uAlpha==0&&uHasE==0&&uHasG==0){o=vec4(0,0,0,1);return;}vec4 c=uHasC==1?texture(uC,T(uSTC))*uTint:uTint;float al=c.a;if(uAlpha==1){al=clamp((al-uCut)/max(fwidth(al),1e-4)+.5,0.,1.);if(al<.5)discard;al=1.;}else if(uAlpha==0)al=1.;else if(al<.004)discard;
 vec3 em=vec3(0);if(uHasE==1)em+=texture(uE,T(uSTE)).rgb*uETint.rgb*uETint.a;if(uHasG==1)em+=texture(uG,T(uSTC)).rgb;em*=uEm;
 if(uOnly==1){o=vec4(em,1);return;}
 vec3 V=normalize(uEye-vP),n=normalize(vN);if(!gl_FrontFacing)n=-n;
 if(uHasN==1){vec2 u=T(uSTN);vec3 dp1=dFdx(vP),dp2=dFdy(vP);vec2 d1=dFdx(u),d2=dFdy(u);vec3 a=cross(dp2,n),b=cross(n,dp1);vec3 t=a*d1.x+b*d2.x,bt=a*d1.y+b*d2.y;float m=max(dot(t,t),dot(bt,bt));if(m>1e-20){float k=inversesqrt(m);vec3 x=texture(uNM,u).xyz*2.-1.;n=normalize(t*k*x.x+bt*k*x.y+n*max(x.z,.05));}}
 vec3 r;float metal=0.,rough=.6;if(uHasM==1){vec4 m=texture(uMM,T(uSTM));metal=m.r;rough=1.-m.a*.95;}
 if(uMode==0)r=c.rgb+em;
 else if(uMode==2)r=c.rgb*.10*(.5+.5*max(dot(n,V),0.))+em;
 else{vec3 L=normalize(uL),H=normalize(L+V);float nl=dot(n,L),nh=max(dot(n,H),0.),nv=max(dot(n,V),0.);
  if(uMode==1){vec3 b=pow(c.rgb,vec3(2.2));float a=max(rough*rough,.02),a2=a*a,d=a2/(3.1416*pow(nh*nh*(a2-1.)+1.,2.));vec3 f0=mix(vec3(.04),b,metal),F=f0+(1.-f0)*pow(1.-max(dot(H,V),0.),5.);
   vec3 amb=mix(vec3(.16),vec3(.75),n.y*.5+.5)*(.4+uAmb*1.4);vec3 R=reflect(-V,n);vec3 env=mix(vec3(.05),vec3(1.),smoothstep(-.3,.9,R.y))*(1.-rough*.7);
   r=b*(1.-metal)*(amb+max(nl,0.)*1.9*(1.-uShadow*.3))+F*min(d*.25,8.)*max(nl,0.)*uSpec*4.+env*(f0+(1.-f0)*pow(1.-nv,5.)*.3)*(metal*.9+uSpec*.25)*(.4+uAmb);r=pow(clamp(r/(1.+max(r-1.,0.)*.5),0.,1.),vec3(1./2.2))+em;}
  else{float h=nl*.5+.5,s=smoothstep(uEdge-uSoft-.002,uEdge+uSoft+.002,h);vec3 sh=c.rgb*mix(vec3(1),pow(max(c.rgb,vec3(.02)),vec3(.25))*vec3(.93,.92,1.),uShadow);sh*=1.-uShadow*.55;
   r=mix(sh,c.rgb,s);float ri=smoothstep(.55,.75,pow(1.-nv,1.5)+.12*nl);r+=c.rgb*ri*uRim*(.4+.6*s)+ri*uRim*.12;r+=smoothstep(.9,.95,pow(nh,mix(20.,90.,1.-rough)))*uSpec*(metal*.8+.1)*s;r=min(r,1.)+em;}}
 o=vec4(r,al);}`;
const FS_COL = `uniform vec4 uCol;uniform float uT;out vec4 o;uniform int uStripe;void main(){float s=uStripe==1?step(.5,fract((gl_FragCoord.x+gl_FragCoord.y)/uT)):1.;o=uStripe==1?mix(vec4(0,0,0,uCol.a*.55),uCol,s):uCol;o.rgb*=o.a;}`;
const VS_FS = `out vec2 vU;void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);vU=p;gl_Position=vec4(p*2.-1.,0,1);}`;
const FS_BLUR = `in vec2 vU;uniform sampler2D uS;uniform vec2 uD;out vec4 o;void main(){vec4 a=texture(uS,vU)*.227;float w[4]=float[](.194,.121,.054,.016);for(int i=0;i<4;i++){vec2 d=uD*(float(i)*1.6+1.2);a+=(texture(uS,vU+d)+texture(uS,vU-d))*w[i];}o=a;}`;
const FS_ADD = `in vec2 vU;uniform sampler2D uS;uniform float uK;out vec4 o;void main(){o=vec4(texture(uS,vU).rgb*uK,0);}`;
const FS_UVBG = `in vec2 vU;uniform vec4 uUV;uniform sampler2D uC,uG;uniform int uHasG;uniform vec2 uRes;out vec4 o;void main(){vec2 u=(vU*2.-1.)/uUV.zw+uUV.xy;if(u.x<0.||u.y<0.||u.x>1.||u.y>1.)discard;vec4 c=texture(uC,u);vec2 g=floor(gl_FragCoord.xy/uRes);float k=mod(g.x+g.y,2.)*.12+.3;vec3 r=mix(vec3(k),c.rgb,.35+.65*c.a);if(uHasG==1)r+=texture(uG,u).rgb;o=vec4(r,1);}`;
const FS_CAP = `in vec3 vP;in vec3 vN;in vec2 vU;out vec4 o;uniform sampler2D uC;uniform highp isampler2D uOff;uniform int uUse;void main(){vec2 u=fract(vU);if(uUse==1){ivec2 s=textureSize(uC,0),p=min(ivec2(u*vec2(s)),s-1);p=clamp(p+texelFetch(uOff,p,0).xy,ivec2(0),s-1);o=texelFetch(uC,p,0);}else o=vec4(texture(uC,vU).rgb,1);}`;

const FS_SHOT = `in vec2 vU;uniform sampler2D uS;uniform vec2 uK,uD;uniform float uBg;out vec4 o;void main(){vec2 u=(vec2(vU.x,1.-vU.y)-.5)*uK+.5;if(u.x<0.||u.y<0.||u.x>1.||u.y>1.){o=vec4(vec3(uBg),1);return;}o=vec4((texture(uS,u+uD).rgb+texture(uS,u-uD).rgb+texture(uS,u+uD*vec2(1,-1)).rgb+texture(uS,u-uD*vec2(1,-1)).rgb)*.25,1);}`;

let uploaded = null, P, vao, buf = {}, groups = [], lineCount = 0, selCount = 0, stroked = null, bloomA, bloomB, bloomC, cap;
export function initView(canvas) {
  V.canvas = canvas; P = { mesh: program(VS, FS), col: program(VS, FS_COL), blur: program(VS_FS, FS_BLUR), add: program(VS_FS, FS_ADD), uv: program(VS_FS, FS_UVBG), cap: program(VS, FS_CAP) };
  P.empty = gl.createVertexArray();
}
let detail = 1; // share of the full resolution, lowered only while things move
export function setDetail(k) { if (k !== detail) { detail = k; resize(); } }
export const getDetail = () => detail;
export function resize() {
  const c = V.canvas, dpr = Math.min(window.devicePixelRatio || 1, 3), r = c.getBoundingClientRect(), w = Math.max(1, Math.round(r.width * dpr * detail)), h = Math.max(1, Math.round(r.height * dpr * detail));
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; } V.w = r.width; V.h = r.height; V.dpr = dpr; redraw();
}
/** Uploads the model once; index buffers are rebuilt when faces are hidden, shown or selected. */
export function uploadModel() {
  const m = S.model; uploaded = m; if (vao) { gl.deleteVertexArray(vao); for (const b of Object.values(buf)) gl.deleteBuffer(b); } buf = {}; vao = gl.createVertexArray(); gl.bindVertexArray(vao);
  [[0, 3, m.pos], [1, 3, m.nrm], [2, 2, m.uv]].forEach(([l, n, d]) => { buf[l] = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, buf[l]); gl.bufferData(gl.ARRAY_BUFFER, d, gl.STATIC_DRAW); gl.enableVertexAttribArray(l); gl.vertexAttribPointer(l, n, gl.FLOAT, false, 0, 0); });
  buf.i = gl.createBuffer(); buf.s = gl.createBuffer(); buf.l = gl.createBuffer(); gl.bindVertexArray(null);
}
export function updateIndices() {
  const m = S.model, nm = S.p.materials.length, cnt = new Uint32Array(nm + 1); let vis = 0, sel = 0;
  for (let t = 0; t < m.nt; t++) if (!m.hidden[t]) { cnt[m.triMat[t] + 1]++; vis++; if (m.sel[t]) sel++; }
  for (let i = 0; i < nm; i++) cnt[i + 1] += cnt[i];
  const ix = new Uint32Array(vis * 3), sx = new Uint32Array(sel * 3), at = cnt.slice(); let s = 0;
  for (let t = 0; t < m.nt; t++) if (!m.hidden[t]) { const o = at[m.triMat[t]]++ * 3; for (let k = 0; k < 3; k++) { ix[o + k] = m.idx[t * 3 + k]; if (m.sel[t]) sx[s++] = m.idx[t * 3 + k]; } }
  groups = Array.from({ length: nm }, (_, i) => ({ mat: i, at: cnt[i] * 3, n: (cnt[i + 1] - cnt[i]) * 3 })).filter(g => g.n);
  gl.bindVertexArray(null); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.i); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, ix, gl.STATIC_DRAW); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.s); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, sx, gl.STATIC_DRAW); selCount = sx.length; stroked = null; redraw();
}
function buildLines() { // polygon edges, so quads show without their diagonal
  const m = S.model, o = []; for (let e = 0; e < m.idx.length; e++) { const t = e / 3 | 0; if (m.hidden[t]) continue; let skip = false; for (let f = m.ring[e]; f !== e; f = m.ring[f]) { const u = f / 3 | 0; if (m.poly[u] === m.poly[t]) skip = true; } if (!skip) o.push(m.idx[e], m.idx[e - e % 3 + (e + 1) % 3]); }
  gl.bindVertexArray(null); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.l); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, new Uint32Array(o), gl.STATIC_DRAW); lineCount = o.length; stroked = m;
}

/* ---------- camera ---------- */
export const eyeDir = () => [Math.sin(cam.yaw) * Math.cos(cam.pitch), Math.sin(cam.pitch), Math.cos(cam.yaw) * Math.cos(cam.pitch)];
export function updateCam() {
  const d = eyeDir(), size = S.model?.size || 1; V.dir = d; V.eye = mad(cam.target, d, cam.dist); V.near = Math.max(size * 0.0005, (cam.dist - size * 2) * 0.5, cam.dist * 0.01); V.far = cam.dist + size * 3;
  const up = Math.cos(cam.pitch) >= 0 ? [0, 1, 0] : [0, -1, 0], view = lookAt(V.eye, cam.target, up), a = V.w / V.h, f = cam.fov * Math.PI / 180; V.fovy = a < 1 ? f : 2 * Math.atan(Math.tan(f / 2)); V.vp = mmul(perspective(V.fovy, a, V.near, V.far), view); V.inv = minv(V.vp);
  V.right = [view[0], view[4], view[8]]; V.up = [view[1], view[5], view[9]];
}
const reach = (h, w, a) => { const t = Math.tan(cam.fov * Math.PI / 360); return Math.max(h / t, w / (t * a)) * 1.15 + Math.min(w, h); };
/** How far back the whole model fits a view of this shape. */
export const fit = a => { const m = S.model, d = m.hi.map((x, i) => x - m.lo[i]); return reach(d[1] / 2, Math.hypot(d[0], d[2]) / 2 * 0.8, a); };
export function frame(pts) { // fit the visible model, or a box of points
  const m = S.model; let lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9]; const eat = v => { for (let a = 0; a < 3; a++) { const x = m.pos[v * 3 + a]; lo[a] = Math.min(lo[a], x); hi[a] = Math.max(hi[a], x); } };
  for (let t = 0; t < m.nt; t++) if (!m.hidden[t] && (!pts || m.sel[t])) for (let k = 0; k < 3; k++) eat(m.idx[t * 3 + k]); if (lo[0] > hi[0]) return;
  cam.pivot = null; cam.target = lo.map((l, i) => (l + hi[i]) / 2); const h = (hi[1] - lo[1]) / 2, w = Math.hypot(hi[0] - lo[0], hi[2] - lo[2]) / 2 * 0.8; cam.dist = reach(h, w, V.w / V.h); cam.uv = { x: 0.5, y: 0.5, z: 1 }; redraw();
}
export function ray(x, y) { const nx = x / V.w * 2 - 1, ny = 1 - y / V.h * 2, f = xf(V.inv, [nx, ny, 1]), p = [f[0] / f[3], f[1] / f[3], f[2] / f[3]]; return [V.eye, norm(sub(p, V.eye))]; }
export const cullList = () => S.p.materials.map(m => m.cull ?? 0);
export function pick(x, y) {
  if (V.uvMode) { const [u, v] = toUV(x, y); return u < 0 || v < 0 || u > 1 || v > 1 ? null : { uvOnly: true, uv: [u, v], p: [u * asp(), v, 0], n: [0, 0, 1], tri: -1, t: 1 }; }
  const [o, d] = ray(x, y); return S.model.raycast(o, d, { cull: cullList() });
}
/** The triangle under a point of the 2D view. */
export function pickUV(u, v) { const c = ctxOf(curTex()), m = S.model; for (const t of c.tris()) { if (m.hidden[t]) continue; const s = c.st[m.triMat[t]], q = [0, 1, 2].map(k => { const i = m.idx[t * 3 + k]; return [m.uv[i * 2] * s[0] + s[2], m.uv[i * 2 + 1] * s[1] + s[3]]; }), f = (a, b) => (b[0] - a[0]) * (v - a[1]) - (b[1] - a[1]) * (u - a[0]), a = f(q[0], q[1]), b = f(q[1], q[2]), d = f(q[2], q[0]); if ((a >= 0 && b >= 0 && d >= 0) || (a <= 0 && b <= 0 && d <= 0)) return t; } return -1; }
export function project(p) { const c = xf(V.vp, p); return c[3] <= 0 ? null : [(c[0] / c[3] * 0.5 + 0.5) * V.w, (0.5 - c[1] / c[3] * 0.5) * V.h, c[3]]; }
/** Screen pixels per model unit at a depth along the view. */
export const pxPerUnit = p => V.h / 2 / Math.tan(V.fovy / 2) / Math.max(1e-6, dot(sub(V.eye, p), V.dir));
export const asp = () => { const t = curTex(); return t ? t.w / t.h : 1; };
export const uvScale = () => Math.min(V.w / asp(), V.h) * 0.94 * cam.uv.z; // css px per v unit
export const toUV = (x, y) => { const s = uvScale(); return [(x - V.w / 2) / (s * asp()) + cam.uv.x, (V.h / 2 - y) / s + cam.uv.y]; };
export const fromUV = (u, v) => { const s = uvScale(); return [(u - cam.uv.x) * s * asp() + V.w / 2, V.h / 2 - (v - cam.uv.y) * s]; };
const uvMat = () => { const s = uvScale(); return [cam.uv.x, cam.uv.y, 2 * s * asp() / V.w, 2 * s / V.h]; };

/* ---------- drawing ---------- */
const lightDir = () => { const a = cam.yaw + LOOK.light * Math.PI / 180, b = LOOK.lightY * Math.PI / 180; return [Math.sin(a) * Math.cos(b), Math.sin(b), Math.cos(a) * Math.cos(b)]; };
function setCull(m) { if (m.cull) { gl.enable(gl.CULL_FACE); gl.cullFace(m.cull === 2 ? gl.BACK : gl.FRONT); } else gl.disable(gl.CULL_FACE); }
function drawModel(only) {
  const pr = P.mesh.use().m4('uVP', V.vp).f4('uST', [1, 1, 0, 0]).f('uPush', 0).f('uZ', 0).i('uFlat', 0).f3('uEye', V.eye).f3('uL', lightDir()).i('uMode', { flat: 0, shaded: 1, emissive: 2, poiyomi: 3 }[LOOK.mode]).i('uOnly', only ? 1 : 0)
    .f('uShadow', LOOK.shadow).f('uSoft', LOOK.soft).f('uEdge', LOOK.edge).f('uRim', LOOK.rim).f('uSpec', LOOK.spec).f('uEm', LOOK.emission).f('uAmb', LOOK.ambient);
  gl.bindVertexArray(vao); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.i);
  const draw = g => {
    const m = S.p.materials[g.mat], r = {}; for (const k of ['color', 'emission', 'normal', 'metallic']) { const p = propOf(m, k); r[k] = p && shown(p.tex) ? [shown(p.tex), p.st] : null; }
    const gw = r.color && shownGlow(propOf(m, 'color').tex), id = [1, 1, 0, 0]; const paintedC = r.color && !m.useTint;
    pr.i('uHasC', r.color ? 1 : 0).tex('uC', r.color?.[0]).f4('uSTC', r.color?.[1] || id).i('uHasE', r.emission ? 1 : 0).tex('uE', r.emission?.[0]).f4('uSTE', r.emission?.[1] || id).i('uHasG', gw ? 1 : 0).tex('uG', gw)
      .i('uHasN', r.normal && LOOK.normals ? 1 : 0).tex('uNM', r.normal?.[0]).f4('uSTN', r.normal?.[1] || id).i('uHasM', r.metallic ? 1 : 0).tex('uMM', r.metallic?.[0]).f4('uSTM', r.metallic?.[1] || id)
      .f4('uTint', paintedC && !m.color ? [1, 1, 1, 1] : m.color || [1, 1, 1, 1]).f4('uETint', m.emissionColor || [1, 1, 1, 1]).i('uAlpha', LOOK.opaque ? 0 : m.mode || 0).f('uCut', m.cutoff ?? 0.5);
    setCull(m); gl.drawElements(gl.TRIANGLES, g.n, gl.UNSIGNED_INT, g.at * 4);
  };
  for (const g of groups) if ((S.p.materials[g.mat].mode || 0) < 2 || LOOK.opaque) draw(g);
  if (!only && !LOOK.opaque) { gl.enable(gl.BLEND); gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ZERO, gl.ONE); for (const g of groups) if (S.p.materials[g.mat].mode === 2) draw(g); gl.disable(gl.BLEND); }
}
const hasGlow = () => S.p.materials.some(m => { const e = propOf(m, 'emission'), c = propOf(m, 'color'); return e || (c && shownGlow(c.tex)); });
function bloom(W, H) {
  const w = Math.max(1, W >> 2), h = Math.max(1, H >> 2);
  if (!bloomA || bloomA.w !== w || bloomA.h !== h) { free(bloomA); free(bloomB); free(bloomC); bloomA = depthTarget(w, h, gl.RGBA8, true); bloomB = texture(w, h, gl.RGBA8, { linear: true }); bloomC = texture(w, h, gl.RGBA8, { linear: true }); }
  target(bloomA); gl.enable(gl.DEPTH_TEST); gl.depthMask(true); gl.clearColor(0, 0, 0, 1); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); drawModel(true); gl.disable(gl.DEPTH_TEST); gl.disable(gl.CULL_FACE); gl.bindVertexArray(P.empty);
  let a = bloomA; for (const s of [1, 2.6]) for (const d of [[1 / w, 0], [0, 1 / h]]) { const b = a === bloomB ? bloomC : bloomB; target(b); P.blur.use().tex('uS', a).f2('uD', d[0] * s, d[1] * s); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4); a = b; }
  gl.bindFramebuffer(gl.FRAMEBUFFER, null); gl.viewport(0, 0, W, H); gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE); P.add.use().tex('uS', a).f('uK', LOOK.bloom * 1.4); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4); gl.disable(gl.BLEND);
}
export function draw(time) {
  const W = V.canvas.width, H = V.canvas.height; updateCam(); gl.bindFramebuffer(gl.FRAMEBUFFER, null); gl.viewport(0, 0, W, H); gl.disable(gl.SCISSOR_TEST); gl.disable(gl.BLEND); gl.depthMask(true); const b = LOOK.bg; gl.clearColor(b, b, b, 1); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  if (!S.p || !S.model) return; if (uploaded !== S.model) { uploadModel(); S.geoChanged = true; } if (S.geoChanged) { S.geoChanged = false; updateIndices(); }
  if ((V.uvMode ? LOOK.uvWire : LOOK.wire) && stroked !== S.model) buildLines();
  if (V.uvMode) return drawUV();
  gl.enable(gl.DEPTH_TEST); gl.depthFunc(gl.LEQUAL); drawModel(false);
  if (LOOK.mode === 'poiyomi' && LOOK.outline > 0) { P.col.use().m4('uVP', V.vp).f4('uST', [1, 1, 0, 0]).f('uPush', LOOK.outline * S.model.size * 0.002).f('uZ', 0).i('uFlat', 0).i('uStripe', 0).f4('uCol', [0.05, 0.04, 0.05, 1]); gl.enable(gl.CULL_FACE); gl.cullFace(gl.FRONT); for (const g of groups) if (!S.p.materials[g.mat].mode) gl.drawElements(gl.TRIANGLES, g.n, gl.UNSIGNED_INT, g.at * 4); }
  gl.disable(gl.CULL_FACE); gl.bindVertexArray(vao); overlays(0.0002);
  if (LOOK.bloom > 0 && LOOK.mode !== 'flat' && hasGlow()) bloom(W, H);
  gl.disable(gl.DEPTH_TEST);
}
function overlays(z) {
  gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA); gl.depthMask(false); const c = P.col.use().m4('uVP', V.vp).f('uPush', 0).f('uZ', z).f('uT', 9 * V.dpr * detail);
  if (selCount && !S.stroke && !S.quietSel) { gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.s); c.i('uStripe', 1).f4('uCol', [1, 1, 1, 0.5]); gl.drawElements(gl.TRIANGLES, selCount, gl.UNSIGNED_INT, 0); }
  if (V.uvMode ? LOOK.uvWire : LOOK.wire) { gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.l); c.i('uStripe', 0).f4('uCol', [1, 1, 1, V.uvMode ? 0.28 : 0.35]); gl.drawElements(gl.LINES, lineCount, gl.UNSIGNED_INT, 0); }
  gl.depthMask(true); gl.disable(gl.BLEND);
}
function drawUV() {
  const t = curTex(), c = t && shown(t.id); if (!c) return; const m = uvMat(), g = shownGlow(t.id), p = S.p.materials.flatMap(x => x.props).find(x => x.tex === t.id); gl.disable(gl.DEPTH_TEST); gl.disable(gl.CULL_FACE); gl.bindVertexArray(P.empty);
  P.uv.use().f4('uUV', m).tex('uC', c).tex('uG', g).i('uHasG', g ? 1 : 0).f2('uRes', 12 * V.dpr * detail, 12 * V.dpr * detail); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
  // only this texture's triangles have lines and selection here
  gl.bindVertexArray(vao); P.col.use().i('uFlat', 1).f4('uUV', m).f4('uST', p?.st || [1, 1, 0, 0]); overlays(0); P.col.use().i('uFlat', 0).f4('uST', [1, 1, 0, 0]);
}

/* ---------- pictures of the view ---------- */
let full = null, worker = null, jobs = new Map(), jobN = 0;
/** A JPEG of what was just drawn. Everything slow happens beside the drawing: the GPU copies when it gets to it, a worker compresses. */
export async function shot(w, h, { cover = false, q = 0.82 } = {}) {
  const W = V.canvas.width, H = V.canvas.height, kx = w / W, ky = h / H, k = cover ? Math.max(kx, ky) : Math.min(kx, ky); gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  if (!full || full.w !== W || full.h !== H) { free(full); full = texture(W, H, gl.RGB8, { linear: true }); } gl.activeTexture(gl.TEXTURE15); gl.bindTexture(gl.TEXTURE_2D, full); gl.copyTexSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 0, 0, W, H);
  const t = texture(w, h), buf = gl.createBuffer(); P.shot ||= program(VS_FS, FS_SHOT); target(t); gl.disable(gl.BLEND); gl.disable(gl.DEPTH_TEST); gl.disable(gl.CULL_FACE); gl.bindVertexArray(P.empty);
  P.shot.use().tex('uS', full).f2('uK', kx / k, ky / k).f2('uD', 0.25 / (W * k), 0.25 / (H * k)).f('uBg', LOOK.bg); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
  gl.bindBuffer(gl.PIXEL_PACK_BUFFER, buf); gl.bufferData(gl.PIXEL_PACK_BUFFER, w * h * 4, gl.STREAM_READ); gl.readPixels(0, 0, w, h, gl.RGBA, gl.UNSIGNED_BYTE, 0); gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null); const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0); gl.flush(); free(t); gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  while (gl.clientWaitSync(sync, 0, 0) === gl.TIMEOUT_EXPIRED) { await new Promise(r => setTimeout(r, 4)); if (gl.isContextLost()) return null; }
  const px = new Uint8Array(w * h * 4); gl.deleteSync(sync); gl.bindBuffer(gl.PIXEL_PACK_BUFFER, buf); gl.getBufferSubData(gl.PIXEL_PACK_BUFFER, 0, px); gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null); gl.deleteBuffer(buf);
  if (!worker) { worker = new Worker(new URL('./jpeg.js', import.meta.url)); worker.onmessage = ({ data }) => { const j = jobs.get(data.id); jobs.delete(data.id); data.blob ? j.ok(data.blob) : j.no(new Error(data.error)); }; worker.onerror = e => { for (const j of jobs.values()) j.no(new Error(e.message || 'worker')); jobs.clear(); }; }
  return new Promise((ok, no) => { const id = ++jobN; jobs.set(id, { ok, no }); worker.postMessage({ id, w, h, px: px.buffer, q }, [px.buffer]); });
}

/* ---------- what a stroke needs from the screen ---------- */
/** Depth of the visible model from the current camera, so paint never lands on something you cannot see. */
export function strokeView() {
  const w = Math.max(1, Math.round(V.w * Math.min(V.dpr, 2))), h = Math.max(1, Math.round(V.h * Math.min(V.dpr, 2)));
  if (!cap || cap.w !== w || cap.h !== h) { free(cap); cap = depthTarget(w, h, gl.RGBA8, true); }
  updateCam(); if (S.geoChanged) { S.geoChanged = false; updateIndices(); } captureTo(cap, null); return { vp: V.vp, near: V.near, far: V.far, depth: cap.depth, dir: V.dir, color: cap };
}
/** Renders raw texture colours (no lighting) to the capture target: the source for cloning and smudging. */
export function captureTo(t, layerTex, off, tx) {
  target(t); gl.disable(gl.BLEND); gl.enable(gl.DEPTH_TEST); gl.depthFunc(gl.LEQUAL); gl.depthMask(true); gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); gl.bindVertexArray(vao); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, buf.i);
  P.cap.use().m4('uVP', V.vp).f('uPush', 0).f('uZ', 0).i('uFlat', 0).i('uUse', layerTex ? 1 : 0).tex('uOff', off);
  for (const g of groups) { const m = S.p.materials[g.mat]; if (m.mode === 2 && !layerTex && !(m.props.some(p => p.tex === S.txId))) continue; const p = layerTex ? m.props.find(p => p.tex === tx.id) : m.props.find(p => p.tex === S.txId) || propOf(m, 'color'); P.cap.f4('uST', p?.st || [1, 1, 0, 0]).tex('uC', layerTex ? (p ? layerTex : E.white) : shown(p?.tex) || E.white); setCull(m); gl.drawElements(gl.TRIANGLES, g.n, gl.UNSIGNED_INT, g.at * 4); }
  gl.disable(gl.DEPTH_TEST); gl.disable(gl.CULL_FACE); return t;
}
export const capture = () => cap;
/** Turns the model in place around its own vertical axis (or around a surface point). Whatever pan and zoom is set stays. */
export function setPivot(p) {
  const m = S.model; let y = clamp(cam.target[1], m.lo[1], m.hi[1]); if (!p) { const [o, d] = [V.eye, V.dir], k = (o[0] - m.center[0]) * d[0] + (o[2] - m.center[2]) * d[2], h = d[0] * d[0] + d[2] * d[2]; if (h > 0.05) y = clamp(o[1] - d[1] * k / h, m.lo[1], m.hi[1]); }
  cam.pivot = p || [m.center[0], y, m.center[2]];
}
export function turn(yaw, pitch) {
  updateCam(); if (!cam.pivot) setPivot(); const o = sub(cam.target, cam.pivot), c = [dot(o, V.right), dot(o, V.up), dot(o, V.dir)]; cam.yaw = yaw; cam.pitch = pitch; updateCam();
  cam.target = add(cam.pivot, add(mul(V.right, c[0]), add(mul(V.up, c[1]), mul(V.dir, c[2])))); updateCam(); redraw();
}
export function resetView() { cam.yaw = 0; cam.pitch = 0.05; frame(); }
