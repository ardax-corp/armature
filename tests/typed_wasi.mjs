import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { WASI } from 'node:wasi';

const module = new WebAssembly.Module(readFileSync(0));
if (process.argv[2] === 'wasm32-wasip1') {
    const wasi = new WASI({ version: 'preview1', args: ['coil', 'test'], returnOnExit: true });
    const imports = { ...wasi.wasiImport };
    if (process.argv[3] === 'prelude') {
        imports.clock_time_get = (clock, precision, out) => {
            assert.deepEqual([clock, precision, out], [1, 1n << 45n, 64]);
            return -1;
        };
        imports.proc_exit = code => assert.equal(code, 7);
    }
    const instance = new WebAssembly.Instance(module, { wasi_snapshot_preview1: imports });
    assert.equal(wasi.start(instance), 0);
    const memory = new DataView(instance.exports.memory.buffer);
    assert.equal(memory.getUint32(64, true), 2);
    assert.equal(memory.getUint32(68, true), 10);
    if (process.argv[3] === 'prelude') {
        assert.equal(instance.exports.clock(1n, 1n << 45n, 0x100000040n), -1n);
        assert.equal(instance.exports.exit(7n), 0n);
    }
} else {
    let calls = 0;
    const instance = new WebAssembly.Instance(module, {
        env: { "wasi_snapshot_preview1.args_sizes_get": () => ++calls },
    });
    instance.exports._start();
    assert.equal(calls, 1);
    assert.equal(instance.exports.memory, undefined);
}
