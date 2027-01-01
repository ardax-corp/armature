import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { WASI } from 'node:wasi';

const module = new WebAssembly.Module(readFileSync(0));
if (process.argv[2] === 'wasm32-wasip1') {
    const wasi = new WASI({ version: 'preview1', args: ['coil', 'test'], returnOnExit: true });
    const instance = new WebAssembly.Instance(module, { wasi_snapshot_preview1: wasi.wasiImport });
    assert.equal(wasi.start(instance), 0);
    const memory = new DataView(instance.exports.memory.buffer);
    assert.equal(memory.getUint32(64, true), 2);
    assert.equal(memory.getUint32(68, true), 10);
} else {
    let calls = 0;
    const instance = new WebAssembly.Instance(module, {
        env: { coil_wasi_args_sizes_get: () => ++calls },
    });
    instance.exports._start();
    assert.equal(calls, 1);
    assert.equal(instance.exports.memory, undefined);
}
