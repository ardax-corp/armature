// The workloads of testing/cost_cases.coil as Cranelift IR.
use crate::build::{Body, Workload};
use cranelift_codegen::ir::condcodes::IntCC;
use cranelift_codegen::ir::types::{F32, F64, I32, I64, I8};
use cranelift_codegen::ir::{InstBuilder, MemFlagsData, StackSlotData, StackSlotKind, Value};
use cranelift_codegen::isa::TargetFrontendConfig;
use cranelift_frontend::Switch;

pub fn workload(name: &str, config: TargetFrontendConfig) -> Workload {
    let mut w = Workload::default();
    match name {
        "arrays" => arrays(&mut w, config),
        "tuples" => tuples(&mut w, config),
        "tagged" => tagged(&mut w, config),
        "tiny" => tiny(&mut w, config),
        "large" => large(&mut w, config, 160),
        "pressure" => pressure(&mut w, config),
        "calls" => calls(&mut w, config),
        "recursion" => recursion(&mut w, config),
        "locals" => locals(&mut w, config),
        "probe" => probe(&mut w, config),
        "interpreter" => interpreter(&mut w, config),
        "sort" => sort(&mut w, config),
        "parser" => parser(&mut w, config),
        "matrix" => matrix(&mut w, config),
        "search" => search(&mut w, config),
        "blocks5000" => large(&mut w, config, 1250),
        _ => {
            let size = name.strip_prefix("functions").and_then(|n| n.parse().ok());
            many(&mut w, config, size.expect("unknown workload"));
        }
    }
    w
}

fn bits(f: &mut Body, value: Value) -> Value {
    f.b.ins().bitcast(I64, MemFlagsData::new(), value)
}

fn arrays(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("multiply", &[I64; 4], &[I64], config, |f, args| {
        let head = f.block(&[I64; 4]);
        let body = f.block(&[]);
        let end = f.block(&[]);
        f.jump(head, args);
        let p = f.enter(head);
        f.branch(p[0], body, &[], end, &[]);
        f.enter(body);
        let x = f.load(F32, p[1], 0);
        let y = f.load(F32, p[3], 0);
        let product = f.b.ins().fmul(x, y);
        let sum = f.b.ins().fadd(product, x);
        f.store(sum, p[2]);
        let next = [f.add(p[0], -1), f.add(p[1], 4), f.add(p[2], 4), f.add(p[3], 4)];
        f.jump(head, &next);
        f.enter(end);
        f.give(&[p[2]]);
    });
    w.define("dot", &[I64, I64, I64, F32], &[F32], config, |f, args| {
        let sum = f.down(args[0], &[args[3]], &[F32], |f, n, sum| {
            let i = f.add(n, -1);
            let offset = f.mul(i, 4);
            let p = f.b.ins().iadd(args[1], offset);
            let x = f.load(F32, p, 0);
            let p = f.b.ins().iadd(args[2], offset);
            let y = f.load(F32, p, 0);
            let product = f.b.ins().fmul(x, y);
            vec![f.b.ins().fadd(sum[0], product)]
        });
        f.give(&sum);
    });
    w.define("reduce", &[I64; 3], &[I64], config, |f, args| {
        let end = f.down(args[1], &[args[0], args[2]], &[I64, I64], |f, _, s| {
            let value = f.load(I64, s[1], 0);
            vec![f.b.ins().bxor(s[0], value), f.add(s[1], 8)]
        });
        f.give(&end[..1]);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let right = f.add(args[0], 1024);
        let out = f.add(args[0], 2048);
        f.call("multiply", &[args[1], args[0], out, right]);
        let one = f.b.ins().f32const(1.0);
        let sum = f.call("dot", &[args[1], out, right, one])[0];
        let sum = f.b.ins().bitcast(I32, MemFlagsData::new(), sum);
        let sum = f.b.ins().uextend(I64, sum);
        let words = f.b.ins().ushr_imm_u(args[1], 1);
        let result = f.call("reduce", &[sum, words, out]);
        f.give(&result);
    });
}

fn tuples(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("step", &[I64, I64], &[I64, I64], config, |f, args| {
        let scaled = f.mul(args[0], 3);
        let x = f.b.ins().iadd(scaled, args[1]);
        let shifted = f.b.ins().ushr_imm_u(args[1], 7);
        let y = f.b.ins().bxor(args[0], shifted);
        f.give(&[x, y]);
    });
    w.define("blend", &[F64, F64], &[F64, F64], config, |f, args| {
        let half = f.b.ins().f64const(0.5);
        let x = f.b.ins().fmul(args[0], half);
        let x = f.b.ins().fadd(x, args[1]);
        let y = f.b.ins().fmul(args[1], half);
        let y = f.b.ins().fsub(y, args[0]);
        f.give(&[x, y]);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let mut start = vec![f.load(I64, args[0], 0), f.load(I64, args[0], 8)];
        for offset in [16, 24] {
            let value = f.load(I64, args[0], offset);
            start.push(f.b.ins().fcvt_from_sint(F64, value));
        }
        let end = f.down(args[1], &start, &[I64, I64, F64, F64], |f, _, s| {
            let mut next = f.call("step", &s[..2]);
            next.extend(f.call("blend", &s[2..]));
            next
        });
        let mut sum = f.b.ins().bxor(end[0], end[1]);
        for value in &end[2..] {
            let word = bits(f, *value);
            sum = f.b.ins().iadd(sum, word);
        }
        f.give(&[sum]);
    });
}

fn tagged(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("visit", &[I64, I64], &[I64], config, |f, args| {
        let (record, sum) = (args[0], args[1]);
        let end = f.block(&[I64]);
        for tag in 0..3 {
            let have = f.load(I64, record, 0);
            let test = f.b.ins().icmp_imm_s(IntCC::Equal, have, tag);
            let yes = f.block(&[]);
            let no = f.block(&[]);
            f.branch(test, yes, &[], no, &[]);
            f.enter(yes);
            let payload = f.load(I64, record, 8);
            let result = match tag {
                0 => f.b.ins().iadd(sum, payload),
                1 => {
                    let x = f.b.ins().bxor(sum, payload);
                    f.mul(x, 31)
                }
                _ => {
                    let quotient = f.b.ins().sdiv_imm_s(payload, 10);
                    let rest = f.b.ins().srem_imm_s(payload, 10);
                    let x = f.b.ins().isub(sum, quotient);
                    f.b.ins().iadd(x, rest)
                }
            };
            f.jump(end, &[result]);
            f.enter(no);
        }
        let payload = f.load(I64, record, 8);
        let have = f.load(I64, record, 0);
        let x = f.b.ins().iadd(payload, have);
        let result = f.b.ins().bxor(sum, x);
        f.jump(end, &[result]);
        let result = f.enter(end);
        f.give(&result);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let seven = f.int(7);
        let end = f.down(args[1], &[args[0], seven], &[I64, I64], |f, _, s| {
            let sum = f.call("visit", s)[0];
            vec![f.add(s[0], 16), sum]
        });
        f.give(&end[1..]);
    });
}

fn tiny(w: &mut Workload, config: TargetFrontendConfig) {
    for k in 0..48 {
        w.define(&format!("tiny{k}"), &[I64], &[I64], config, |f, args| {
            let n = f.int(k * 5 + 3);
            let result = match k % 4 {
                0 => f.b.ins().iadd(args[0], n),
                1 => f.b.ins().bxor(args[0], n),
                2 => f.b.ins().imul(args[0], n),
                _ => {
                    let half = f.b.ins().ushr_imm_u(args[0], 1);
                    f.b.ins().iadd(half, n)
                }
            };
            f.give(&[result]);
        });
    }
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let x = f.load(I64, args[0], 0);
        let end = f.down(args[1], &[x], &[I64], |f, _, s| {
            (0..48).fold(s.to_vec(), |x, k| f.call(&format!("tiny{k}"), &x))
        });
        f.give(&end);
    });
}

fn large(w: &mut Workload, config: TargetFrontendConfig, diamonds: i64) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let start = [f.load(I64, args[0], 0), f.load(I64, args[0], 8)];
        let end = f.down(args[1], &start, &[I64, I64], |f, _, s| {
            let (mut x, mut y) = (s[0], s[1]);
            for k in 0..diamonds {
                let test = if k % 8 == 7 {
                    let n = f.int(k);
                    f.b.ins().icmp_imm_u(IntCC::UnsignedLessThan, n, 1000)
                } else {
                    f.b.ins().icmp(IntCC::UnsignedLessThan, x, y)
                };
                let yes = f.block(&[]);
                let no = f.block(&[]);
                let join = f.block(&[I64, I64]);
                f.branch(test, yes, &[], no, &[]);
                f.enter(yes);
                let a = f.add(x, k + 1);
                let again = f.add(x, k + 1);
                let mixed = f.b.ins().bxor(a, y);
                f.jump(join, &[mixed, again]);
                f.enter(no);
                let product = f.mul(y, k + 3);
                f.jump(join, &[product, x]);
                let next = f.enter(join);
                (x, y) = (next[0], next[1]);
            }
            vec![x, y]
        });
        let result = f.b.ins().bxor(end[0], end[1]);
        f.give(&[result]);
    });
}

fn pressure(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let start: Vec<Value> = (0..24).map(|j| f.load(I64, args[0], j * 8)).collect();
        let end = f.down(args[1], &start, &[I64; 24], |f, count, s| {
            let mut next = Vec::new();
            for j in 0..24 {
                let x = f.b.ins().bxor(s[(j + 1) % 24], count);
                next.push(f.b.ins().iadd(s[j], x));
            }
            next
        });
        let mut sum = end[0];
        for value in &end[1..] {
            let scaled = f.mul(sum, 31);
            sum = f.b.ins().bxor(scaled, *value);
        }
        f.give(&[sum]);
    });
}

fn calls(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("mix", &[I64; 3], &[I64], config, |f, args| {
        let sum = f.mixed(args[0], args[1]);
        let result = f.b.ins().bxor(sum, args[2]);
        f.give(&[result]);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let mut values = Vec::new();
        for j in 0..12 {
            let value = f.load(I64, args[0], j * 8);
            values.push(f.add(value, j.into()));
        }
        let one = f.int(1);
        let end = f.down(args[1], &[one], &[I64], |f, count, s| {
            values.iter().fold(s.to_vec(), |sum, value| f.call("mix", &[sum[0], *value, count]))
        });
        f.give(&end);
    });
}

fn recursion(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("walk", &[I64, I64], &[I64], config, |f, args| {
        let end = f.block(&[]);
        let more = f.block(&[]);
        let small = f.b.ins().icmp_imm_s(IntCC::SignedLessThan, args[1], 2);
        f.branch(small, end, &[], more, &[]);
        f.enter(end);
        let one = f.int(1);
        f.give(&[one]);
        f.enter(more);
        let before = f.add(args[1], -1);
        let left = f.call("walk", &[args[0], before])[0];
        let before = f.add(args[1], -2);
        let right = f.call("walk", &[args[0], before])[0];
        let word = f.word(args[0], args[1]);
        let both = f.b.ins().iadd(left, right);
        let sum = f.b.ins().iadd(both, word);
        f.give(&[sum]);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let result = f.call("walk", args);
        f.give(&result);
    });
}

// A frontend with Cranelift's variable builder would not put these fields in
// memory, so they are block parameters here.
fn locals(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let start: Vec<Value> = [0, 8, 16, 24].map(|n| f.int(n)).to_vec();
        let end = f.up(args[1], &start, &[I64; 4], |f, i, s| {
            let x = f.word(args[0], i);
            let total = f.b.ins().iadd(s[0], x);
            let scaled = f.mul(x, 3);
            let mixed = f.b.ins().bxor(s[1], scaled);
            let test = f.b.ins().icmp(IntCC::SignedGreaterThan, x, s[2]);
            let more = f.block(&[]);
            let join = f.block(&[I64]);
            f.branch(test, more, &[], join, &[s[2]]);
            f.enter(more);
            f.jump(join, &[x]);
            let most = f.enter(join)[0];
            vec![total, mixed, most, f.b.ins().iadd(s[3], most)]
        });
        let mut result = end[0];
        for value in &end[1..] {
            let scaled = f.mul(result, 31);
            result = f.b.ins().bxor(scaled, *value);
        }
        f.give(&[result]);
    });
}

fn probe(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("find", &[I64, I64], &[I64], config, |f, args| {
        let head = f.block(&[I64]);
        let hit = f.block(&[]);
        let other = f.block(&[]);
        let miss = f.block(&[]);
        let step = f.block(&[]);
        let factor = f.int(0x9e3779b97f4a7c15u64 as i64);
        let hash = f.b.ins().imul(args[1], factor);
        let slot = f.b.ins().ushr_imm_u(hash, 57);
        f.jump(head, &[slot]);
        let slot = f.enter(head)[0];
        let offset = f.mul(slot, 16);
        let entry = f.b.ins().iadd(args[0], offset);
        let found = f.load(I64, entry, 0);
        let same = f.b.ins().icmp(IntCC::Equal, found, args[1]);
        f.branch(same, hit, &[], other, &[]);
        f.enter(hit);
        let value = f.load(I64, entry, 8);
        f.give(&[value]);
        f.enter(other);
        let empty = f.b.ins().icmp_imm_s(IntCC::Equal, found, 0);
        f.branch(empty, miss, &[], step, &[]);
        f.enter(miss);
        let zero = f.int(0);
        f.give(&[zero]);
        f.enter(step);
        let next = f.add(slot, 1);
        let next = f.b.ins().band_imm_s(next, 127);
        f.jump(head, &[next]);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let zero = f.int(0);
        let end = f.up(args[1], &[zero], &[I64], |f, i, s| {
            let keys = f.add(args[0], 2048);
            let key = f.word(keys, i);
            let value = f.call("find", &[args[0], key])[0];
            vec![f.mixed(s[0], value)]
        });
        f.give(&end);
    });
}

fn interpreter(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let slot = f.b.create_sized_stack_slot(StackSlotData::new(StackSlotKind::ExplicitSlot, 64, 3));
        let registers = f.b.ins().stack_addr(I64, slot, 0);
        f.store(args[1], registers);
        for j in 1..8 {
            let value = f.load(I64, args[0], 1024 + j * 8);
            let to = f.add(registers, (j * 8).into());
            f.store(value, to);
        }
        let dispatch = f.block(&[I64]);
        f.jump(dispatch, &[args[0]]);
        let at = f.enter(dispatch)[0];
        let opcode = f.byte(at, 0);
        let halt = f.block(&[]);
        let arms: Vec<_> = (1..9).map(|_| f.block(&[])).collect();
        let mut switch = Switch::new();
        for (i, arm) in arms.iter().enumerate() {
            switch.set_entry(i as u128 + 1, *arm);
        }
        switch.emit(&mut f.b, opcode, halt);
        let register = |f: &mut Body, operand| {
            let index = f.byte(at, operand);
            f.element(registers, index)
        };
        let immediate = |f: &mut Body| {
            let value = f.load(I8, at, 3);
            f.b.ins().sextend(I64, value)
        };
        f.enter(halt);
        let p = register(f, 1);
        let result = f.load(I64, p, 0);
        f.give(&[result]);
        for (i, arm) in arms.iter().enumerate() {
            f.enter(*arm);
            let code = i + 1;
            let target = register(f, 1);
            if code == 7 {
                let value = f.load(I64, target, 0);
                let taken = f.b.ins().icmp_imm_s(IntCC::NotEqual, value, 0);
                let skip = f.add(at, 4);
                let distance = immediate(f);
                let distance = f.mul(distance, 4);
                let back = f.b.ins().iadd(at, distance);
                f.branch(taken, dispatch, &[back], dispatch, &[skip]);
                continue;
            }
            let p = register(f, 2);
            let x = f.load(I64, p, 0);
            let value = match code {
                1..=4 => {
                    let p = register(f, 3);
                    let y = f.load(I64, p, 0);
                    match code {
                        1 => f.b.ins().iadd(x, y),
                        2 => f.b.ins().isub(x, y),
                        3 => f.b.ins().imul(x, y),
                        _ => f.b.ins().bxor(x, y),
                    }
                }
                5 => {
                    let n = immediate(f);
                    f.b.ins().ushr(x, n)
                }
                6 => {
                    let n = immediate(f);
                    f.b.ins().iadd(x, n)
                }
                _ => {
                    let index = f.b.ins().band_imm_s(x, 63);
                    let memory = f.add(args[0], 1024);
                    f.word(memory, index)
                }
            };
            f.store(value, target);
            let next = f.add(at, 4);
            f.jump(dispatch, &[next]);
        }
    });
}

fn sort(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("sift", &[I64; 3], &[I64], config, |f, args| {
        let (a, n) = (args[0], args[2]);
        let head = f.block(&[I64]);
        let inside = f.block(&[]);
        let two = f.block(&[]);
        let pick = f.block(&[I64]);
        let swap = f.block(&[]);
        let end = f.block(&[]);
        let x = f.word(a, args[1]);
        f.jump(head, &[args[1]]);
        let root = f.enter(head)[0];
        let child = f.mul(root, 2);
        let child = f.add(child, 1);
        let test = f.b.ins().icmp(IntCC::SignedLessThan, child, n);
        f.branch(test, inside, &[], end, &[]);
        f.enter(inside);
        let other = f.add(child, 1);
        let test = f.b.ins().icmp(IntCC::SignedLessThan, other, n);
        f.branch(test, two, &[], pick, &[child]);
        f.enter(two);
        let right = f.word(a, other);
        let left = f.word(a, child);
        let test = f.b.ins().icmp(IntCC::SignedGreaterThan, right, left);
        f.branch(test, pick, &[other], pick, &[child]);
        let best = f.enter(pick)[0];
        let value = f.word(a, best);
        let test = f.b.ins().icmp(IntCC::SignedGreaterThanOrEqual, x, value);
        f.branch(test, end, &[], swap, &[]);
        f.enter(swap);
        let value = f.word(a, best);
        let p = f.element(a, root);
        f.store(value, p);
        f.jump(head, &[best]);
        f.enter(end);
        let p = f.element(a, root);
        f.store(x, p);
        f.give(&[root]);
    });
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let n = args[1];
        let a = f.add(args[0], 2048);
        f.up(n, &[], &[], |f, i, _| {
            let value = f.word(args[0], i);
            let p = f.element(a, i);
            f.store(value, p);
            vec![]
        });
        let half = f.b.ins().ushr_imm_u(n, 1);
        f.down(half, &[], &[], |f, k, _| {
            let parent = f.add(k, -1);
            f.call("sift", &[a, parent, n]);
            vec![]
        });
        let last = f.add(n, -1);
        f.down(last, &[], &[], |f, end, _| {
            let top = f.load(I64, a, 0);
            let value = f.word(a, end);
            f.store(value, a);
            let p = f.element(a, end);
            f.store(top, p);
            let zero = f.int(0);
            f.call("sift", &[a, zero, end]);
            vec![]
        });
        let zero = f.int(0);
        let sum = f.up(n, &[zero], &[I64], |f, i, s| {
            let value = f.word(a, i);
            vec![f.mixed(s[0], value)]
        });
        f.give(&sum);
    });
}

fn parser(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let end = f.b.ins().iadd(args[0], args[1]);
        let head = f.block(&[I64, I64]);
        let read = f.block(&[]);
        let minus = f.block(&[]);
        let check = f.block(&[]);
        let skip = f.block(&[]);
        let digits = f.block(&[I64, I64, I64]);
        let next = f.block(&[]);
        let digit = f.block(&[]);
        let stop = f.block(&[]);
        let negate = f.block(&[]);
        let number = f.block(&[I64]);
        let done = f.block(&[]);
        let zero = f.int(0);
        f.jump(head, &[args[0], zero]);
        let state = f.enter(head);
        let (at, sum) = (state[0], state[1]);
        let test = f.b.ins().icmp(IntCC::UnsignedLessThan, at, end);
        f.branch(test, read, &[], done, &[]);
        f.enter(read);
        let first = f.byte(at, 0);
        let test = f.b.ins().icmp_imm_s(IntCC::Equal, first, 45);
        f.branch(test, minus, &[], check, &[]);
        f.enter(minus);
        let state = [f.add(at, 1), f.int(0), f.int(1)];
        f.jump(digits, &state);
        f.enter(check);
        let value = f.add(first, -48);
        let test = f.b.ins().icmp_imm_u(IntCC::UnsignedLessThanOrEqual, value, 9);
        let zero = f.int(0);
        f.branch(test, digits, &[at, zero, zero], skip, &[]);
        f.enter(skip);
        let after = f.add(at, 1);
        f.jump(head, &[after, sum]);
        let state = f.enter(digits);
        let (p, value, negative) = (state[0], state[1], state[2]);
        let test = f.b.ins().icmp(IntCC::UnsignedLessThan, p, end);
        f.branch(test, next, &[], stop, &[]);
        f.enter(next);
        let d = f.byte(p, 0);
        let d = f.add(d, -48);
        let test = f.b.ins().icmp_imm_u(IntCC::UnsignedLessThanOrEqual, d, 9);
        f.branch(test, digit, &[], stop, &[]);
        f.enter(digit);
        let scaled = f.mul(value, 10);
        let longer = f.b.ins().iadd(scaled, d);
        let after = f.add(p, 1);
        f.jump(digits, &[after, longer, negative]);
        f.enter(stop);
        let test = f.b.ins().icmp_imm_s(IntCC::NotEqual, negative, 0);
        f.branch(test, negate, &[], number, &[value]);
        f.enter(negate);
        let opposite = f.b.ins().ineg(value);
        f.jump(number, &[opposite]);
        let value = f.enter(number)[0];
        let scaled = f.mul(sum, 31);
        let mixed = f.b.ins().bxor(scaled, value);
        f.jump(head, &[p, mixed]);
        f.enter(done);
        f.give(&[sum]);
    });
}

fn matrix(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let (left, n) = (args[0], args[1]);
        let right = f.add(left, 1152);
        let out = f.add(left, 2304);
        f.up(n, &[], &[], |f, i, _| {
            f.up(n, &[], &[], |f, j, _| {
                let zero = f.b.ins().f64const(0.0);
                let sum = f.up(n, &[zero], &[F64], |f, k, s| {
                    let row = f.b.ins().imul(i, n);
                    let at = f.b.ins().iadd(row, k);
                    let p = f.element(left, at);
                    let x = f.load(F64, p, 0);
                    let row = f.b.ins().imul(k, n);
                    let at = f.b.ins().iadd(row, j);
                    let p = f.element(right, at);
                    let y = f.load(F64, p, 0);
                    let product = f.b.ins().fmul(x, y);
                    vec![f.b.ins().fadd(s[0], product)]
                });
                let row = f.b.ins().imul(i, n);
                let at = f.b.ins().iadd(row, j);
                let p = f.element(out, at);
                f.store(sum[0], p);
                vec![]
            });
            vec![]
        });
        let total = f.b.ins().imul(n, n);
        let zero = f.int(0);
        let hash = f.up(total, &[zero], &[I64], |f, m, s| {
            let value = f.word(out, m);
            vec![f.mixed(s[0], value)]
        });
        f.give(&hash);
    });
}

fn search(w: &mut Workload, config: TargetFrontendConfig) {
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let (text, n) = (args[0], args[1]);
        let needle = f.add(text, 3840);
        let size = f.load(I64, text, 4088);
        let head = f.block(&[I64, I64]);
        let start = f.block(&[]);
        let inner = f.block(&[I64]);
        let compare = f.block(&[]);
        let same = f.block(&[]);
        let stop = f.block(&[]);
        let found = f.block(&[]);
        let next = f.block(&[I64]);
        let done = f.block(&[]);
        let zero = f.int(0);
        f.jump(head, &[zero, zero]);
        let state = f.enter(head);
        let (i, sum) = (state[0], state[1]);
        let end = f.b.ins().iadd(i, size);
        let test = f.b.ins().icmp(IntCC::SignedLessThanOrEqual, end, n);
        f.branch(test, start, &[], done, &[]);
        f.enter(start);
        let zero = f.int(0);
        f.jump(inner, &[zero]);
        let j = f.enter(inner)[0];
        let test = f.b.ins().icmp(IntCC::SignedLessThan, j, size);
        f.branch(test, compare, &[], stop, &[]);
        f.enter(compare);
        let p = f.b.ins().iadd(text, i);
        let p = f.b.ins().iadd(p, j);
        let have = f.byte(p, 0);
        let p = f.b.ins().iadd(needle, j);
        let want = f.byte(p, 0);
        let test = f.b.ins().icmp(IntCC::Equal, have, want);
        f.branch(test, same, &[], stop, &[]);
        f.enter(same);
        let after = f.add(j, 1);
        f.jump(inner, &[after]);
        f.enter(stop);
        let test = f.b.ins().icmp(IntCC::Equal, j, size);
        f.branch(test, found, &[], next, &[sum]);
        f.enter(found);
        let mixed = f.mixed(sum, i);
        f.jump(next, &[mixed]);
        let result = f.enter(next)[0];
        let after = f.add(i, 1);
        f.jump(head, &[after, result]);
        f.enter(done);
        f.give(&[sum]);
    });
}

fn many(w: &mut Workload, config: TargetFrontendConfig, size: i64) {
    w.define("combine", &[I64, I64], &[I64], config, |f, args| {
        let sum = f.b.ins().iadd(args[0], args[1]);
        f.give(&[sum]);
    });
    for seed in 0..size {
        w.define(&format!("function{seed}"), &[I64, I64], &[I64], config, |f, args| {
            let (mut x, mut y) = (args[0], args[1]);
            for i in 0..8 + seed % 5 {
                let test = f.b.ins().icmp(IntCC::UnsignedLessThan, x, y);
                let arms = [f.block(&[I64, I64]), f.block(&[I64, I64])];
                let join = f.block(&[I64, I64]);
                f.branch(test, arms[0], &[x, y], arms[1], &[y, x]);
                for (k, arm) in arms.into_iter().enumerate() {
                    let p = f.enter(arm);
                    let product = f.mul(p[0], seed + i + 3);
                    let next = if k == 0 {
                        f.b.ins().bxor(product, p[1])
                    } else {
                        f.b.ins().iadd(product, p[1])
                    };
                    f.jump(join, &[next, p[1]]);
                }
                let p = f.enter(join);
                (x, y) = (p[0], p[1]);
            }
            let sum = f.call("combine", &[x, y])[0];
            let result = f.b.ins().iadd(sum, y);
            f.give(&[result]);
        });
    }
    w.define("run", &[I64, I64], &[I64], config, |f, args| {
        let x = f.load(I64, args[0], 0);
        let y = f.load(I64, args[0], 8);
        let end = f.down(args[1], &[x], &[I64], |f, _, s| {
            (0..8).fold(s.to_vec(), |x, k| f.call(&format!("function{}", k * size / 8), &[x[0], y]))
        });
        f.give(&end);
    });
}
