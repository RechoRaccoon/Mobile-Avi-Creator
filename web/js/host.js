// Bridge to the Android shell; falls back to plain browser features during development.
const A = window.AndroidHost;
export const host = {
  haptic: () => A?.haptic(), android: !!A,
  async save(name, blob) {
    if (!A) { const a = document.createElement('a'); a.href = URL.createObjectURL(blob); a.download = name; a.click(); return null; }
    const id = A.saveBegin(name, blob.type || 'application/octet-stream'); if (!id) throw new Error('Cannot write to Downloads'); const N = 3 << 18;
    try { for (let i = 0; i < blob.size; i += N) { const d = await new Promise((ok, no) => { const r = new FileReader(); r.onload = () => ok(r.result.slice(r.result.indexOf(',') + 1)); r.onerror = () => no(r.error); r.readAsDataURL(blob.slice(i, i + N)); }); if (!A.saveChunk(id, d)) throw new Error('Storage is full'); } } catch (e) { A.saveAbort(id); throw e; }
    const uri = A.saveEnd(id); if (!uri) throw new Error('Storage is full'); return uri;
  },
  share: uri => A?.share(uri), exit: () => A?.exit(),
};
export function pickFiles(accept, multiple) { return new Promise(ok => { const i = document.createElement('input'); i.type = 'file'; if (accept) i.accept = accept; i.multiple = !!multiple; i.style.display = 'none'; document.body.append(i); i.onchange = () => { ok([...i.files]); i.remove(); }; i.oncancel = () => { ok([]); i.remove(); }; i.click(); }); }
