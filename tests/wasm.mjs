import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const module = new WebAssembly.Module(readFileSync(0));
const linked = process.argv[2] === "--linked";
assert.deepEqual(WebAssembly.Module.imports(module), linked ? [] : [
    { module: "env", name: "increment", kind: "function" },
]);
const { exports: f } = new WebAssembly.Instance(module, { env: { increment: x => x + 1 } });
assert.equal(f.call(20), 41);
assert.equal(f.invoke(f.pointer(), 21), 42);
const callback = f.__indirect_function_table.grow(1, f.double);
assert.equal(f.invoke(BigInt(callback), 6), 12);
// wasm-ld can assign slot one to double. Grow a wrong-signature slot explicitly.
const wrong = linked ? BigInt(f.__indirect_function_table.grow(1, f.outer)) : 1n;
for (const ptr of [0n, wrong, f.pointer() + 0x100000000n]) {
    assert.throws(() => f.invoke(ptr, 1), WebAssembly.RuntimeError);
}
assert.equal(f.long(151), 1);
for (let i = 0; i < 40000; i++) assert.equal(f.outer(17n, 42n), 17n);
assert.equal(f.swap(100, 42, 17), 42);
assert.equal(f.swap(101, 42, 17), 17);
assert.equal(f.negate(0), 1);
assert.equal(f.negate(4), 0);
assert.equal(f.sum(16777216, 1), 16777216);
assert.equal(f.sum(Infinity, 1), 2147483647);
assert.equal(f.sum(NaN, 1), 0);
assert.equal(f.unordered(NaN, 0), 1);
assert.equal(f.unordered(2, 3), 0);
assert.equal(f.mem(5n, 0xff80), -128n);
assert.deepEqual([...new Uint8Array(f.memory.buffer, 3, 2)], [128, 255]);
for (const address of [0n, BigInt(f.memory.buffer.byteLength + 1), 0x100000005n]) {
    assert.throws(() => f.mem(address, 1), WebAssembly.RuntimeError);
}
assert.throws(() => f.fail(7n, 8n), WebAssembly.RuntimeError);
const signed = x => BigInt.asIntN(64, x);
const unsigned = x => BigInt.asUintN(64, x);
const min = -(1n << 63n);
const values = [min, min + 1n, -4294967297n, -1n, 0n, 1n, 63n, 65n, 4294967295n, ~min];
for (const x of values) {
    for (const y of values) {
        assert.equal(f.div(x, y), y ? signed(x / y) : -1n);
        assert.equal(f.rem(x, y), y ? signed(unsigned(x) % unsigned(y)) : x);
        assert.equal(f.high(x, y), (x * y) >> 64n);
        assert.equal(f.upper(x, y), signed((unsigned(x) * unsigned(y)) >> 64n));
        const shift = y & 63n;
        assert.equal(f.rol(x, y), signed((x << shift) | (unsigned(x) >> (64n - shift))));
    }
}
const view = new DataView(f.memory.buffer);
assert.equal(f.getLinks(), BigInt(f.links.value));
assert.equal(BigInt(f.bytes.value) % 64n, 0n);
assert.equal(view.getUint8(Number(f.bytes.value) + 2), 17);
assert.equal(view.getBigUint64(Number(f.links.value), true), BigInt(f.bytes.value) + 2n);
assert.equal(f.invoke(view.getBigUint64(Number(f.links.value) + 8, true), 7), 14);
assert.equal(view.getBigUint64(Number(f.pool.value) + 69992, true), 0n);
assert.deepEqual(f.pair(42n, -1.5), [42n, -1.5]);
assert.equal(f.project(42n, -1.5), -1.5);
const words = x => [signed(x), signed(x >> 64n)];
const wideValues = [-(1n << 127n), -1n, 0n, 1n, (1n << 64n) - 1n, (1n << 127n) - 1n];
for (const x of wideValues) {
    assert.deepEqual(f.wideTwice(...words(x)), words(2n * x));
    for (const y of wideValues) {
        const args = [...words(x), ...words(y)];
        assert.deepEqual(f.wideAdd(...args), words(x + y));
        assert.deepEqual(f.wideMul(...args), words(x * y));
        assert.deepEqual(f.wideDiv(...args), words(y ? x / y : -1n));
    }
}
new Int32Array(f.memory.buffer, 32, 4).set([0, 10, 2, 1]);
new Int32Array(f.memory.buffer, 48, 4).set([1, 2, 1, 3]);
assert.equal(f.signs(32n, 32n, 48n), 32n);
assert.deepEqual([...new Int32Array(f.memory.buffer, 32, 4)], [9, 0, 0, 0]);

// Shift all lanes by three less than their bits.
const bytes = [0x81, 0x7f, 0xff, 0x01, 0x80, 0xfe, 0x35, 0xca, 0, 1, 2, 3, 4, 5, 6, 0x87];
for (const bits of [8, 16, 32, 64]) {
    const lanes = new DataView(f.memory.buffer, 32, 16);
    const count = BigInt(bits - 3);
    const read = signed => Array.from({ length: 128 / bits }, (_, i) => {
        let lane = 0n;
        for (let j = bits / 8; j-- > 0;) lane = lane << 8n | BigInt(lanes.getUint8(i * bits / 8 + j));
        return signed ? BigInt.asIntN(bits, lane) : lane;
    });
    for (const [op, shift] of [
        ["Shl", n => n << count], ["ShrU", n => n >> count], ["ShrS", n => n >> count],
    ]) {
        bytes.forEach((n, i) => lanes.setUint8(i, n));
        const expected = read(op === "ShrS").map(n => BigInt.asUintN(bits, shift(n)));
        f[`shift${bits}${op}`](32n, 32n);
        assert.deepEqual(read(false), expected, `shift ${bits} ${op}`);
    }
}
