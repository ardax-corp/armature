// The module that scripts/check-wasm-object.sh links from both objects of
// testing/wasm_link.coil.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const module = new WebAssembly.Module(fs.readFileSync(process.argv[2]));
assert.deepEqual(WebAssembly.Module.imports(module), [
  { module: 'wasi_snapshot_preview1', name: 'sched_yield', kind: 'function' },
]);
const names = WebAssembly.Module.exports(module).map((e) => e.name);
assert.deepEqual(names.sort(), ['memory', 'other', 'run', 'wait']);
const { exports } = new WebAssembly.Instance(module, {
  wasi_snapshot_preview1: { sched_yield: () => 7 },
});
assert.equal(exports.run(100n), 161n);
assert.equal(exports.wait(), 7);
