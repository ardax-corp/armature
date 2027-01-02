import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { SourceMap } from "node:module";

const bytes = readFileSync(0);
const module = new WebAssembly.Module(bytes);
assert.equal(WebAssembly.Module.customSections(module, "name").length, 1);
const [section] = WebAssembly.Module.customSections(module, "sourceMappingURL");
const data = Buffer.from(section);
let length = 0, pos = 0;
do {
    length |= (data[pos] & 127) << (7 * pos);
} while (data[pos++] & 128);
assert.equal(length, data.length - pos);
const url = data.subarray(pos).toString();
assert.ok(url.startsWith("data:application/json;base64,"));
const map = new SourceMap(JSON.parse(Buffer.from(url.split(",")[1], "base64")));
const { exports: f } = new WebAssembly.Instance(module);
assert.equal(f.typed_checked(1, 41n), 42n);
assert.throws(() => f.typed_checked(0, 0n), error => {
    assert.ok(error instanceof WebAssembly.RuntimeError);
    const match = /wasm-function\[\d+\]:0x([\da-f]+)/.exec(error.stack);
    const offset = parseInt(match[1], 16);
    const row = map.findEntry(0, offset);
    assert.equal(row.generatedColumn, offset);
    assert.equal(row.originalSource, "typed.coil");
    assert.equal(row.originalLine, 19);
    assert.equal(row.originalColumn, 1);
    return true;
});
