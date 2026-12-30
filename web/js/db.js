// IndexedDB: projects survive app restarts, one record per 256px tile so saving after a stroke is instant.
let db;
const open = () => db ||= new Promise((ok, no) => {
  const r = indexedDB.open('avicreator', 1);
  r.onupgradeneeded = () => { r.result.createObjectStore('projects', { keyPath: 'id' }); r.result.createObjectStore('blobs'); };
  r.onsuccess = () => ok(r.result); r.onerror = () => no(r.error);
});
async function tx(store, mode, f) {
  const d = await open();
  return new Promise((ok, no) => { const t = d.transaction(store, mode), q = f(t.objectStore(store)); t.oncomplete = () => ok(q?.result); t.onerror = t.onabort = () => no(t.error); });
}
const range = p => IDBKeyRange.bound(p, p + '\uffff');
export const DB = {
  projects: () => tx('projects', 'readonly', s => s.getAll()),
  project: id => tx('projects', 'readonly', s => s.get(id)),
  putProject: p => tx('projects', 'readwrite', s => s.put(p)),
  get: k => tx('blobs', 'readonly', s => s.get(k)),
  put: (k, v) => tx('blobs', 'readwrite', s => s.put(v, k)),
  putMany: list => tx('blobs', 'readwrite', s => { for (const [k, v] of list) v === null ? s.delete(k) : s.put(v, k); }),
  keys: p => tx('blobs', 'readonly', s => s.getAllKeys(range(p))),
  values: p => tx('blobs', 'readonly', s => s.getAll(range(p))),
  delPrefix: p => tx('blobs', 'readwrite', s => s.delete(range(p))),
  async delProject(id) { await tx('projects', 'readwrite', s => s.delete(id)); await this.delPrefix(id + '/'); },
};
const pipe = async (data, s) => new Uint8Array(await new Response(new Blob([data]).stream().pipeThrough(s)).arrayBuffer());
export const deflate = (d, f = 'deflate-raw') => pipe(d, new CompressionStream(f));
export const inflate = (d, f = 'deflate-raw') => pipe(d, new DecompressionStream(f));
