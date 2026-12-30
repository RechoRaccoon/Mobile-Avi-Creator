// Zip and PNG, streaming-free but lossless. PNG goes through our own encoder because canvas would destroy hidden RGB under alpha 0.
import { deflate, inflate } from './db.js';
const CRC = (() => { const t = new Uint32Array(256 * 8); for (let i = 0; i < 256; i++) { let c = i; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[i] = c >>> 0; } for (let i = 0; i < 256; i++) for (let s = 1; s < 8; s++) t[s * 256 + i] = t[(s - 1) * 256 + i] >>> 8 ^ t[t[(s - 1) * 256 + i] & 255]; return t; })();
export function crc32(d, c = 0) {
  c = ~c >>> 0; let i = 0; const n = d.length & ~7;
  for (; i < n; i += 8) { c ^= d[i] | d[i + 1] << 8 | d[i + 2] << 16 | d[i + 3] << 24; c = CRC[1792 + (c & 255)] ^ CRC[1536 + (c >>> 8 & 255)] ^ CRC[1280 + (c >>> 16 & 255)] ^ CRC[1024 + (c >>> 24)] ^ CRC[768 + d[i + 4]] ^ CRC[512 + d[i + 5]] ^ CRC[256 + d[i + 6]] ^ CRC[d[i + 7]]; }
  for (; i < d.length; i++) c = CRC[(c ^ d[i]) & 255] ^ c >>> 8;
  return ~c >>> 0;
}
const enc = new TextEncoder(), dec = new TextDecoder();

/** Bottom-up RGBA pixels (GL order) to PNG. Drops alpha when it is fully opaque. */
export async function encodePNG(px, w, h) {
  let opaque = true; for (let i = 3; i < px.length; i += 4) if (px[i] !== 255) { opaque = false; break; }
  const n = opaque ? 3 : 4, row = w * n, raw = new Uint8Array((row + 1) * h); let o = 0;
  for (let y = 0; y < h; y++) {
    const s = (h - 1 - y) * w * 4, up = s + w * 4; raw[o++] = y ? 2 : 0; // Up filter
    for (let x = 0; x < w; x++) for (let k = 0; k < n; k++) { const i = x * 4 + k; raw[o++] = y ? px[s + i] - px[up + i] : px[s + i]; }
    if (!(y & 255)) await 0;
  }
  const z = await deflate(raw, 'deflate'), chunk = (t, d) => { const b = new Uint8Array(12 + d.length), v = new DataView(b.buffer); v.setUint32(0, d.length); b.set(enc.encode(t), 4); b.set(d, 8); v.setUint32(8 + d.length, crc32(b.subarray(4, 8 + d.length))); return b; };
  const hd = new Uint8Array(13), v = new DataView(hd.buffer); v.setUint32(0, w); v.setUint32(4, h); hd.set([8, opaque ? 2 : 6, 0, 0, 0], 8);
  return new Blob([new Uint8Array([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', hd), chunk('IDAT', z), chunk('IEND', new Uint8Array(0))], { type: 'image/png' });
}

export class ZipWriter { // stored entries: PNGs do not shrink further
  parts = []; dir = []; at = 0;
  async add(name, data) {
    const u = typeof data === 'string' ? enc.encode(data) : data instanceof Blob ? new Uint8Array(await data.arrayBuffer()) : data, nm = enc.encode(name), c = crc32(u);
    const h = (sig, extra) => { const b = new Uint8Array(extra ? 46 : 30), v = new DataView(b.buffer); let i = 0; v.setUint32(0, sig, true); i = 4; if (extra) { v.setUint16(i, 20, true); i += 2; } v.setUint16(i, 20, true); v.setUint16(i + 2, 0x800, true); v.setUint16(i + 8, 0x21, true); v.setUint32(i + 10, c, true); v.setUint32(i + 14, u.length, true); v.setUint32(i + 18, u.length, true); v.setUint16(i + 22, nm.length, true); if (extra) v.setUint32(42, this.at, true); return b; };
    this.dir.push(h(0x02014b50, true), nm); this.parts.push(h(0x04034b50, false), nm, data instanceof Blob ? data : u); this.at += 30 + nm.length + u.length;
  }
  blob() {
    const size = this.dir.reduce((a, b) => a + b.length, 0), e = new Uint8Array(22), v = new DataView(e.buffer);
    v.setUint32(0, 0x06054b50, true); v.setUint16(8, this.dir.length / 2, true); v.setUint16(10, this.dir.length / 2, true); v.setUint32(12, size, true); v.setUint32(16, this.at, true);
    return new Blob([...this.parts, ...this.dir, e], { type: 'application/zip' });
  }
}
/** Reads entries straight from a Blob, so a 1 GB avatar never has to fit in memory at once. */
export async function openZip(blob) {
  const tail = new Uint8Array(await blob.slice(Math.max(0, blob.size - 66000)).arrayBuffer()); let e = tail.length - 22;
  while (e >= 0 && !(tail[e] === 0x50 && tail[e + 1] === 0x4b && tail[e + 2] === 5 && tail[e + 3] === 6)) e--;
  if (e < 0) throw new Error('Not a zip file');
  const v = new DataView(tail.buffer, e), n = v.getUint16(10, true), size = v.getUint32(12, true), off = v.getUint32(16, true);
  const d = new Uint8Array(await blob.slice(off, off + size).arrayBuffer()), dv = new DataView(d.buffer), files = new Map(); let i = 0;
  for (let k = 0; k < n; k++) {
    const m = dv.getUint16(i + 10, true), cs = dv.getUint32(i + 20, true), nl = dv.getUint16(i + 28, true), xl = dv.getUint16(i + 30, true), cl = dv.getUint16(i + 32, true), at = dv.getUint32(i + 42, true);
    files.set(dec.decode(d.subarray(i + 46, i + 46 + nl)).replace(/\\/g, '/'), { m, cs, at }); i += 46 + nl + xl + cl;
  }
  const read = async name => {
    const f = files.get(name); if (!f) return null;
    const h = new DataView(await blob.slice(f.at, f.at + 30).arrayBuffer()), s = f.at + 30 + h.getUint16(26, true) + h.getUint16(28, true), b = blob.slice(s, s + f.cs);
    return f.m === 0 ? b : new Blob([await inflate(await b.arrayBuffer())]);
  };
  return { names: [...files.keys()], read, text: async n => { const b = await read(n); return b && b.text(); }, bytes: async n => { const b = await read(n); return b && b.arrayBuffer(); } };
}
