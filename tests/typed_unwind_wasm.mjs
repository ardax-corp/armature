import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const original = -(1n << 63n);
const replacement = (1n << 63n) - 1n;
const failure = new Error('host exception');
const drops = [];
const drop = owner => drops.push(owner);
let fail = true;
let frame;
function observe(owner) {
    assert.equal(owner, replacement);
    if (fail) throw failure;
    return 42n;
}
const { instance } = await WebAssembly.instantiate(readFileSync(0), { env: {
    accept(value) {
        assert.equal(value, 42n);
        if (fail) throw failure;
        return value;
    },
    conditional_try(owner, mode) {
        assert.equal(owner, original);
        if (mode === -1n) throw failure;
        return [0n, owner, replacement][Number(mode)];
    },
    pair_step(a, b, delta) {
        if (fail) throw failure;
        return [a + delta, b + delta];
    },
    acquire_ref: () => 3n,
    release_ref: drop,
    report_guard(reason, site) {
        assert.deepEqual([reason, site, ...drops], [1n, 0x100000001n, 3n, replacement, original]);
        throw failure;
    },
    observe_refs(a, view, b, child, value) {
        if (fail) throw failure;
        return value;
    },
    first_call(count, pointer) {
        frame ??= pointer;
        assert.equal(pointer, frame);
        if (fail) throw failure;
        return 42n;
    },
    conditional_drop: drop,
    drop_pair_owner: drop,
    drop_ref: drop,
} });
const api = instance.exports;
const throws = (call, expected) => {
    assert.throws(call, error => error === failure);
    assert.deepEqual(drops.splice(0), expected);
    fail = false;
};
switch (process.argv[2]) {
case 'wide': {
    const call = () => api.divide(0n, 84n, 0n, 2n, original);
    throws(call, [original]);
    assert.equal(call(), 42n);
    assert.deepEqual(drops, [original]);
    break;
}
case 'conditional':
    for (const temporary of [42n, original, replacement]) {
        throws(() => api.conditional_outer(original, temporary, -1n), [temporary, original]);
        for (const mode of [0n, 1n, 2n]) {
            assert.equal(api.conditional_outer(original, temporary, mode),
                mode === 2n ? replacement : original);
            assert.deepEqual(drops.splice(0), [temporary]);
        }
    }
    break;
case 'throwing': {
    // Re-export a host import as a typed (i64) -> i64 table entry.
    const wrapper = new WebAssembly.Module(Uint8Array.from([
        0,97,115,109,1,0,0,0, 1,6,1,96,1,126,1,126,
        2,7,1,1,109,1,102,0,0, 7,5,1,1,102,0,0,
    ]));
    const { f } = new WebAssembly.Instance(wrapper, { m: { f: observe } }).exports;
    const index = BigInt(api.__indirect_function_table.grow(1, f));
    const call = () => api.outer(original, replacement, index);
    throws(call, [replacement, original]);
    assert.equal(call(), 42n);
    assert.deepEqual(drops, [replacement, original]);
    break;
}
case 'pair_cleanup': {
    const call = () => api.pair_guard(original, 1n, 2n, 3n);
    throws(call, [original]);
    assert.deepEqual(call(), [4n, 3n]);
    assert.deepEqual(drops, [original]);
    break;
}
case 'guard_cleanup': {
    const call = x => api.guard_add(original, 19n, replacement, x, 1n);
    throws(() => call(replacement), [3n, replacement, original]);
    fail = true;
    throws(() => call(2n), [3n, replacement, original]);
    assert.equal(call(2n), 3n);
    assert.deepEqual(drops, [original, replacement, 3n]);
    break;
}
case 'vararg_unwind': {
    // Re-export a typed (i32, i32) -> i64 callback for the second call.
    const wrapper = new WebAssembly.Module(Uint8Array.from([
        0,97,115,109,1,0,0,0, 1,7,1,96,2,127,127,1,126,
        2,7,1,1,109,1,102,0,0, 7,5,1,1,102,0,0,
    ]));
    let second = true;
    const { f } = new WebAssembly.Instance(wrapper, { m: { f(count, pointer) {
        assert.equal(pointer, frame);
        if (second) throw failure;
        return new DataView(api.memory.buffer).getBigInt64(pointer + 8, true);
    } } }).exports;
    const index = BigInt(api.__indirect_function_table.grow(1, f));
    const call = () => api.run_both(original, index, 2, 1.5, 4n);
    throws(call, [original]);
    throws(call, [original]);
    second = false;
    assert.equal(call(), 42n);
    assert.deepEqual(drops, [original]);
    break;
}
default: assert.fail('unknown cleanup fixture');
}
