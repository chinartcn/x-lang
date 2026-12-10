// jit.cpp - JIT 翻译层、帮助函数与引擎
#include "jit.h"
#include "vm.h"
#include <cstring>

namespace lax {

// JIT 内调用的错误状态
static thread_local std::string g_jitError;
// 助手内部捕获到的 x-lang 异常（跨 JIT 帧无法用 C++ 展开直接传递）
static thread_local Value g_jitRaised;
// 各助手的异常出口统一走这里：x-lang 异常暂存，其它错误记入 g_jitError
static void jitCatchRaised(const RaisedException& e) {
    g_jitRaised = e.exc;
    g_jitError = e.text;
}


// ---------------------------------------------------------------------------
// 帮助函数
//
// 约定（与 jit_sljit.cpp 的调用序列严格对应）：
//   · 参数里的 Value* 指向值栈上的槽（16 字节：tag + payload）
//   · 助手负责"消费"这些槽：释放对象引用、清空槽、把结果写回指定槽
//   · 助手最多 4 个参数（SLJIT 的硬限制）
// ---------------------------------------------------------------------------

// 二元运算：结果写入 *a；*a/*b 的旧引用被释放，*b 被清空
extern "C" int lax_jit_binary(VM* vm, int op, Value* a, Value* b) {
    try {
        Value out;
        binaryOpValues(op, *a, *b, out, *vm);
        *a = Value();      // 释放 a 的旧引用（Value::operator= 会 decref）
        *b = Value();      // 释放 b 的旧引用
        *a = std::move(out);
        return 0;
    } catch (RaisedException& e) {
        jitCatchRaised(e);
        (void)vm;
        return 1;
    } catch (XError& e) {
        g_jitError = e.what();
        (void)vm;
        return 1;
    }
}

// 比较：结果写入 *a
extern "C" int lax_jit_compare(VM* vm, int op, Value* a, Value* b) {
    try {
        Value out;
        compareOpValues(op, *a, *b, out, *vm);
        *a = Value();
        *b = Value();
        *a = std::move(out);
        return 0;
    } catch (RaisedException& e) {
        jitCatchRaised(e);
        (void)vm;
        return 1;
    } catch (XError& e) {
        g_jitError = e.what();
        (void)vm;
        return 1;
    }
}

// 一元运算：结果写入 *a（栈顶槽）
extern "C" int lax_jit_unary(VM* vm, int op, Value* a) {
    try {
        Value out;
        if (op == OP_UNARY_NOT) {
            out = Value(!a->isTrue());
        } else if (op == OP_UNARY_POS) {
            if (a->isNum()) out = *a;
            else throw RuntimeError(strfmt("不支持一元 +: ", typeNameOf(*a)));
        } else if (op == OP_UNARY_NEG) {
            if (a->isInt()) out = Value(-a->u.i);
            else if (a->isFloat()) out = Value(-a->u.d);
            else throw RuntimeError(strfmt("不支持一元 -: ", typeNameOf(*a)));
        } else {
            throw RuntimeError(strfmt("不支持的一元运算: ", op));
        }
        *a = Value();      // 释放旧引用
        *a = std::move(out);
        return 0;
    } catch (RaisedException& e) {
        jitCatchRaised(e);
        (void)vm;
        return 1;
    } catch (XError& e) {
        g_jitError = e.what();
        (void)vm;
        return 1;
    }
}

// 真值判断（不改变槽）
extern "C" int lax_jit_truthy(VM*, Value* v) { return v->isTrue() ? 1 : 0; }

// 真值判断并消费该槽：释放对象引用并清空槽
extern "C" int lax_jit_truthy_pop(VM*, Value* v) {
    int r = v->isTrue() ? 1 : 0;
    if (v->tag == TAG_OBJ) v->u.obj->decref();
    v->tag = TAG_NONE;
    v->u.i = 0;
    return r;
}

// 引用计数（原子；JIT 不内联非原子的增减）
extern "C" void lax_jit_incref(Obj* o) { if (o) o->incref(); }
extern "C" void lax_jit_release(Obj* o) { if (o) o->decref(); }

// 函数调用：语义完全对齐解释器的 OP_CALL / OP_CALL_METHOD / OP_CALL_EXPAND。
//   spBytes : 当前值栈高度（字节），即 JIT 的 R_SP
//   packed  : (ipOff << 8) | opcode
// 返回新的栈高度（字节）；出错返回 -1。
//
// 关键：不改动 frame->stack 的 size()（只就地搬运/赋值）。
// JIT 把 stack.data() 缓存在 saved 寄存器里，一次 realloc 就会让指针失效；
// 容量由 VM 在进入 JIT 前一次性 resize 到上界，足够本次与后续调用使用。
extern "C" int64_t lax_jit_call(VM* vm, Frame* frame, int64_t spBytes, int64_t packed) {
    const uint8_t op = (uint8_t)(packed & 0xFF);
    const uint32_t ipOff = (uint32_t)((uint64_t)packed >> 8);
    try {
        // 直接从字节码取操作数：调用是极热的路径，decodeInsn 会构造
        // DecodedInsn（含 std::vector）→ 每次调用一次堆分配，实测显著拖慢。
        const IRFunc& fn = *frame->fn;
        const uint8_t* code = fn.code.data();
        const uint16_t npos = (uint16_t)(code[ipOff + 1] | (code[ipOff + 2] << 8));
        const uint16_t nkw  = (uint16_t)(code[ipOff + 3] | (code[ipOff + 4] << 8));
        const size_t n = (size_t)(spBytes / 16);
        const size_t extra = (op == OP_CALL_METHOD) ? 2 : ((op == OP_CALL_EXPAND) ? 2 : 1);
        const size_t need = (size_t)npos + nkw + extra;
        if (n < need) { g_jitError = "内部错误：栈下溢"; return -1; }

        auto& st = frame->stack;
        if (st.size() < n) { g_jitError = "内部错误：值栈未预分配"; return -1; }

        const size_t funcIdx = n - need;
        Value callable = std::move(st[funcIdx]);
        Value selfMarker;
        if (op == OP_CALL_METHOD) selfMarker = std::move(st[funcIdx + 1]);
        const size_t posBase = funcIdx + ((op == OP_CALL_METHOD) ? 2 : 1);

        CallArgs args;
        for (uint16_t i = 0; i < npos; i++) args.pos.push_back(std::move(st[posBase + i]));
        if (op == OP_CALL_EXPAND) {
            Value iterable = std::move(st[posBase + npos]);
            Value it = makeIterator(*vm, iterable);
            Value item;
            bool has = false;
            while (iterNext(*vm, it, item, has)) args.pos.push_back(item);
        }
        if (nkw) {
            const size_t kwOff = (size_t)ipOff + 5;
            for (uint16_t i = 0; i < nkw; i++) {
                const uint8_t* q = code + kwOff + (size_t)i * 4;
                uint32_t ni = (uint32_t)q[0] | ((uint32_t)q[1] << 8) |
                              ((uint32_t)q[2] << 16) | ((uint32_t)q[3] << 24);
                args.kw.emplace_back(vm->names()[ni], std::move(st[n - nkw + i]));
            }
        }
        if (op == OP_CALL_METHOD && !selfMarker.isNone())
            args.pos.insert(args.pos.begin(), selfMarker);

        Value result = vm->callValue(callable, args);
        st[funcIdx] = std::move(result);      // 结果落在原 callable 的位置
        return (int64_t)((funcIdx + 1) * 16);
    } catch (RaisedException& e) {
        jitCatchRaised(e);
        return -1;
    } catch (XError& e) {
        g_jitError = e.what();
        return -1;
    }
}

// 全局变量读写：LOAD_GLOBAL / STORE_GLOBAL。
// 结果就地写入 frame->stack[sp]（容量由 VM 预分配），不改变 vector 的 size()。
extern "C" int64_t lax_jit_load_global(VM* vm, Frame* frame, int64_t spBytes, int64_t nameIdx) {
    try {
        const size_t n = (size_t)(spBytes / 16);
        auto& st = frame->stack;
        if (st.size() <= n) { g_jitError = "内部错误：值栈未预分配"; return -1; }
        const std::string& name = vm->names()[(size_t)nameIdx];
        Value out;
        if (frame->module && frame->module->getGlobal(name, out)) {
            st[n] = std::move(out);
            return (int64_t)((n + 1) * 16);
        }
        if (vm->findBuiltin(name, out)) {
            st[n] = std::move(out);
            return (int64_t)((n + 1) * 16);
        }
        g_jitError = strfmt("NameError: 名 '", name, "' 未定义");
        return -1;
    } catch (RaisedException& e) {
        jitCatchRaised(e);
        return -1;
    } catch (XError& e) {
        g_jitError = e.what();
        return -1;
    }
}

extern "C" int64_t lax_jit_store_global(VM* vm, Frame* frame, int64_t spBytes, int64_t nameIdx) {
    try {
        const size_t n = (size_t)(spBytes / 16);
        if (n == 0) { g_jitError = "内部错误：栈下溢"; return -1; }
        auto& st = frame->stack;
        if (st.size() < n) { g_jitError = "内部错误：值栈未预分配"; return -1; }
        if (!frame->module) { g_jitError = "内部错误：无模块上下文"; return -1; }
        Value v = std::move(st[n - 1]);
        st[n - 1] = Value();                 // 所有权已转移，清空槽
        frame->module->setGlobal(vm->names()[(size_t)nameIdx], v);
        return (int64_t)((n - 1) * 16);
    } catch (RaisedException& e) {
        jitCatchRaised(e);
        return -1;
    } catch (XError& e) {
        g_jitError = e.what();
        return -1;
    }
}

extern "C" const char* jitLastError() { return g_jitError.c_str(); }

bool jitHasRaised() { return !g_jitRaised.isNone(); }
void jitTakeRaised(Value* out) {
    *out = std::move(g_jitRaised);
    g_jitRaised = Value();
}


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
                break;
            }
            case OP_LOAD_LOCAL:
            case OP_LOAD_GLOBAL: case OP_STORE_GLOBAL:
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
                break;
            // 函数调用。CALL_EXPAND 会按可迭代对象展开参数，实际个数运行期
            // 才确定，栈上界无法静态计算 → 不进入 JIT（留给解释器）。
            // 32 位目标：JIT 调用助手与嵌套帧的交互在 32 位 ABI 下尚未验证可靠，
            // 保守起见含调用的函数全部交给解释器（纯算术/循环函数仍可 JIT 加速）。
            case OP_CALL: case OP_CALL_METHOD: case OP_CALL_EXPAND:
                if (sizeof(void*) < 8) return false;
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

// 函数体内是否含有"向后跳转"（即循环）。
//
// 为什么需要这个判断：
// 热点阈值只统计**调用次数**，于是 `main` 里只调用一次、但内部跑五百万次
// 循环的函数永远不会被编译 —— 而这恰恰是最该 JIT 的形状。
// 含循环的函数在首次调用时就编译（编译一次约几十微秒，远小于循环收益）。
static bool hasLoop(const IRFunc& fn) {
    const auto& code = fn.code;
    size_t ip = 0;
    while (ip < code.size()) {
        DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
        if (d.op == OP__COUNT) break;
        if (d.op == OP_JUMP || d.op == OP_JUMP_IF_FALSE || d.op == OP_JUMP_IF_TRUE) {
            // 目标偏移 <= 当前偏移 → 向后跳（循环）
            int64_t target = (int64_t)ip + (int64_t)d.length + (int64_t)d.i32a;
            if (target <= (int64_t)ip) return true;
        }
        ip += d.length;
    }
    return false;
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
            case OP_LOAD_GLOBAL: bump(1); break;
            case OP_STORE_GLOBAL: bump(-1); break;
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
            case OP_CALL: case OP_CALL_METHOD: {
                size_t extra = (d.op == OP_CALL_METHOD) ? 2 : 1;
                bump(-(int)((size_t)d.u16a + (size_t)d.u16b + extra - 1));
                break;
            }
            case OP_JUMP_IF_FALSE: case OP_JUMP_IF_TRUE: bump(-1); break;
            case OP_RETURN: bump(-1); break;
            default: break;
        }
        ip += d.length;
    }
    return maxDepth + 4;   // 余量
}

// ---------------------------------------------------------------- 编译
namespace {

// 把 IR 函数翻译成机器码。返回可执行代码指针（失败 nullptr）。
// 返回的指针由调用方（JitEngine）登记并最终释放。
JitFn translate(const IRFunc& fn, const std::vector<IRConst>* consts, size_t* stackNeed) {
    if (!jitSupports(fn)) return nullptr;
    if (consts) {
        // 验证常量均为标量（字符串常量交给解释器）
        const auto& code = fn.code;
        size_t ip = 0;
        while (ip < code.size()) {
            DecodedInsn d = decodeInsn(code.data(), code.size(), ip);
            if (d.op == OP__COUNT) return nullptr;
            if (d.op == OP_PUSH_CONST) {
                if (d.u32a >= consts->size()) return nullptr;
                const auto& c = (*consts)[d.u32a];
                if (c.type == KC_STR) return nullptr;
            }
            ip += d.length;
        }
    }

    int maxStack = computeMaxStack(fn);
    Assembler* a = createAssembler();
    if (!a) return nullptr;          // 该目标不支持 JIT（如 32 位平台）
    std::unique_ptr<Assembler> holder(a);
    a->prologue((maxStack + 1) * 16);

    // 跳转目标 → 标签
    std::unordered_map<size_t, size_t> ipLabel;   // ip → label id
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
                if (!consts) { ok = false; break; }
                const auto& c = (*consts)[d.u32a];
                if (c.type == KC_INT) a->pushConstInt(c.i);
                else if (c.type == KC_FLOAT) a->pushConstFloat(c.d);
                else if (c.type == KC_BOOL) a->pushConstBool(c.b);
                else if (c.type == KC_NONE) a->pushConstNone();
                else ok = false;
                break;
            }
            case OP_LOAD_LOCAL: a->pushLocal(d.u16a); break;
            case OP_LOAD_GLOBAL: case OP_STORE_GLOBAL: {
                size_t errL = a->newLabel(), doneL = a->newLabel();
                a->setIp((uint32_t)(ip + 1));
                if (d.op == OP_LOAD_GLOBAL) a->loadGlobal(d.u32a, errL);
                else                        a->storeGlobal(d.u32a, errL);
                a->jump(doneL);
                a->bind(errL); a->errorExit();
                a->bind(doneL);
                break;
            }
            case OP_STORE_LOCAL: a->storeLocal(d.u16a); break;
            case OP_POP: a->pop(); break;
            case OP_DUP: a->dup(); break;

            case OP_BINARY_ADD: case OP_BINARY_SUB: case OP_BINARY_MUL:
            case OP_BINARY_DIV: case OP_BINARY_MOD: case OP_BINARY_FLOORDIV:
            case OP_BINARY_LSHIFT: case OP_BINARY_RSHIFT:
            case OP_BINARY_BAND: case OP_BINARY_BOR: case OP_BINARY_BXOR:
            case OP_BINARY_POW: {
                a->setIp((uint32_t)(ip + 1));
                if (a->supportsNative64()) {
                    size_t intL = a->newLabel(), floatL = a->newLabel();
                    size_t helperL = a->newLabel(), doneL = a->newLabel();
                    a->binaryDispatch(d.op, intL, floatL, helperL);
                    a->bind(intL); a->binaryIntOp(d.op, helperL); a->jump(doneL);
                    a->bind(floatL); a->binaryFloatOp(d.op, helperL); a->jump(doneL);
                    a->bind(helperL); a->binaryHelper(d.op);
                    a->bind(doneL);
                } else {
                    // 32 位：寄存器无法承载 int64/double，直接走 C 助手
                    a->binaryHelper(d.op);
                }
                break;
            }
            case OP_COMPARE_EQ: case OP_COMPARE_NE:
            case OP_COMPARE_LT: case OP_COMPARE_LE:
            case OP_COMPARE_GT: case OP_COMPARE_GE: {
                a->setIp((uint32_t)(ip + 1));
                if (a->supportsNative64()) {
                    size_t intL = a->newLabel(), floatL = a->newLabel();
                    size_t helperL = a->newLabel(), doneL = a->newLabel();
                    a->compareDispatch(d.op, intL, floatL, helperL);
                    a->bind(intL); a->compareIntOp(d.op); a->jump(doneL);
                    a->bind(floatL); a->compareFloatOp(d.op); a->jump(doneL);
                    a->bind(helperL); a->compareHelper(d.op);
                    a->bind(doneL);
                } else {
                    a->compareHelper(d.op);
                }
                break;
            }
            case OP_UNARY_NEG: {
                a->setIp((uint32_t)(ip + 1));
                if (a->supportsNative64()) {
                    size_t intL = a->newLabel(), floatL = a->newLabel();
                    size_t helperL = a->newLabel(), doneL = a->newLabel();
                    a->unaryNegDispatch(intL, floatL, helperL);
                    a->bind(intL); a->unaryNegIntOp(); a->jump(doneL);
                    a->bind(floatL); a->unaryNegFloatOp(); a->jump(doneL);
                    a->bind(helperL); a->unaryNegHelper();
                    a->bind(doneL);
                } else {
                    a->unaryNegHelper();
                }
                break;
            }
            case OP_UNARY_POS: {
                // 解释器只在 isNum() 时通过，否则抛「不支持一元 +」。
                // 数值路径无需任何操作（值已在栈上）。
                a->setIp((uint32_t)(ip + 1));
                if (a->supportsNative64()) {
                    size_t helperL = a->newLabel(), doneL = a->newLabel();
                    a->unaryPosDispatch(helperL);
                    a->jump(doneL);
                    a->bind(helperL); a->unaryPosHelper();
                    a->bind(doneL);
                } else {
                    a->unaryPosHelper();
                }
                break;
            }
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
            case OP_CALL: case OP_CALL_METHOD: {
                size_t errL = a->newLabel(), doneL = a->newLabel();
                a->setIp((uint32_t)(ip + 1));
                a->callInsn(d.op, (uint32_t)ip, errL);
                a->jump(doneL);
                a->bind(errL); a->errorExit();
                a->bind(doneL);
                break;
            }
            case OP_RETURN: a->ret(); break;
            default: ok = false; break;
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

    void* mem = a->finalize();
    if (!mem) return nullptr;
    if (stackNeed) *stackNeed = (size_t)(maxStack + 4);
    return (JitFn)mem;
}

} // namespace

JitFn JitEngine::compile(const IRFunc& fn) {
    attempted++;
    size_t need = 0;
    JitFn f = translate(fn, nullptr, &need);
    if (!f) return nullptr;
    std::lock_guard<std::mutex> lk(mu);
    regions.push_back((void*)f);
    slotCache[&fn] = need;          // 必须登记：VM 依赖 stackSlots() 来 resize frame.stack
    compiledCount++;
    return f;
}

JitFn JitEngine::compileWithConsts(const IRFunc& fn, const std::vector<IRConst>& consts) {
    attempted++;
    size_t need = 0;
    JitFn f = translate(fn, &consts, &need);
    if (!f) return nullptr;
    std::lock_guard<std::mutex> lk(mu);
    regions.push_back((void*)f);
    slotCache[&fn] = need;
    compiledCount++;
    return f;
}

// ---------------------------------------------------------------- 引擎
//
// JIT 命中的无锁快速路径。
// 每次函数调用都会问「这个 IRFunc 编译过吗」；若每次都拿引擎的互斥锁，
// 递归函数（fib 等）的调用开销会超过 JIT 省下的解释开销 —— 实测反而更慢。
// 这里用 thread_local 小表缓存最近命中的 (fn → 代码指针, 栈槽数)，
// 热路径完全不碰锁；条目只会因编译新增而不会失效（代码在引擎析构时才释放）。
namespace {
struct JitHit {
    const IRFunc* fn = nullptr;
    JitFn code = nullptr;      // nullptr + disabled=true → 已判定不可 JIT
    size_t slots = 0;
    bool disabled = false;
};
constexpr int JIT_TL_SLOTS = 16;

struct JitTlCache {
    JitHit e[JIT_TL_SLOTS];
    int n = 0;
    JitHit* find(const IRFunc* fn) {
        for (int i = 0; i < n; i++)
            if (e[i].fn == fn) return &e[i];
        return nullptr;
    }
    void insert(const IRFunc* fn, JitFn code, size_t slots, bool disabled) {
        int idx = n < JIT_TL_SLOTS ? n++ : JIT_TL_SLOTS - 1;
        // 已满：整体后移，丢弃最旧的一条
        for (int i = idx; i > 0; i--) e[i] = e[i - 1];
        e[0] = {fn, code, slots, disabled};
    }
};
thread_local JitTlCache tlJit;
} // namespace

JitFn JitEngine::lookup(const IRFunc* fn) {
    if (JitHit* h = tlJit.find(fn)) return h->code;
    std::lock_guard<std::mutex> lk(mu);
    auto it = cache.find(fn);
    if (it == cache.end()) return nullptr;
    size_t slots = 0;
    auto sit = slotCache.find(fn);
    if (sit != slotCache.end()) slots = sit->second;
    tlJit.insert(fn, it->second, slots, false);
    return it->second;
}

JitFn JitEngine::resolve(const IRFunc* fn, size_t* outSlots) {
    if (JitHit* h = tlJit.find(fn)) {
        if (outSlots) *outSlots = h->slots;
        return h->code;                  // 可能是 nullptr（已判定不可 JIT）
    }
    JitFn jf = lookup(fn);               // 内部会写 tl 缓存
    if (jf) {
        if (outSlots) *outSlots = stackSlots(fn);
        return jf;
    }
    recordCall(fn);                      // 按阈值尝试编译
    jf = lookup(fn);
    if (jf) {
        if (outSlots) *outSlots = stackSlots(fn);
        return jf;
    }
    // 仍未编译：只有在"已禁用"时才缓存负结果，否则还没到阈值，
    // 必须下次继续计数。
    {
        std::lock_guard<std::mutex> lk(mu);
        if (disabled.count(fn)) tlJit.insert(fn, nullptr, 0, true);
    }
    return nullptr;
}

bool JitEngine::isDisabled(const IRFunc* fn) {
    std::lock_guard<std::mutex> lk(mu);
    return disabled.count(fn) > 0;
}

size_t JitEngine::stackSlots(const IRFunc* fn) {
    std::lock_guard<std::mutex> lk(mu);
    auto it = slotCache.find(fn);
    return it != slotCache.end() ? it->second : 0;
}

void JitEngine::recordCall(const IRFunc* fn) {
    // 先在锁内判断是否已缓存/已禁用并递增计数；编译放在锁外，
    // 避免长时间持锁阻塞其他线程（编译本身不访问引擎的可变状态）。
    {
        std::lock_guard<std::mutex> lk(mu);
        if (!enabled || cache.count(fn) || disabled.count(fn)) return;
        uint32_t& c = counts[fn];
        // 含循环的函数首次调用即编译（见 hasLoop 注释）
        uint32_t need = hasLoop(*fn) ? 1u : threshold;
        if (++c < need) return;
    }
    // 达到阈值：编译（consts 由 VM 在执行前设置，运行期不变）
    const std::vector<IRConst>* cp = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu);
        cp = consts;
    }
    if (!cp) return;
    size_t need = 0;
    JitFn f = translate(*fn, cp, &need);
    std::lock_guard<std::mutex> lk(mu);
    if (f) {
        cache[fn] = f;
        slotCache[fn] = need;
        regions.push_back((void*)f);
        compiledCount++;
    } else {
        counts[fn] = 0;
        disabled.insert(fn);
    }
}

JitEngine::~JitEngine() {
    std::lock_guard<std::mutex> lk(mu);
    for (auto* p : regions) jitFreeCode(p);
}

} // namespace lax
