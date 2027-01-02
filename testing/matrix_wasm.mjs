// Runs modules for matrix_wasm.py. One JSON request per line, one reply each.
import { readFileSync } from "node:fs";
import { createInterface } from "node:readline";

const SLOTS = 16;
let module;

const view = new DataView(new ArrayBuffer(8));
function encode(type, value) {
    if (type === "i32") return String(value >>> 0);
    if (type === "i64") return String(BigInt.asUintN(64, value));
    if (type === "f32") {
        view.setFloat32(0, value);
        return String(view.getUint32(0));
    }
    view.setFloat64(0, value);
    return String(view.getBigUint64(0));
}

function decode(type, text) {
    const bits = BigInt(text);
    if (type === "i32") return Number(BigInt.asIntN(32, bits));
    if (type === "i64") return BigInt.asIntN(64, bits);
    if (type === "f32") {
        view.setUint32(0, Number(bits));
        return view.getFloat32(0);
    }
    view.setBigUint64(0, bits);
    return view.getFloat64(0);
}

const hex = bytes => Buffer.from(bytes).toString("hex");

function run({ name, params, args, results, data, memory, table, calls }) {
    const { exports } = new WebAssembly.Instance(module);
    const shared = () => new Uint8Array(exports.memory.buffer, data, memory.length / 2);
    // A module without loads and stores has no memory.
    if (exports.memory) shared().set(Buffer.from(memory, "hex"));
    const functions = exports.__indirect_function_table;
    const events = [];
    // An indirect call checks the signature, so each slot holds the host
    // function that the next expected call wants and nothing else.
    function arm(n) {
        if (n) functions.set(table + 16 * calls[n - 1].index, null);
        if (n === calls.length) return;
        const call = calls[n];
        functions.set(table + 16 * call.index, new WebAssembly.Function(
            { parameters: call.params, results: call.results },
            (...given) => {
                let tail = [];
                if (call.tail) {
                    const at = given.pop() >>> 0;
                    const stack = new DataView(exports.memory.buffer);
                    tail = call.tail.map(({ type, offset }) => type === "i32"
                        ? String(stack.getUint32(at + offset, true))
                        : String(stack.getBigUint64(at + offset, true)));
                }
                events.push({
                    args: [...given.map((v, i) => encode(call.params[i], v)), ...tail],
                    memory: exports.memory ? hex(shared()) : memory,
                });
                if (exports.memory) shared()[call.touched] ^= 0xff;
                arm(n + 1);
                const values = call.values.map((v, i) => decode(call.results[i], v));
                return values.length > 1 ? values : values[0];
            },
        ));
    }
    if (calls.length) {
        functions.grow(table + 16 * SLOTS - functions.length);
        arm(0);
    }
    let outcome;
    try {
        const got = exports[name](...args.map((v, i) => decode(params[i], v)));
        outcome = ["return", (results.length > 1 ? got : [got]).map((v, i) => encode(results[i], v))];
    } catch (error) {
        if (!(error instanceof WebAssembly.RuntimeError)) throw error;
        outcome = ["trap", error.message];
    }
    return { outcome, events, memory: exports.memory ? hex(shared()) : memory };
}

for await (const line of createInterface({ input: process.stdin })) {
    const request = JSON.parse(line);
    let reply;
    try {
        if (request.load) {
            module = new WebAssembly.Module(readFileSync(request.load));
            reply = WebAssembly.Module.exports(module).map(e => e.name);
        } else {
            reply = run(request);
        }
    } catch (error) {
        reply = { error: String(error) };
    }
    console.log(JSON.stringify(reply));
}
