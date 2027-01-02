// The same input as the worker test, compiled with generic Armature.
// All runtime names belong to the caller, even on a threaded WASI target.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const module = new WebAssembly.Module(readFileSync(0));
const imports = WebAssembly.Module.imports(module);
const helpers = ['spawn', 'wait', 'notify', 'pages', 'grow', 'copy', 'fill'];
const env = { memory: new WebAssembly.Memory({ initial: 2, maximum: 96, shared: true }), visit() {} };
for (const helper of helpers) env['coil_wasm_' + helper] = () => 99n;
assert.deepEqual(imports.map(i => i.module + '.' + i.name).sort(),
    Object.keys(env).map(key => 'env.' + key).sort());
const { exports: api } = new WebAssembly.Instance(module, { env });
assert.equal(api.spawn(42n), 99n);
assert.equal(api.pages(), 99n);
