// jit.cpp - JIT 翻译层、帮助函数与引擎
#include "jit.h"
#include "vm.h"
#include <sys/mman.h>
#include <cstring>

namespace lax {

// JIT 内调用的错误状态
static thread_local std::string g_jitError;

extern "C" int lax_jit_binary(VM* vm, int op, Value* a, Value* b, Value* out) {
    try {
        binaryOpValues(op, *a, *b, *out, *vm);
        return 0;
    } catch (XError& e) {
        g_jitError = e.what();
        (void)vm;
        return 1;
    }
}

extern "C" int lax_jit_compare(VM* vm, int op, Value* a, Value* b, Value* out) {
    try {
        compareOpValues(op, *a, *b, *out, *vm);
        return 0;
    } catch (XError& e) {
        g_jitError = e.what();
        (void)vm;
        return 1;
    }
}

extern "C" int lax_jit_truthy(VM*, Value* v) { return v->isTrue() ? 1 : 0; }

extern "C" int lax_jit_unary(VM* vm, int op, Value* a, Value* out) {
    try {
        if (op == OP_UNARY_NOT) {
            *out = Value(!a->isTrue());
            return 0;
        }
        if (op == OP_UNARY_POS) {
            if (a->isNum()) { *out = *a; return 0; }
            throw RuntimeError(strfmt("不支持一元 +: ", typeNameOf(*a)));
        }
        if (a->isInt()) { *out = Value(-a->u.i); return 0; }
        if (a->isFloat()) { *out = Value(-a->u.d); return 0; }
        throw RuntimeError(strfmt("不支持一元 -: ", typeNameOf(*a)));
    } catch (XError& e) {
        g_jitError = e.what();
        (void)vm;
        return 1;
    }
}

extern "C" void lax_jit_release(Obj* o) {
    if (o) o->decref();
}

extern "C" const char* jitLastError() { return g_jitError.c_str(); }

// ---------------------------------------------------------------- 支持的指令子集
bool jitSupports(const IRFunc& fn) {
    const auto& code = fn.code;
    size_t ip = 0;
    while (ip < code.size()) {
        DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
        if (d.op == OP__COUNT) return false;
        switch (d.op) {
            case OP_PUSH_CONST: {
                if (d.u32a == UINT32_MAX) return false;
                // 只支持标量常量
                // （常量类型在 IRProgram 中，这里通过 fn 无法访问 → 由编译时检查）
                break;
            }
            case OP_LOAD_LOCAL:
            case OP_POP: case OP_DUP:
            case OP_BINARY_ADD: case OP_BINARY_SUB: case OP_BINARY_MUL:
            case OP_BINARY_DIV: case OP_BINARY_MOD: case OP_BINARY_FLOORDIV:
            case OP_BINARY_LSHIFT: case OP_BINARY_RSHIFT:
            case OP_BINARY_BAND: case OP_BINARY_BOR: case OP_BINARY_BXOR:
            case OP_BINARY_POW:
            case OP_COMPARE_EQ: case OP_COMPARE_NE:
            case OP_COMPARE_LT: case OP_COMPARE_LE:
            case OP_COMPARE_GT: case OP_COMPARE_GE:
            case OP_UNARY_NEG: case OP_UNARY_POS: case OP_UNARY_NOT:
            case OP_STORE_LOCAL:
#if !defined(__x86_64__)
                return false;   // 非 x86-64：暂不 JIT 含局部变量存储的函数（正确性优先）
#endif
                break;
            case OP_JUMP: case OP_JUMP_IF_FALSE: case OP_JUMP_IF_TRUE:
            case OP_RETURN:
                break;
            default:
                return false;
        }
        ip += d.length;
    }
    return true;
}

// ---------------------------------------------------------------- 栈深计算
static int computeMaxStack(const IRFunc& fn) {
    const auto& code = fn.code;
    int depth = 0, maxDepth = 0;
    auto bump = [&](int d) {
        depth += d;
        if (depth > maxDepth) maxDepth = depth;
        if (depth < 0) depth = 0;
    };
    size_t ip = 0;
    while (ip < code.size()) {
        DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
        if (d.op == OP__COUNT) break;
        switch (d.op) {
            case OP_PUSH_CONST: bump(1); break;
            case OP_LOAD_LOCAL: bump(1); break;
            case OP_STORE_LOCAL: bump(-1); break;
            case OP_POP: bump(-1); break;
            case OP_DUP: bump(1); break;
            case OP_BINARY_ADD: case OP_BINARY_SUB: case OP_BINARY_MUL:
            case OP_BINARY_DIV: case OP_BINARY_MOD: case OP_BINARY_FLOORDIV:
            case OP_BINARY_LSHIFT: case OP_BINARY_RSHIFT:
            case OP_BINARY_BAND: case OP_BINARY_BOR: case OP_BINARY_BXOR:
            case OP_BINARY_POW:
            case OP_COMPARE_EQ: case OP_COMPARE_NE:
            case OP_COMPARE_LT: case OP_COMPARE_LE:
            case OP_COMPARE_GT: case OP_COMPARE_GE:
                bump(-1); break;
            case OP_UNARY_NEG: case OP_UNARY_POS: case OP_UNARY_NOT:
                break;
            case OP_JUMP_IF_FALSE: case OP_JUMP_IF_TRUE: bump(-1); break;
            case OP_RETURN: bump(-1); break;
            default: break;
        }
        ip += d.length;
    }
    return maxDepth + 4;   // 余量
}

// ---------------------------------------------------------------- 编译
JitFn JitEngine::compile(const IRFunc& fn) {
    attempted++;
    if (!jitSupports(fn)) return nullptr;
    // PUSH_CONST 需要访问常量池——这里通过 fn 无法查类型，编译时再验证：
    // （调用方传入时已保证 jitSupports；常量类型在翻译循环中检查，非标量则放弃）

    int maxStack = computeMaxStack(fn);
    Assembler* a = createAssembler();
    std::unique_ptr<Assembler> holder(a);
    a->prologue((maxStack + 1) * 16);

    // 跳转目标 → 标签
    std::unordered_map<size_t, size_t> ipLabel;   // ip → label id
    std::vector<size_t> targets;
    {
        const auto& code = fn.code;
        size_t ip = 0;
        while (ip < code.size()) {
            DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
            if (d.op == OP__COUNT) break;
            if (d.op == OP_JUMP || d.op == OP_JUMP_IF_FALSE || d.op == OP_JUMP_IF_TRUE) {
                size_t t = ip + d.length + d.i32a;
                targets.push_back(t);
            }
            ip += d.length;
        }
        for (size_t t : targets) ipLabel[t] = a->newLabel();
        ipLabel[code.size()] = a->newLabel();   // 末尾
    }

    const auto& code = fn.code;
    size_t ip = 0;
    bool ok = true;
    while (ip < code.size()) {
        auto it = ipLabel.find(ip);
        if (it != ipLabel.end()) a->bind(it->second);

        DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
        if (d.op == OP__COUNT) { ok = false; break; }

        switch (d.op) {
            case OP_PUSH_CONST: {
                // 需要常量类型——翻译层通过回调传入（见 compileWithConstants）
                ok = false;
                break;
            }
            case OP_LOAD_LOCAL: a->pushLocal(d.u16a); break;
            case OP_STORE_LOCAL: a->storeLocal(d.u16a); break;
            case OP_POP: a->pop(); break;
            case OP_DUP: a->dup(); break;

            case OP_BINARY_ADD: case OP_BINARY_SUB: case OP_BINARY_MUL:
            case OP_BINARY_DIV: case OP_BINARY_MOD: case OP_BINARY_FLOORDIV:
            case OP_BINARY_LSHIFT: case OP_BINARY_RSHIFT:
            case OP_BINARY_BAND: case OP_BINARY_BOR: case OP_BINARY_BXOR:
            case OP_BINARY_POW: {
                size_t intL = a->newLabel(), floatL = a->newLabel();
                size_t helperL = a->newLabel(), doneL = a->newLabel();
                a->binaryDispatch(d.op, intL, floatL, helperL);
                a->bind(intL); a->binaryIntOp(d.op); a->jump(doneL);
                a->bind(floatL); a->binaryFloatOp(d.op); a->jump(doneL);
                a->bind(helperL); a->binaryHelper(d.op);
                a->bind(doneL);
                break;
            }
            case OP_COMPARE_EQ: case OP_COMPARE_NE:
            case OP_COMPARE_LT: case OP_COMPARE_LE:
            case OP_COMPARE_GT: case OP_COMPARE_GE: {
                size_t intL = a->newLabel(), floatL = a->newLabel();
                size_t helperL = a->newLabel(), doneL = a->newLabel();
                a->compareDispatch(d.op, intL, floatL, helperL);
                a->bind(intL); a->compareIntOp(d.op); a->jump(doneL);
                a->bind(floatL); a->compareFloatOp(d.op); a->jump(doneL);
                a->bind(helperL); a->compareHelper(d.op);
                a->bind(doneL);
                break;
            }
            case OP_UNARY_NEG: {
                size_t intL = a->newLabel(), floatL = a->newLabel();
                size_t helperL = a->newLabel(), doneL = a->newLabel();
                a->unaryNegDispatch(intL, floatL, helperL);
                a->bind(intL); a->unaryNegIntOp(); a->jump(doneL);
                a->bind(floatL); a->unaryNegFloatOp(); a->jump(doneL);
                a->bind(helperL); a->unaryNegHelper();
                a->bind(doneL);
                break;
            }
            case OP_UNARY_POS: break;   // 一元 + 无操作（值已在栈上）
            case OP_UNARY_NOT: a->unaryNot(); break;

            case OP_JUMP: {
                auto lit = ipLabel.find(ip + d.length + d.i32a);
                if (lit == ipLabel.end()) { ok = false; break; }
                a->jump(lit->second);
                break;
            }
            case OP_JUMP_IF_FALSE: {
                auto lit = ipLabel.find(ip + d.length + d.i32a);
                if (lit == ipLabel.end()) { ok = false; break; }
                a->truthyBranch(false, lit->second);
                break;
            }
            case OP_JUMP_IF_TRUE: {
                auto lit = ipLabel.find(ip + d.length + d.i32a);
                if (lit == ipLabel.end()) { ok = false; break; }
                a->truthyBranch(true, lit->second);
                break;
            }
            case OP_RETURN:
                a->ret();
                break;
            default:
                ok = false;
                break;
        }
        if (!ok) break;
        ip += d.length;
    }
    if (!ok) return nullptr;

    // 末尾标签（隐式返回）
    {
        auto it = ipLabel.find(code.size());
        if (it != ipLabel.end()) a->bind(it->second);
    }
    a->finalize();

    void* mem = allocExec(a->code);
    if (!mem) return nullptr;
    compiledCount++;
    return (JitFn)mem;
}

// 带常量池的编译入口（PUSH_CONST 支持标量）
JitFn JitEngine::compileWithConsts(const IRFunc& fn, const std::vector<IRConst>& consts) {
    attempted++;
    if (!jitSupports(fn)) return nullptr;
    // 验证常量均为标量
    {
        const auto& code = fn.code;
        size_t ip = 0;
        while (ip < code.size()) {
            DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
            if (d.op == OP__COUNT) return nullptr;
            if (d.op == OP_PUSH_CONST) {
                if (d.u32a >= consts.size()) return nullptr;
                const auto& c = consts[d.u32a];
                if (c.type == KC_STR || c.type == KC_NONE) {
                    // None 常量也允许（标量）；字符串放弃
                    if (c.type == KC_STR) return nullptr;
                }
            }
            ip += d.length;
        }
    }

    int maxStack = computeMaxStack(fn);
    Assembler* a = createAssembler();
    std::unique_ptr<Assembler> holder(a);
    a->prologue((maxStack + 1) * 16);

    std::unordered_map<size_t, size_t> ipLabel;
    {
        const auto& code = fn.code;
        size_t ip = 0;
        std::vector<size_t> targets;
        while (ip < code.size()) {
            DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
            if (d.op == OP__COUNT) break;
            if (d.op == OP_JUMP || d.op == OP_JUMP_IF_FALSE || d.op == OP_JUMP_IF_TRUE)
                targets.push_back(ip + d.length + d.i32a);
            ip += d.length;
        }
        for (size_t t : targets) ipLabel[t] = a->newLabel();
        ipLabel[code.size()] = a->newLabel();
    }

    const auto& code = fn.code;
    size_t ip = 0;
    bool ok = true;
    while (ip < code.size()) {
        auto it = ipLabel.find(ip);
        if (it != ipLabel.end()) a->bind(it->second);

        DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
        if (d.op == OP__COUNT) { ok = false; break; }

        switch (d.op) {
            case OP_PUSH_CONST: {
                const auto& c = consts[d.u32a];
                if (c.type == KC_INT) a->pushConstInt(c.i);
                else if (c.type == KC_FLOAT) a->pushConstFloat(c.d);
                else if (c.type == KC_BOOL) a->pushConstInt(c.b ? 1 : 0);
                else if (c.type == KC_NONE) a->pushConstNone();   // 真正的 None（tag=NONE）
                else { ok = false; }
                break;
            }
            case OP_LOAD_LOCAL: a->pushLocal(d.u16a); break;
            case OP_STORE_LOCAL: a->storeLocal(d.u16a); break;
            case OP_POP: a->pop(); break;
            case OP_DUP: a->dup(); break;
            case OP_BINARY_ADD: case OP_BINARY_SUB: case OP_BINARY_MUL:
            case OP_BINARY_DIV: case OP_BINARY_MOD: case OP_BINARY_FLOORDIV:
            case OP_BINARY_LSHIFT: case OP_BINARY_RSHIFT:
            case OP_BINARY_BAND: case OP_BINARY_BOR: case OP_BINARY_BXOR:
            case OP_BINARY_POW: {
                size_t intL = a->newLabel(), floatL = a->newLabel();
                size_t helperL = a->newLabel(), doneL = a->newLabel();
                a->binaryDispatch(d.op, intL, floatL, helperL);
                a->bind(intL); a->binaryIntOp(d.op); a->jump(doneL);
                a->bind(floatL); a->binaryFloatOp(d.op); a->jump(doneL);
                a->bind(helperL); a->binaryHelper(d.op);
                a->bind(doneL);
                break;
            }
            case OP_COMPARE_EQ: case OP_COMPARE_NE:
            case OP_COMPARE_LT: case OP_COMPARE_LE:
            case OP_COMPARE_GT: case OP_COMPARE_GE: {
                size_t intL = a->newLabel(), floatL = a->newLabel();
                size_t helperL = a->newLabel(), doneL = a->newLabel();
                a->compareDispatch(d.op, intL, floatL, helperL);
                a->bind(intL); a->compareIntOp(d.op); a->jump(doneL);
                a->bind(floatL); a->compareFloatOp(d.op); a->jump(doneL);
                a->bind(helperL); a->compareHelper(d.op);
                a->bind(doneL);
                break;
            }
            case OP_UNARY_NEG: {
                size_t intL = a->newLabel(), floatL = a->newLabel();
                size_t helperL = a->newLabel(), doneL = a->newLabel();
                a->unaryNegDispatch(intL, floatL, helperL);
                a->bind(intL); a->unaryNegIntOp(); a->jump(doneL);
                a->bind(floatL); a->unaryNegFloatOp(); a->jump(doneL);
                a->bind(helperL); a->unaryNegHelper();
                a->bind(doneL);
                break;
            }
            case OP_UNARY_POS: break;
            case OP_UNARY_NOT: a->unaryNot(); break;
            case OP_JUMP: {
                auto lit = ipLabel.find(ip + d.length + d.i32a);
                if (lit == ipLabel.end()) { ok = false; break; }
                a->jump(lit->second);
                break;
            }
            case OP_JUMP_IF_FALSE: {
                auto lit = ipLabel.find(ip + d.length + d.i32a);
                if (lit == ipLabel.end()) { ok = false; break; }
                a->truthyBranch(false, lit->second);
                break;
            }
            case OP_JUMP_IF_TRUE: {
                auto lit = ipLabel.find(ip + d.length + d.i32a);
                if (lit == ipLabel.end()) { ok = false; break; }
                a->truthyBranch(true, lit->second);
                break;
            }
            case OP_RETURN: a->ret(); break;
            default: ok = false; break;
        }
        if (!ok) break;
        ip += d.length;
    }
    if (!ok) return nullptr;

    {
        auto it = ipLabel.find(code.size());
        if (it != ipLabel.end()) a->bind(it->second);
    }
    a->finalize();

    void* mem = allocExec(a->code);
    if (!mem) return nullptr;
    compiledCount++;
    if (getenv("LAX_JIT_DUMP")) {
        FILE* f = fopen("/tmp/jit_dump.bin", "wb");
        if (f) { fwrite(a->code.data(), 1, a->code.size(), f); fclose(f); }
    }
    return (JitFn)mem;
}

// ---------------------------------------------------------------- 引擎
JitFn JitEngine::lookup(const IRFunc* fn) {
    std::lock_guard<std::mutex> lk(mu);
    auto it = cache.find(fn);
    return it != cache.end() ? it->second : nullptr;
}

void JitEngine::recordCall(const IRFunc* fn) {
    // 先在锁内判断是否已缓存/已禁用并递增计数；编译放在锁外，
    // 避免长时间持锁阻塞其他线程（编译本身不访问引擎的可变状态）。
    {
        std::lock_guard<std::mutex> lk(mu);
        if (!enabled || cache.count(fn) || disabled.count(fn)) return;
        uint32_t& c = counts[fn];
        if (++c < THRESHOLD) return;
    }
    // 达到阈值：编译（consts 由 VM 在执行前设置，运行期不变）
    const std::vector<IRConst>* cp = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu);
        cp = consts;
    }
    if (!cp) return;
    JitFn f = compileWithConsts(*fn, *cp);
    std::lock_guard<std::mutex> lk(mu);
    if (f) cache[fn] = f;
    else {
        counts[fn] = 0;
        disabled.insert(fn);
    }
}

void* JitEngine::allocExec(const std::vector<uint8_t>& codeBuf) {
    size_t pageSize = 4096;
    size_t size = (codeBuf.size() + pageSize - 1) & ~(pageSize - 1);
    if (size == 0) size = pageSize;
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    memcpy(p, codeBuf.data(), codeBuf.size());
    __builtin___clear_cache((char*)p, (char*)p + codeBuf.size());
    std::lock_guard<std::mutex> lk(mu);
    regions.push_back(p);
    return p;
}

JitEngine::~JitEngine() {
    std::lock_guard<std::mutex> lk(mu);
    for (auto* p : regions) munmap(p, 4096);
}

} // namespace lax
