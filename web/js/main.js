import { gl, initGL } from './gl.js';
import { initEngine, pixel } from './engine.js';
import * as View from './view.js';
import { V, cam } from './view.js';
import * as D from './doc.js';
import { S } from './doc.js';
import * as K from './tools.js';
import * as UI from './ui.js';
import * as TL from './timelapse.js';
import { DB } from './db.js';
import * as IO from './io.js';

const c = document.getElementById('gl'), ov = document.getElementById('ov'), ctx = ov.getContext('2d');
try { initGL(c); initEngine(); View.initView(c); } catch (e) { document.body.textContent = e.message; throw e; }
K.loadPrefs(); K.initInput(c); UI.initUI();
const sizeOv = () => { const k = Math.min(V.dpr, 2), w = Math.round(V.w * k), h = Math.round(V.h * k); if (ov.width !== w || ov.height !== h) { ov.width = w; ov.height = h; } K.ui.dirty = true; };
const size = () => { const { w, h } = V; View.resize(); if (S.p && S.camFor === S.p.id) UI.turned(w, h); sizeOv(); }; new ResizeObserver(size).observe(c.parentElement); size();
let snapReq = null; S.snapshot = () => S.p && !document.hidden && !V.uvMode ? new Promise(ok => { snapReq?.(S.p.thumb); snapReq = ok; D.redraw(); setTimeout(() => { if (snapReq === ok) { snapReq = null; ok(S.p?.thumb); } }, 600); }) : Promise.resolve(S.p?.thumb);
function snap() { const r = snapReq; snapReq = null; View.shot(300, 400, { cover: true, q: 0.8 }).then(b => r(b || S.p?.thumb), e => { console.warn('thumb', e); r(S.p?.thumb); }); }
// Full resolution when still. If the phone can't keep 50 frames a second while things move, moving gets drawn with fewer pixels.
const pace = { k: 1, run: 0, last: 0, idle: 0, dt: [], was: 0, done: false }; try { pace.k = Math.min(1, (+localStorage.getItem('detail') || 1) * 1.2); } catch { }
function drawn(t) {
  const skip = pace.idle, d = (t - pace.last) / (skip + 1); pace.last = t; pace.idle = 0; if (skip > 12) { pace.run = 0; pace.dt.length = 0; return; } pace.run++; if (pace.run < 4) return; if (pace.k < 1 && View.getDetail() !== pace.k) { View.setDetail(pace.k); pace.dt.length = 0; return; }
  if (skip < 2) pace.dt.push(d); /* a slow finger is not a slow phone */ if (pace.dt.length < 14 || pace.done) return; const m = pace.dt.sort((a, b) => a - b)[7]; pace.dt.length = 0;
  if (pace.was && m > pace.was * 0.93) { pace.k = Math.min(1, pace.k / 0.8); pace.done = true; } // fewer pixels didn't help, so it isn't that
  else if (m > 20 && V.dpr * pace.k > 1.3) { pace.was = m; pace.k = Math.max(1.2 / V.dpr, pace.k * 0.8); } else { pace.was = 0; return; }
  View.setDetail(pace.k); try { localStorage.setItem('detail', pace.k); } catch { }
}
function frame(t) {
  requestAnimationFrame(frame); if (gl.isContextLost()) return;
  try {
    if (S.p) K.tick(); if (View.getDetail() < 1 && t - pace.last > 350 && !S.dirtyView) { View.setDetail(1); pace.last = 0; } else if (S.dirtyView && S.p) drawn(t); else pace.idle++; if (TL.TL.want && !TL.TL.busy) S.dirtyView = true; if (S.dirtyView || S.geoChanged) { S.dirtyView = false; K.ui.dirty = true; if (S.p && S.camFor === S.p.id) { const { yaw, pitch, dist, target, fov, uv } = cam; S.p.cam = { yaw, pitch, dist, target, fov, uv: { ...uv }, w: V.w, h: V.h }; } View.draw(t); if (snapReq) snap(); TL.tick(c); }
    if (K.ui.dirty) { K.ui.dirty = false; K.drawOverlay(ctx); }
  } catch (e) { console.error(e); if (!frame.err) { frame.err = true; D.say.toast(e.message); } }
}
requestAnimationFrame(frame);
// Android may take the GPU away in the background; everything is saved, so start over and reopen the project.
c.addEventListener('webglcontextlost', e => { e.preventDefault(); try { sessionStorage.setItem('resume', S.p?.id || ''); } catch { } if (!document.hidden) location.reload(); }); c.addEventListener('webglcontextrestored', () => location.reload());
document.addEventListener('visibilitychange', () => { if (document.hidden) { if (S.p) D.save(true); } else if (gl.isContextLost()) location.reload(); });
window.appBack = () => UI.back();
window.appOpen = async (url, name) => { try { const b = await (await fetch(url)).blob(); await UI.importShared([new File([b], name)]); } catch (e) { D.say.toast(e.message); } };
window.app = { pace, S, D, K, V, View, UI, pixel, IO, TL, DB };
K.ui.strokeFrame = TL.strokeFrame;
let resume; try { resume = sessionStorage.getItem('resume'); sessionStorage.removeItem('resume'); } catch { }
if (resume) UI.openProject(resume).then(() => { if (!S.p) UI.showHome(); }); else await UI.showHome();
window.AndroidHost?.ready();
