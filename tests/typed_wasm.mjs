import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const module = new WebAssembly.Module(readFileSync(0));
const { exports: f } = new WebAssembly.Instance(module, { env: { offset: i => 8n * i } });
assert.deepEqual(f.checked(40n, 2n), [42n, 0n]);
assert.deepEqual(f.checked((1n << 63n) - 1n, 1n), [123n, 1n]);
assert.equal(f.relay(19n, 23n), 42n);
assert.equal(f.sum(31n, 11n), 42n);
assert.deepEqual(f.wide(-1n, 2n, 1n, 3n), [0n, 6n]);
for (const bits of [0n, 0x3fc00000ffffffffn, 0x7ff0000000000001n, -1n]) {
    assert.equal(f.compact(bits), bits);
}
assert.equal(f.lookup(0n), 42n);
assert.equal(f.lookup(1n), -(1n << 63n));
assert.equal(f.lookup(2n), -19n);
assert.equal(new DataView(f.memory.buffer).getBigInt64(Number(f.values.value), true), 42n);
