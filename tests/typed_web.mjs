import assert from 'node:assert/strict';
import createModule from '../target/typed-web.cjs';

const api = await createModule();
assert.equal(api._run(), 42n);
assert.equal(api._sp() % 16n, 0n);
const before = api._pages();
assert.equal(api._grow(0n), before);
assert.equal(api._grow(-1n), -1n);
assert.equal(api._grow(1n), before);
assert.ok(api._pages() > before);
assert.equal(BigInt(api.HEAPU8.length), api._pages() * 65536n);
const ptr = api._malloc(8);
assert.ok(ptr);
assert.equal(api._fill(BigInt(ptr), 0xaan, 8n), 0n);
assert.deepEqual([...api.HEAPU8.subarray(ptr, ptr + 8)], Array(8).fill(0xaa));
api._free(ptr);
