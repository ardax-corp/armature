// Runs the module that testing/wasm_frames.coil writes.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const failure = new Error('host exception');
const seen = [];
let fail = true;
let pointer;
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), { env: {
    fail(p) {
        pointer ??= p;
        assert.equal(p, pointer, 'the stack is where it was');
        if (fail) throw failure;
        return 1n;
    },
    seen(owner, own, value) {
        assert.notEqual(owner, own);
        seen.push([owner - pointer !== 0n, value]);
    },
} });
const api = instance.exports;
assert.deepEqual(Object.keys(api).sort(), ['deep', 'even', 'here', 'memory', 'outer']);
// Each release reads a slot of the frame that the exception leaves.
for (let i = 0; i < 3; i++) {
    assert.throws(() => api.outer(), error => error === failure);
    assert.deepEqual(seen.splice(0), [[false, 42n], [true, 43n]]);
}
fail = false;
assert.equal(api.outer(), 44n);
assert.deepEqual(seen.splice(0).length, 0);
// These take no stack, neither the engine's nor the one in memory.
assert.equal(api.even(3000000n), 1n);
assert.equal(api.even(3000001n), 0n);
assert.deepEqual(api.here(3000000n), [1n, 7n]);
assert.deepEqual(api.here(3000001n), [0n, 7n]);
// The frames count what the engine needs, so half of its usual stack is enough for this.
const calls = api.deep(pointer - 384n * 1024n);
assert(calls > 1000n && calls < 384n * 1024n / 64n, `${calls} calls`);
