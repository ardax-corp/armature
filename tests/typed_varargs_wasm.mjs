import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const module = new WebAssembly.Module(readFileSync(0));
const env = {
    var_count(count, pointer) {
        if (count === 0) {
            assert.equal(pointer, 0);
            return 0n;
        }
        return new DataView(f.memory.buffer).getBigInt64(pointer, true);
    },
    var_probe(x, flag, count, pointer) {
        assert.deepEqual([x, flag, count, pointer % 16], [1.5, 1, 23, 0]);
        const data = new DataView(f.memory.buffer);
        for (let i = 0; i < 4; i++) {
            const start = pointer + i * 40;
            assert.equal(data.getFloat64(start, true), x);
            assert.equal(data.getInt32(start + 8, true), flag);
            assert.equal(data.getBigInt64(start + 16, true), -123n);
            assert.equal(data.getFloat64(start + 24, true), 3.25);
            assert.equal(data.getInt32(start + 32, true), count);
        }
        return 42n;
    },
};
const { exports: f } = new WebAssembly.Instance(module, { env });
assert.equal(f.var_empty(0), 0n);
assert.equal(f.var_word(1, -3n), -3n);
assert.equal(f.var_direct(0n, 1.5, 1, 23, -123n, 3.25), 42n ^ -123n);
assert.throws(() => f.var_indirect(0n, 1.5, 1, 23, -123n, 3.25), WebAssembly.RuntimeError);
