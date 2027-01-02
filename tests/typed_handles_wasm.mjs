// An import that declines ownership returns zero. The failure edge must
// then release the original value exactly once, even after earlier moves.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const module = new WebAssembly.Module(readFileSync(0));
let live, attempts, drops, failAt, sum;
const env = {
    host_append(owner, current, next) {
        assert.equal(owner, live);
        assert.equal(current, next + 1n);
        if (++attempts === failAt) return 0n;
        sum += Number(current);
        return ++live;
    },
    host_drop(owner) {
        assert.equal(owner, live);
        live = 0n;
        drops++;
    },
    host_read(owner) {
        assert.equal(owner, live);
        return sum;
    },
};
const { exports: f } = new WebAssembly.Instance(module, { env });
for (let n = 0; n <= 32; n++) {
    for (failAt = 0; failAt <= n; failAt++) {
        live = 1n;
        sum = 11;
        drops = attempts = 0;
        assert.equal(f.typed_build(live, n), failAt ? -1 : 11 + n * (n + 1) / 2);
        assert.equal(attempts, failAt || n);
        assert.equal(drops, 1);
        assert.equal(live, 0n);
    }
}
