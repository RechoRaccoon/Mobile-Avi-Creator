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
const size = () => { const { w, h } = V; View.resize(); if (S.p && S.camFor === S.p.id) UI.turned(w, h); ov.width = c.width; ov.height = c.height; K.ui.dirty = true; }; new ResizeObserver(size).observe(c.parentElement); size();
let snapReq = null; S.snapshot = () => S.p && !document.hidden && !V.uvMode ? new Promise(ok => { snapReq?.(S.p.thumb); snapReq = ok; D.redraw(); setTimeout(() => { if (snapReq === ok) { snapReq = null; ok(S.p?.thumb); } }, 600); }) : Promise.resolve(S.p?.thumb);
function snap() { const o = document.createElement('canvas'), w = 300, h = 400, k = Math.max(w / c.width, h / c.height); o.width = w; o.height = h; o.getContext('2d').drawImage(c, (w - c.width * k) / 2, (h - c.height * k) / 2, c.width * k, c.height * k); const r = snapReq; snapReq = null; o.toBlob(b => r(b), 'image/jpeg', 0.8); }
function frame(t) {
  requestAnimationFrame(frame); if (gl.isContextLost()) return;
  try {
    if (ov.width !== c.width || ov.height !== c.height) { ov.width = c.width; ov.height = c.height; K.ui.dirty = true; } if (S.p) K.tick(); if (TL.TL.want && !TL.TL.busy) S.dirtyView = true; if (S.dirtyView || S.geoChanged) { S.dirtyView = false; K.ui.dirty = true; if (S.p && S.camFor === S.p.id) { const { yaw, pitch, dist, target, fov, uv } = cam; S.p.cam = { yaw, pitch, dist, target, fov, uv: { ...uv }, w: V.w, h: V.h }; } View.draw(t); if (snapReq) snap(); TL.tick(c); }
    if (K.ui.dirty) { K.ui.dirty = false; K.drawOverlay(ctx); }
  } catch (e) { console.error(e); if (!frame.err) { frame.err = true; D.say.toast(e.message); } }
}
requestAnimationFrame(frame);
// Android may take the GPU away in the background; everything is saved, so start over and reopen the project.
c.addEventListener('webglcontextlost', e => { e.preventDefault(); try { sessionStorage.setItem('resume', S.p?.id || ''); } catch { } if (!document.hidden) location.reload(); }); c.addEventListener('webglcontextrestored', () => location.reload());
document.addEventListener('visibilitychange', () => { if (document.hidden) { if (S.p) D.save(true); } else if (gl.isContextLost()) location.reload(); });
window.appBack = () => UI.back();
window.appOpen = async (url, name) => { try { const b = await (await fetch(url)).blob(); await UI.importShared([new File([b], name)]); } catch (e) { D.say.toast(e.message); } };
window.app = { S, D, K, V, View, UI, pixel, IO, TL, DB };
K.ui.strokeFrame = TL.strokeFrame;
let resume; try { resume = sessionStorage.getItem('resume'); sessionStorage.removeItem('resume'); } catch { }
if (resume) UI.openProject(resume).then(() => { if (!S.p) UI.showHome(); }); else await UI.showHome();
window.AndroidHost?.ready();
