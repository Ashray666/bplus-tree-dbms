// The database engine, compiled from ../src to WebAssembly.

/** @returns the engine, with a database that holds every line of `text` */
export async function startEngine(bytes, text) {
  // It never touches real files, so all it needs from the system is random numbers and a way to say that it stopped
  const nothing = () => 0, system = new Proxy({ proc_exit(code) { throw new Error(`The engine stopped (${code})`); } }, { get: (t, name) => t[name] ?? nothing });
  const { instance: { exports: e } } = await WebAssembly.instantiate(bytes, { wasi_snapshot_preview1: system });
  e._initialize();
  const write = (s) => { const data = new TextEncoder().encode(s), at = e.allocate(data.length || 1); new Uint8Array(e.memory.buffer, at, data.length).set(data); return [at, data.length]; };
  const read = (at) => { const all = new Uint8Array(e.memory.buffer); return JSON.parse(new TextDecoder().decode(all.subarray(at, all.indexOf(0, at)))); };
  const giving = (s, use) => { const [at, size] = write(s); try { return use(at, size); } finally { e.release(at); } };
  return {
    entries: giving(text, (at, size) => e.load(at, size)),
    find: (key) => read(e.find(key)),
    save: (key, value) => giving(value, (at, size) => read(e.save(key, at, size))),
    drop: (key) => read(e.drop(key)),
    layout: () => read(e.layout()),
    pullThePlug: (firstKey, steps, seed) => read(e.pull_the_plug(firstKey, steps, seed)),
  };
}
