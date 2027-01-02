import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const { instance } = await WebAssembly.instantiate(readFileSync(0), {
    env: { host_offset: index => index * 8n },
});
const { lookup, scale } = instance.exports;
assert.deepEqual([0n, 1n, 2n].map(lookup), [-(1n << 63n), 0x1122334455667788n, -19n]);
assert.equal(scale(28), 42);
