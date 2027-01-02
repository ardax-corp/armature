import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
import { once } from 'node:events';

const module = workerData?.module ?? new WebAssembly.Module(readFileSync(0));
const memory = workerData?.memory ?? new WebAssembly.Memory({ initial: 2, maximum: 96, shared: true });
let slot;
let worker;
const { exports: api } = new WebAssembly.Instance(module, {
    env: { memory, visit(tid, argument, pointer) {
        assert.equal(tid, isMainThread ? 0 : 7);
        assert.equal(argument, 42);
        slot = pointer;
    } },
    wasi: { 'thread-spawn'(argument) {
        if (worker) return -1;
        worker = new Worker(new URL(import.meta.url), { workerData: { module, memory, argument } });
        return 7;
    } },
});
const data = new DataView(memory.buffer);
const initial = Number(api.initial.value);
if (isMainThread) {
    assert.equal(api.memory.buffer instanceof SharedArrayBuffer, true);
    assert.equal(data.getBigInt64(initial, true), 123n);
    // Simulate a live mutation and check worker instantiation preserves it.
    data.setBigInt64(initial, 456n, true);
    api.wasi_thread_start(0, 42);
    assert.equal(api.pages(), 18n);
    assert.equal(api.spawn(42n), 0n);
    assert.equal(api.spawn(43n), 1n);
    const exit = once(worker, 'exit');
    const [remote] = await once(worker, 'message');
    assert.deepEqual(await exit, [0]);
    assert.equal(remote - slot, 16n * 65536n);
    assert.equal(api.pages(), 34n);
    assert.equal(api.grow(1n), 34n);
    assert.equal(api.grow(100n), -1n);
    assert.equal(api.pages(), 35n);
    assert.equal(data.getUint32(256, true), 0xabababab);
    assert.equal(api.wait(256n, 0n, 0n), 1n); // value mismatch
    assert.equal(api.wait(512n, 0n, 0n), 2n); // timeout
    assert.equal(api.notify(512n, 1n), 0n);
    assert.throws(() => api.fill(1n << 32n, 0n, 1n), WebAssembly.RuntimeError);
} else {
    assert.equal(data.getBigInt64(initial, true), 456n);
    api.wasi_thread_start(7, workerData.argument);
    assert.equal(api.fill(128n, 0xabn, 4n), 0n);
    assert.equal(api.copy(256n, 128n, 4n), 0n);
    parentPort.postMessage(slot);
}
