// Execute the existing C producer's vector group with the same overlapping
// buffers and edge values as typed_vector_run.c.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const module = new WebAssembly.Module(readFileSync(0));
const { exports: f } = new WebAssembly.Instance(module);
const memory = f.memory.buffer;
const a = new Uint8Array(memory, 0, 18);
const b = new Uint8Array(memory, 32, 16);
for (let i = 0; i < a.length; i++) a[i] = 250 + i;
for (let i = 0; i < b.length; i++) b[i] = 3 * i + 17;
const expected = b.map((v, i) => (a[i] + v) ^ a[i]);
assert.equal(f.bytes16(1n, 0n, 32n), 1n);
assert.deepEqual(a.slice(1, 17), expected);
assert.equal(a[17], 11);

function run(Type, x, y, operation, result) {
    const left = new Type(memory, 0, x.length);
    left.set(x);
    new Type(memory, 32, y.length).set(y);
    assert.equal(operation(0n, 0n, 32n), 0n);
    assert.deepEqual([...left], result);
}
const shifts = [0, 15, 16, 17, 18, 19, 20, 65535];
run(Uint16Array, [1,2,3,4,5,6,7,8], shifts, f.shift8,
    shifts.map((s, i) => ((i + 1) << (s & 15)) & 65535));
run(Uint32Array, [4,7,9,0xffffffff], [2,1,2,2], f.reverse4, [1,11,8,6]);
f.copy4(32n, 0n);
assert.deepEqual([...new Uint32Array(memory, 32, 4)], [1,11,8,6]);
run(BigInt64Array, [-1n,0x100000001n], [7n,0x100000001n], f.product2, [-7n,0x200000001n]);
run(Float32Array, [-4,1,3,0.5], [2,3,4,5], f.mix4, [-12,4,15,3]);
run(Float64Array, [1,-3], [4,2], f.divide2, [0.25,-1.5]);
const z = new Float32Array(memory, 0, 6);
z.set([17,7,-4,5,10,23]);
new Float32Array(memory, 32, 4).set([-4,1,3,0.5]);
f.delta4(0n, 0n, 32n);
assert.deepEqual([...z], [17,11,-5,2,9.5,23]);
assert.equal(f.reverse_words(0n, 0x12345678abcdef01n), BigInt.asIntN(64, 0xabcdef0112345678n));
