// A small layer over cranelift-frontend for writing the workloads.
use cranelift_codegen::ir::condcodes::IntCC;
use cranelift_codegen::ir::immediates::Offset32;
use cranelift_codegen::ir::types::{I64, I8};
use cranelift_codegen::ir::{
    AbiParam, Block, BlockArg, ExtFuncData, ExternalName, Function, InstBuilder, MemFlagsData, Signature, Type,
    UserExternalName, UserFuncName, Value,
};
use cranelift_codegen::isa::{CallConv, TargetFrontendConfig};
use cranelift_frontend::{FunctionBuilder, FunctionBuilderContext};

pub struct Definition {
    pub name: String,
    pub body: Function,
}

#[derive(Default)]
pub struct Workload {
    pub functions: Vec<Definition>,
}

pub struct Body<'a> {
    pub b: FunctionBuilder<'a>,
    name: &'a str,
    earlier: &'a [Definition],
}

fn signature(params: &[Type], results: &[Type]) -> Signature {
    let mut s = Signature::new(CallConv::SystemV);
    s.params.extend(params.iter().map(|t| AbiParam::new(*t)));
    s.returns.extend(results.iter().map(|t| AbiParam::new(*t)));
    s
}

impl Workload {
    /// Define a function. It can call itself and functions defined before it.
    pub fn define(
        &mut self,
        name: &str,
        params: &[Type],
        results: &[Type],
        config: TargetFrontendConfig,
        write: impl FnOnce(&mut Body, &[Value]),
    ) {
        let id = UserFuncName::user(0, self.functions.len() as u32);
        let mut body = Function::with_name_signature(id, signature(params, results));
        let mut context = FunctionBuilderContext::new();
        let mut f = Body { b: FunctionBuilder::new(&mut body, &mut context), name, earlier: &self.functions };
        let entry = f.b.create_block();
        f.b.append_block_params_for_function_params(entry);
        f.b.switch_to_block(entry);
        let args = f.b.block_params(entry).to_vec();
        write(&mut f, &args);
        f.b.seal_all_blocks();
        f.b.finalize(config);
        self.functions.push(Definition { name: name.into(), body });
    }
}

impl Body<'_> {
    pub fn int(&mut self, n: i64) -> Value {
        self.b.ins().iconst(I64, n)
    }

    pub fn load(&mut self, t: Type, p: Value, offset: i32) -> Value {
        self.b.ins().load(t, MemFlagsData::new(), p, Offset32::new(offset))
    }

    pub fn store(&mut self, value: Value, p: Value) {
        self.b.ins().store(MemFlagsData::new(), value, p, 0);
    }

    pub fn byte(&mut self, p: Value, offset: i32) -> Value {
        let value = self.load(I8, p, offset);
        self.b.ins().uextend(I64, value)
    }

    pub fn add(&mut self, x: Value, n: i64) -> Value {
        self.b.ins().iadd_imm_s(x, n)
    }

    pub fn mul(&mut self, x: Value, n: i64) -> Value {
        self.b.ins().imul_imm_s(x, n)
    }

    /// The address of an I64 or F64 element.
    pub fn element(&mut self, base: Value, index: Value) -> Value {
        let offset = self.mul(index, 8);
        self.b.ins().iadd(base, offset)
    }

    pub fn word(&mut self, base: Value, index: Value) -> Value {
        let p = self.element(base, index);
        self.load(I64, p, 0)
    }

    pub fn mixed(&mut self, sum: Value, value: Value) -> Value {
        let scaled = self.mul(sum, 31);
        self.b.ins().iadd(scaled, value)
    }

    pub fn block(&mut self, params: &[Type]) -> Block {
        let block = self.b.create_block();
        for t in params {
            self.b.append_block_param(block, *t);
        }
        block
    }

    /// Continue in `block` and return its parameters.
    pub fn enter(&mut self, block: Block) -> Vec<Value> {
        self.b.switch_to_block(block);
        self.b.block_params(block).to_vec()
    }

    pub fn jump(&mut self, to: Block, args: &[Value]) {
        self.b.ins().jump(to, &block_args(args));
    }

    pub fn branch(&mut self, test: Value, yes: Block, a: &[Value], no: Block, b: &[Value]) {
        self.b.ins().brif(test, yes, &block_args(a), no, &block_args(b));
    }

    pub fn give(&mut self, values: &[Value]) {
        self.b.ins().return_(values);
    }

    pub fn call(&mut self, name: &str, args: &[Value]) -> Vec<Value> {
        let (index, signature) = if name == self.name {
            (self.earlier.len(), self.b.func.signature.clone())
        } else {
            let index = self.earlier.iter().position(|d| d.name == name).expect("call an earlier function");
            (index, self.earlier[index].body.signature.clone())
        };
        let signature = self.b.import_signature(signature);
        let id = UserExternalName { namespace: 0, index: index as u32 };
        let id = self.b.func.declare_imported_user_function(id);
        let callee = self.b.import_function(ExtFuncData {
            name: ExternalName::user(id),
            signature,
            colocated: true,
            patchable: false,
        });
        let call = self.b.ins().call(callee, args);
        self.b.inst_results(call).to_vec()
    }

    /// Count `n` down to zero. The body maps the old state to the new one.
    pub fn down(
        &mut self,
        n: Value,
        start: &[Value],
        types: &[Type],
        write: impl FnOnce(&mut Self, Value, &[Value]) -> Vec<Value>,
    ) -> Vec<Value> {
        let head = self.block(&[&[I64], types].concat());
        let body = self.block(&[]);
        let end = self.block(&[]);
        self.jump(head, &[&[n], start].concat());
        let state = self.enter(head);
        let more = self.b.ins().icmp_imm_s(IntCC::SignedGreaterThan, state[0], 0);
        self.branch(more, body, &[], end, &[]);
        self.enter(body);
        let next = write(self, state[0], &state[1..]);
        let left = self.add(state[0], -1);
        self.jump(head, &[&[left], &next[..]].concat());
        self.enter(end);
        state[1..].to_vec()
    }

    /// Count up from zero to `n`, like `down`.
    pub fn up(
        &mut self,
        n: Value,
        start: &[Value],
        types: &[Type],
        write: impl FnOnce(&mut Self, Value, &[Value]) -> Vec<Value>,
    ) -> Vec<Value> {
        let head = self.block(&[&[I64], types].concat());
        let body = self.block(&[]);
        let end = self.block(&[]);
        let zero = self.int(0);
        self.jump(head, &[&[zero], start].concat());
        let state = self.enter(head);
        let more = self.b.ins().icmp(IntCC::SignedLessThan, state[0], n);
        self.branch(more, body, &[], end, &[]);
        self.enter(body);
        let next = write(self, state[0], &state[1..]);
        let i = self.add(state[0], 1);
        self.jump(head, &[&[i], &next[..]].concat());
        self.enter(end);
        state[1..].to_vec()
    }
}

fn block_args(values: &[Value]) -> Vec<BlockArg> {
    values.iter().map(|v| (*v).into()).collect()
}
