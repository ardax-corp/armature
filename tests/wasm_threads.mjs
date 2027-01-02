// The module of testing/wasm_threads.coil: each instance has the stack it was given, and
// words are shared. The module comes on standard input, after `--linked` one of a linker.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { once } from 'node:events';
import { Worker, isMainThread, workerData } from 'node:worker_threads';

const module = workerData?.module ?? new WebAssembly.Module(readFileSync(0));
const memory = workerData?.memory ?? new WebAssembly.Memory({ initial: 18, maximum: 64, shared: true });
const linked = workerData?.linked ?? process.argv.includes('--linked');
const { exports: api } = new WebAssembly.Instance(module, { env: { memory } });
if (isMainThread) {
  const words = new BigInt64Array(memory.buffer);
  const at = (address) => words[Number(address) / 8];
  const count = BigInt(api.count.value);
  const place = BigInt(api.place.value);
  const frame = api.work(1n);
  // The static stack is between the first page and the data. A linker has it first.
  assert.ok(frame > 0n && frame < count);
  assert.equal(at(count), 6n);
  // No instance takes memory for a stack.
  const size = memory.buffer.byteLength;
  const floor = BigInt(memory.grow(1)) * 65536n;
  const worker = new Worker(new URL(import.meta.url), { workerData: { module, memory, linked, floor } });
  const exit = once(worker, 'exit');
  if (at(place) === 0n) {
    api.wait(place, 0n, 10_000_000_000n);
  }
  assert.deepEqual(await exit, [0]);
  assert.ok(at(place) >= floor && at(place) < floor + 65536n);
  // The second instance kept the data of the first.
  assert.equal(at(count), 43n);
  assert.equal(memory.buffer.byteLength, size + 65536);
  assert.equal(api.work(0n), frame);
  assert.equal(api.fetch_add(count, 2n), 43n);
  assert.equal(api.compare_exchange(count, 1n, 9n), 45n);
  assert.equal(api.compare_exchange(count, 45n, 9n), 45n);
  assert.equal(at(count), 9n);
  assert.equal(api.wait(count, 1n, -1n), 1n);
  assert.equal(api.wait(count, 9n, 1000n), 2n);
  assert.equal(api.notify(count, 1n), 0n);
  assert.throws(() => api.fetch_add(1n << 32n, 1n), WebAssembly.RuntimeError);
  // A frame of 64 bytes fits between these, and not between the next ones.
  api.stack(floor, floor + 64n);
  assert.equal(api.work(0n), floor);
  api.stack(floor, floor + 48n);
  assert.throws(() => api.work(0n), WebAssembly.RuntimeError);
} else {
  // No stack until it is given one, which a linked module cannot check.
  if (!linked) {
    assert.throws(() => api.work(1000n), WebAssembly.RuntimeError);
  }
  api.wasi_thread_start(1, Number(workerData.floor));
}
