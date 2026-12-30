// Automatic timelapse: one picture of the view per edit, stored with the project so it keeps growing across sessions.
// Export encodes H.264 (or VP9) with WebCodecs and writes the MP4 container here.
import { S, H, say, onChange } from './doc.js';
import { DB } from './db.js';

const MAX = 8000, W = 720, key = i => `${S.p.id}/tl/${String(i).padStart(7, '0')}`;
export const TL = { want: false, last: -1, lastT: 0, busy: false };
export const count = () => S.p?.tl?.n || 0;
const st = () => S.p.tl ||= { n: 0, every: 1, seen: 0, on: true };
/** Called by the frame loop right after drawing; copies the canvas when an edit happened or a stroke is under way. */
export function tick(canvas) {
  if (!S.p || S.busy || !TL.want || TL.busy) return; TL.want = false; const t = st(); if (!t.on || (t.seen++ % t.every)) return;
  if (!t.w) { t.w = W; t.h = Math.min(1600, Math.round(W * canvas.height / canvas.width / 2) * 2); }
  const c = document.createElement('canvas'); c.width = t.w; c.height = t.h; const k = Math.min(t.w / canvas.width, t.h / canvas.height), g = c.getContext('2d'); g.drawImage(canvas, 0, 0, 1, 1, 0, 0, t.w, t.h); g.drawImage(canvas, (t.w - canvas.width * k) / 2, (t.h - canvas.height * k) / 2, canvas.width * k, canvas.height * k);
  const p = S.p; TL.busy = true; TL.lastT = performance.now();
  TL.job = new Promise(ok => c.toBlob(ok, 'image/jpeg', 0.82)).then(async b => { if (S.p !== p || !b) return; await DB.put(key(t.n), b); t.n++; if (t.n >= MAX) await thin(t); }).catch(e => console.warn('timelapse', e)).finally(() => { TL.busy = false; });
}
async function thin(t) { // long projects: keep every second frame and record half as often
  const pid = S.p.id, keys = await DB.keys(pid + '/tl/'); let n = 0;
  for (let i = 0; i < keys.length; i++) { if (i % 2) { await DB.putMany([[keys[i], null]]); continue; } const k = `${pid}/tl/${String(n++).padStart(7, '0')}`; if (k !== keys[i]) { const b = await DB.get(keys[i]); await DB.putMany([[k, b], [keys[i], null]]); } }
  t.n = n; t.every *= 2;
}
let seen = null; onChange(() => { const k = S.p && S.p.id + H.at + '/' + H.list.length; if (k !== seen) { if (seen && S.p && seen.startsWith(S.p.id)) TL.want = true; seen = k; } });
export function strokeFrame() { if (!TL.want && performance.now() - TL.lastT > 350) TL.want = true; }
export const frameAt = i => DB.get(key(i));
export async function clear() { await TL.job; await DB.delPrefix(S.p.id + '/tl/'); Object.assign(st(), { n: 0, every: 1, seen: 0, w: 0 }); }

/** seconds = 0 plays every recorded frame once. */
export async function exportVideo({ fps, seconds }, progress) {
  await TL.job; const t = S.p.tl, n = t?.n; if (!n) throw new Error('Nothing recorded yet'); if (!window.VideoEncoder) throw new Error('Update Android System WebView'); const total = seconds ? Math.max(1, Math.round(fps * seconds)) : n, w = t.w, h = t.h, rate = Math.min(40e6, Math.round(w * h * fps * 0.16 + 3e6)); let cfg = null;
  for (const codec of ['avc1.640034', 'avc1.640033', 'avc1.64002A', 'avc1.4D0033', 'avc1.42E033', 'vp09.00.51.08', 'vp09.00.41.08']) { const c = { codec, width: w, height: h, framerate: fps, bitrate: rate, latencyMode: 'quality' }; try { if ((await VideoEncoder.isConfigSupported(c)).supported) { cfg = c; break; } } catch { } } if (!cfg) throw new Error('No video encoder on this device');
  const samples = []; let desc = null, err = null; const enc = new VideoEncoder({ output: (c, m) => { const d = new Uint8Array(c.byteLength); c.copyTo(d); samples.push({ d, key: c.type === 'key', ts: c.timestamp }); if (m?.decoderConfig?.description) desc ||= new Uint8Array(m.decoderConfig.description.slice ? m.decoderConfig.description.slice(0) : m.decoderConfig.description); }, error: e => { err = e; } }); enc.configure(cfg);
  let at = -1, bmp = null;
  for (let i = 0; i < total; i++) {
    if (err) throw err; const j = Math.min(n - 1, Math.floor(i * n / total)); if (j !== at) { const b = await frameAt(j); if (b) { bmp?.close(); bmp = await createImageBitmap(b); } at = j; } if (!bmp) throw new Error('Timelapse frames are missing');
    const f = new VideoFrame(bmp, { timestamp: Math.round(i * 1e6 / fps), duration: Math.round(1e6 / fps) }); enc.encode(f, { keyFrame: i % (fps * 2) === 0 }); f.close(); while (enc.encodeQueueSize > 6 && !err) await new Promise(r => setTimeout(r, 2)); if (!(i % 10)) progress?.(i / total);
  }
  await enc.flush(); enc.close(); bmp?.close(); if (err) throw err; return mp4(samples, { w, h, fps, codec: cfg.codec, desc });
}
function mp4(s, { w, h, fps, codec, desc }) {
  const cat = (...a) => { const l = a.map(x => typeof x === 'string' ? Uint8Array.from(x, c => c.charCodeAt(0)) : x instanceof Uint8Array ? x : Uint8Array.from(x)), o = new Uint8Array(l.reduce((n, x) => n + x.length, 0)); let i = 0; for (const x of l) { o.set(x, i); i += x.length; } return o; }, u32 = (...v) => { const o = new Uint8Array(v.length * 4), d = new DataView(o.buffer); v.forEach((x, i) => d.setUint32(i * 4, x)); return o; }, u16 = (...v) => { const o = new Uint8Array(v.length * 2), d = new DataView(o.buffer); v.forEach((x, i) => d.setUint16(i * 2, x)); return o; }, box = (t, ...b) => { const x = cat(...b); return cat(u32(x.length + 8), t, x); }, full = (t, f, ...b) => box(t, u32(f), ...b);
  const TS = fps * 512, n = s.length, dur = n * 512, mat = u32(65536, 0, 0, 0, 65536, 0, 0, 0, 0x40000000), z = k => new Uint8Array(k);
  const vis = cat(z(6), u16(1), z(16), u16(w, h), u32(0x480000, 0x480000, 0), u16(1), z(32), u16(24, 0xffff)), entry = codec.startsWith('avc') ? box('avc1', vis, box('avcC', desc)) : box('vp09', vis, full('vpcC', 0x1000000, [+codec.split('.')[1], +codec.split('.')[2], 0x82, 1, 1, 1, 0, 0])), ftyp = box('ftyp', 'isom', u32(512), 'isomiso2avc1mp41');
  const pts = s.map(x => Math.round(x.ts * fps / 1e6)), min = Math.min(...pts.slice(0, 32).map((p, i) => p - i)), ctts = pts.some((p, i) => p !== i) ? full('ctts', 0, u32(n), u32(...pts.flatMap((p, i) => [1, p - i - min]))) : z(0);
  const moov = off => box('moov', full('mvhd', 0, u32(0, 0, TS, dur, 65536), u16(0x100, 0), u32(0, 0), mat, z(24), u32(2)), box('trak', full('tkhd', 3, u32(0, 0, 1, 0, dur, 0, 0), u16(0, 0, 0, 0), mat, u32(w * 65536, h * 65536)), box('mdia', full('mdhd', 0, u32(0, 0, TS, dur), u16(0x55c4, 0)), full('hdlr', 0, u32(0), 'vide', z(12), 'Video\0'), box('minf', full('vmhd', 1, z(8)), box('dinf', full('dref', 0, u32(1), full('url ', 1))), box('stbl', full('stsd', 0, u32(1), entry), full('stts', 0, u32(1, n, 512)), ctts, full('stss', 0, u32(s.filter(x => x.key).length, ...s.flatMap((x, i) => x.key ? [i + 1] : []))), full('stsc', 0, u32(1, 1, n, 1)), full('stsz', 0, u32(0, n, ...s.map(x => x.d.length))), full('stco', 0, u32(1, off)))))));
  const head = moov(0).length, size = s.reduce((a, x) => a + x.d.length, 0); if (ctts.length) { const d = new DataView(ctts.buffer, ctts.byteOffset); for (let i = 0; i < n; i++) d.setUint32(16 + i * 8 + 4, d.getUint32(16 + i * 8 + 4) * 512); }
  return new Blob([ftyp, moov(ftyp.length + head + 8), u32(size + 8), 'mdat', ...s.map(x => x.d)], { type: 'video/mp4' });
}
