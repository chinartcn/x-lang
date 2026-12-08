// jit_backends.cpp - JIT 汇编后端：x86-64 / x86-32 / arm64 / arm32
// 所有跳转走标签机制（finalize 统一回填 rel32），避免手算偏移。
#include "jit.h"
#include <cstring>

namespace lax {

// Frame::locals 在结构中的偏移（Frame 布局与 vm.h 一致；std::vector 为 24 字节）
constexpr size_t OFF_LOCALS_START = 8;

constexpr uint64_t T_NONE = 0, T_BOOL = 1, T_INT = 2, T_FLOAT = 3, T_OBJ = 4;

// 内联支持的算术（其余走 helper）
static bool inlineArith(int op) {
    return op == OP_BINARY_ADD || op == OP_BINARY_SUB || op == OP_BINARY_MUL;
}

// ===========================================================================
// x86-64 后端（System V AMD64）
// 角色: r12=VM*, r13=Frame*, r14=Value* ret, r15=sp(字节偏移), rbx=stackBase
// ===========================================================================
#if defined(__x86_64__)
class AsmX64 : public Assembler {
    int sb = 0;   // 栈数组字节数

    void emit(uint8_t b) { code.push_back(b); }
    void emit32(uint32_t v) {
        code.push_back(v & 0xFF); code.push_back((v >> 8) & 0xFF);
        code.push_back((v >> 16) & 0xFF); code.push_back((v >> 24) & 0xFF);
    }
    void emit64(uint64_t v) { for (int i = 0; i < 8; i++) code.push_back((uint8_t)(v >> (i * 8))); }
    // REX.W + reg扩展
    void rw(int reg) { emit((uint8_t)(0x48 | ((reg >> 3) & 1) << 2)); }
    void rwx(int reg, int rm) { emit((uint8_t)(0x48 | ((reg >> 3) & 1) << 2 | ((rm >> 3) & 1))); }

    // [rbx + r15 + disp32] 寻址（ModRM rm=100+SIB）
    void addrStack(int reg) {
        emit((uint8_t)(0x84 | ((reg & 7) << 3)));   // mod=10, reg, rm=100
        emit((uint8_t)((7 << 3) | 3));              // index=r15(111), base=rbx(011)
    }
    void disp32(int32_t d) { emit32((uint32_t)d); }
    // [rbp + disp32]（保存的局部）
    void addrRbp(int reg) {
        emit((uint8_t)(0x84 | ((reg & 7) << 3)));
        emit((uint8_t)((4 << 3) | 5));   // index=none(100), base=rbp/r13(101)
    }
    // 注：addrRbp/addrFrame 同编码（SIB base=101 + mod=10 → [rbp/r13 + disp32]）

    void movImm64(int reg, uint64_t v) {
        rw(reg);
        emit((uint8_t)(0xB8 + (reg & 7)));
        emit64(v);
    }
    void rxx(int reg) { emit((uint8_t)(0x4A | ((reg >> 3) & 1) << 2)); }   // REX.W+X+R
    void loadSlot(int dst, int32_t d) { rxx(dst); emit(0x8B); addrStack(dst); disp32(d); }
    void storeSlot(int32_t d, int src) { rxx(src); emit(0x89); addrStack(src); disp32(d); }
    void cmpImm(int reg, int32_t v) {
        rw(reg); emit(0x81); emit((uint8_t)(0xC0 | 0x38 | (reg & 7))); emit32((uint32_t)v);
    }
    void addSp(int32_t n) { emit(0x49); emit(0x83); emit((uint8_t)(0xC7 | 0)); disp8(n); }
    void subSp(int32_t n) { emit(0x49); emit(0x83); emit((uint8_t)(0xEF)); disp8(n); }
    void disp8(int32_t v) { emit((uint8_t)v); }

    void jccTo(uint8_t cc, size_t label) {
        emit(0x0F); emit(cc);
        size_t at = code.size(); emit32(0);
        branches.push_back({at, label});
    }
    void jmpTo(size_t label) {
        emit(0xE9);
        size_t at = code.size(); emit32(0);
        branches.push_back({at, label});
    }
    void callAbs(const void* fn) {
        movImm64(0 /*rax*/, (uint64_t)(uintptr_t)fn);
        emit(0xFF); emit(0xD0);   // call rax
    }

    // 释放栈顶槽并 sp -= 16（内联 decref）
    void releaseTop() {
        subSp(16);
        size_t skip = newLabel();
        loadSlot(0 /*rax*/, 0);
        cmpImm(0, (int32_t)T_OBJ);
        jccTo(0x85, skip);                    // jne skip
        loadSlot(7 /*rdi*/, 8);
        // dec dword [rdi+4]  = FF 8F disp32
        emit(0xFF); emit(0x8F); disp32(4);
        jccTo(0x85, skip);                    // jnz skip（还有引用）
        callAbs((const void*)&lax_jit_release);
        bind(skip);
    }

public:
    void prologue(int stackBytes) override {
        sb = stackBytes;
        emit(0x55);                    // push rbp
        emit(0x48); emit(0x89); emit(0xE5);   // mov rbp, rsp
        emit(0x41); emit(0x54);        // push r12
        emit(0x41); emit(0x55);        // push r13
        emit(0x41); emit(0x56);        // push r14
        emit(0x41); emit(0x57);        // push r15
        emit(0x53);                    // push rbx
        rw(4 /*rsp*/); emit(0x81); emit(0xEC); disp32((uint32_t)(sb + 8));  // sub rsp, sb+8
        emit(0x49); emit(0x89); emit(0xFC);   // mov r12, rdi (vm)（REX.WB，R=0）
        emit(0x49); emit(0x89); emit(0xF5);   // mov r13, rsi (frame)
        emit(0x49); emit(0x89); emit(0xD6);   // mov r14, rdx (ret)
        // lea rbx, [rbp - 48 - sb]
        rw(3 /*rbx*/); emit(0x8D); addrRbp(3); disp32((uint32_t)(int32_t)(-48 - sb));
        emit(0x45); emit(0x31); emit(0xFF);   // xor r15d, r15d (sp=0)
    }

    void ret() override {
        loadSlot(0 /*rax*/, -16);      // 返回值 tag
        loadSlot(2 /*rdx*/, -8);       // payload
        emit(0x49); emit(0x89); emit(0x06);            // mov [r14], rax（REX.WB, mod=00 rm=110）
        emit(0x49); emit(0x89); emit(0x56); disp8(8);  // mov [r14+8], rdx（mod=01 disp8）
        emit(0x31); emit(0xC0);          // xor eax, eax（返回 0）
        epilogue();
    }

    void errorExit() override {
        movImm64(0 /*rax*/, 1);
        epilogue();
    }

    void epilogue() {
        rw(4); emit(0x81); emit(0xC4); disp32((uint32_t)(sb + 8));   // add rsp, sb+8
        emit(0x5B);                 // pop rbx
        emit(0x41); emit(0x5F);     // pop r15
        emit(0x41); emit(0x5E);     // pop r14
        emit(0x41); emit(0x5D);     // pop r13
        emit(0x41); emit(0x5C);     // pop r12
        emit(0x5D);                 // pop rbp
        emit(0xC3);                 // ret
    }

    void pushConstInt(int64_t v) override {
        movImm64(0, T_INT); storeSlot(0, 0);
        movImm64(0, (uint64_t)v); storeSlot(8, 0);
        addSp(16);
    }
    void pushConstNone() override {
        // None 的真实表示：tag=T_NONE(0), payload=0
        movImm64(0, T_NONE); storeSlot(0, 0);
        movImm64(0, 0); storeSlot(8, 0);
        addSp(16);
    }
    void pushConstFloat(double v) override {
        uint64_t bits; memcpy(&bits, &v, 8);
        movImm64(0, T_FLOAT); storeSlot(0, 0);
        movImm64(0, bits); storeSlot(8, 0);
        addSp(16);
    }

    void pushLocal(int idx) override {
        // rax = locals.data() = [r13 + OFF_LOCALS_START]
        emit(0x49); emit(0x8B); emit(0x84); addrFrameBase(); disp32((uint32_t)OFF_LOCALS_START);
        // rcx = tag, rdx = payload = [rax + idx*16]（SIB: index=none(100), base=rax(000) → 0x20）
        emit(0x48); emit(0x8B); emit(0x8C); emit(0x20); disp32((uint32_t)(idx * 16));
        emit(0x48); emit(0x8B); emit(0x94); emit(0x20); disp32((uint32_t)(idx * 16 + 8));
        storeSlot(0, 1); storeSlot(8, 2);
        size_t skip = newLabel();
        cmpImm(1, (int32_t)T_OBJ);
        jccTo(0x85, skip);
        // inc dword [rdx+4] = FF 82 disp32
        emit(0xFF); emit(0x82); disp32(4);
        bind(skip);
        addSp(16);
    }
    void addrFrameBase() { emit((uint8_t)((4 << 3) | 5)); }   // SIB: index=none(100), base=r13(101)

    void storeLocal(int idx) override {
        subSp(16);
        // rax = locals.data()
        emit(0x49); emit(0x8B); emit(0x84); addrFrameBase(); disp32((uint32_t)OFF_LOCALS_START);
        size_t skipRel = newLabel();
        // 释放旧值：rcx = old tag = [rax + idx*16]
        emit(0x48); emit(0x8B); emit(0x8C); emit(0x20); disp32((uint32_t)(idx * 16));
        cmpImm(1, (int32_t)T_OBJ);
        jccTo(0x85, skipRel);
        emit(0x48); emit(0x8B); emit(0x94); emit(0x20); disp32((uint32_t)(idx * 16 + 8));  // rdx = old obj
        emit(0xFF); emit(0x82); disp32(4);   // dec dword [rdx+4]
        size_t skipCall = newLabel();
        jccTo(0x85, skipCall);              // jnz skip
        callAbs((const void*)&lax_jit_release);
        bind(skipCall);
        bind(skipRel);
        // 移动新值：rcx = [rbx+r15](tag), rdx = payload → locals[idx]
        loadSlot(1, 0); loadSlot(2, 8);
        emit(0x48); emit(0x89); emit(0x8C); emit(0x20); disp32((uint32_t)(idx * 16));
        emit(0x48); emit(0x89); emit(0x94); emit(0x20); disp32((uint32_t)(idx * 16 + 8));
    }

    void pop() override { releaseTop(); }

    void dup() override {
        loadSlot(0, -16); loadSlot(2, -8);
        storeSlot(0, 0); storeSlot(8, 2);
        size_t skip = newLabel();
        cmpImm(0, (int32_t)T_OBJ);
        jccTo(0x85, skip);
        emit(0xFF); emit(0x82); disp32(4);   // inc [rdx+4]（rdx=payload）
        bind(skip);
        addSp(16);
    }

    // ---- 二元运算 dispatch（线性布局）----
    void binaryDispatch(int op, size_t intL, size_t floatL, size_t helperL) override {
        // 只有内联真正实现的运算才能走 int/float 快路径；
        // MOD/DIV/FLOORDIV/位运算等必须走 helper，否则 binaryIntOp 会原样返回左值。
        if (!inlineArith(op)) { jmpTo(helperL); return; }
        size_t aInt = newLabel();
        loadSlot(0, -32);            // a.tag
        cmpImm(0, (int32_t)T_INT);
        jccTo(0x84, aInt);           // je aInt
        loadSlot(0, -32);
        cmpImm(0, (int32_t)T_FLOAT);
        jccTo(0x85, helperL);        // a 非 int 非 float → helper
        // a 是 float
        loadSlot(0, -16);
        cmpImm(0, (int32_t)T_FLOAT);
        jccTo(0x85, helperL);        // b 非 float → helper
        jmpTo(floatL);
        bind(aInt);
        loadSlot(0, -16);
        cmpImm(0, (int32_t)T_INT);
        jccTo(0x85, helperL);
        jmpTo(intL);
    }

    void binaryIntOp(int op) override {
        loadSlot(0, -24);   // a.i
        loadSlot(1, -8);    // b.i
        if (op == OP_BINARY_ADD) { emit(0x48); emit(0x01); emit(0xC8); }          // add rax, rcx
        else if (op == OP_BINARY_SUB) { emit(0x48); emit(0x29); emit(0xC8); }     // sub rax, rcx
        else if (op == OP_BINARY_MUL) { emit(0x48); emit(0x0F); emit(0xAF); emit(0xC1); }  // imul
        storeSlot(-24, 0);
        subSp(16);
    }

    void binaryFloatOp(int op) override {
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x10); addrStack(0); disp32((uint32_t)-24);  // movsd xmm0, a
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x10); addrStack(1); disp32((uint32_t)-8);   // movsd xmm1, b
        if (op == OP_BINARY_ADD) { emit(0xF2); emit(0x0F); emit(0x58); emit(0xC1); }  // addsd
        else if (op == OP_BINARY_SUB) { emit(0xF2); emit(0x0F); emit(0x5C); emit(0xC1); }
        else if (op == OP_BINARY_MUL) { emit(0xF2); emit(0x0F); emit(0x59); emit(0xC1); }
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x11); addrStack(0); disp32((uint32_t)-24);
        subSp(16);
    }

    void callHelper2(const void* fn) {
        // rdi=vm, esi=op(由调用方先设), rdx=a, rcx=b, r8=out(=a位置)
        emit(0x4C); emit(0x89); emit(0xE7);   // mov rdi, r12
        // rdx = &a = rbx+r15-32（REX.X=1）
        rxx(2); emit(0x8D); addrStack(2); disp32((uint32_t)-32);
        rxx(1); emit(0x8D); addrStack(1); disp32((uint32_t)-16);
        emit(0x4E); emit(0x8D); addrStack(8); disp32((uint32_t)-32);   // lea r8, a
        callAbs(fn);
        emit(0x85); emit(0xC0);              // test eax, eax
        jccTo(0x85, errLabel);               // jnz error
        releaseTopAfterHelper();             // 释放 b（在 [rbx+r15-16]）
        subSp(16);                           // 合并（结果在 a 位置）
    }
    // helper 返回后：a 在 sp-32（结果），b 在 sp-16 → 释放 b
    void releaseTopAfterHelper() {
        size_t skip = newLabel();
        loadSlot(0, -16);
        cmpImm(0, (int32_t)T_OBJ);
        jccTo(0x85, skip);
        loadSlot(7, -8);
        emit(0xFF); emit(0x8F); disp32(4);    // dec [rdi+4]
        jccTo(0x85, skip);
        callAbs((const void*)&lax_jit_release);
        bind(skip);
    }

    void binaryHelper(int op) override {
        movImm64(1 /*rcx临时*/, (uint64_t)op);
        emit(0x89); emit(0xCE);              // mov esi, ecx
        callHelper2((const void*)&lax_jit_binary);
    }

    void compareDispatch(int, size_t intL, size_t floatL, size_t helperL) override {
        size_t aInt = newLabel();
        loadSlot(0, -32);
        cmpImm(0, (int32_t)T_INT);
        jccTo(0x84, aInt);
        loadSlot(0, -32);
        cmpImm(0, (int32_t)T_FLOAT);
        jccTo(0x85, helperL);
        loadSlot(0, -16);
        cmpImm(0, (int32_t)T_FLOAT);
        jccTo(0x85, helperL);
        jmpTo(floatL);
        bind(aInt);
        loadSlot(0, -16);
        cmpImm(0, (int32_t)T_INT);
        jccTo(0x85, helperL);
        jmpTo(intL);
    }

    void compareIntOp(int op) override {
        loadSlot(0, -24);
        loadSlot(1, -8);
        emit(0x48); emit(0x39); emit(0xC8);   // cmp rax, rcx
        uint8_t cc = 0x94;
        switch (op) {
            case OP_COMPARE_EQ: cc = 0x94; break;   // sete
            case OP_COMPARE_NE: cc = 0x95; break;   // setne
            case OP_COMPARE_LT: cc = 0x9C; break;   // setl
            case OP_COMPARE_LE: cc = 0x9E; break;   // setle
            case OP_COMPARE_GT: cc = 0x9F; break;   // setg
            case OP_COMPARE_GE: cc = 0x9D; break;   // setge
        }
        emit(0x0F); emit(cc); emit(0xC0);          // setcc al
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);   // movzx rax, al
        movImm64(1, T_BOOL);
        storeSlot(-32, 1);
        storeSlot(-24, 0);
        subSp(16);
    }

    void compareFloatOp(int op) override {
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x10); addrStack(0); disp32((uint32_t)-24);
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x10); addrStack(1); disp32((uint32_t)-8);
        emit(0x66); emit(0x0F); emit(0x2E); emit(0xC1);   // comisd xmm0, xmm1
        uint8_t cc = 0x94;
        switch (op) {
            case OP_COMPARE_EQ: cc = 0x94; break;
            case OP_COMPARE_NE: cc = 0x95; break;
            case OP_COMPARE_LT: cc = 0x92; break;   // setb
            case OP_COMPARE_LE: cc = 0x96; break;   // setbe
            case OP_COMPARE_GT: cc = 0x97; break;   // seta
            case OP_COMPARE_GE: cc = 0x93; break;   // setae
        }
        emit(0x0F); emit(cc); emit(0xC0);
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        movImm64(1, T_BOOL);
        storeSlot(-32, 1);
        storeSlot(-24, 0);
        subSp(16);
    }

    void compareHelper(int op) override {
        movImm64(1, (uint64_t)op);
        emit(0x89); emit(0xCE);
        callHelper2((const void*)&lax_jit_compare);
    }

    void unaryNegDispatch(size_t intL, size_t floatL, size_t helperL) override {
        loadSlot(0, -16);           // 栈顶 Value 的 tag（栈顶在 sp-16，tag 在前 8 字节）
        cmpImm(0, (int32_t)T_INT);
        jccTo(0x84, intL);
        cmpImm(0, (int32_t)T_FLOAT);
        jccTo(0x84, floatL);
        jmpTo(helperL);
    }
    void unaryNegIntOp() override {
        // neg qword [rbx+r15-8] = REX.W F7 /3 + SIB
        emit(0x4A); emit(0xF7); addrStack(3); disp32((uint32_t)-8);
    }
    void unaryNegFloatOp() override {
        emit(0x66); emit(0x0F); emit(0x57); emit(0xC0);              // xorpd xmm0, xmm0
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x5C); addrStack(0); disp32((uint32_t)-8);  // subsd xmm0, [top]
        emit(0xF2); emit(0x4A); emit(0x0F); emit(0x11); addrStack(0); disp32((uint32_t)-8);
    }
    void unaryNegHelper() override {
        movImm64(1, (uint64_t)OP_UNARY_NEG);
        emit(0x89); emit(0xCE);
        // lax_jit_unary(vm, op, a, out) → rdi, esi, rdx, rcx
        emit(0x4C); emit(0x89); emit(0xE7);
        rxx(2); emit(0x8D); addrStack(2); disp32((uint32_t)-16);   // Value* 指向 tag 起点
        emit(0x48); emit(0x89); emit(0xD1);              // mov rcx, rdx (out=a)
        callAbs((const void*)&lax_jit_unary);
        emit(0x85); emit(0xC0);
        jccTo(0x85, errLabel);
    }

    void unaryNot() override {
        // 栈顶 → 取反 bool（结果覆盖栈顶）
        size_t boolL = newLabel(), intL = newLabel(), floatL = newLabel();
        size_t objL = newLabel(), done = newLabel();
        loadSlot(0, -16);                                  // 栈顶 Value 的 tag
        cmpImm(0, (int32_t)T_BOOL); jccTo(0x84, boolL);
        cmpImm(0, (int32_t)T_INT);  jccTo(0x84, intL);
        cmpImm(0, (int32_t)T_FLOAT); jccTo(0x84, floatL);
        cmpImm(0, (int32_t)T_NONE); jccTo(0x84, objL);   // None → false → not=true
        // OBJ: call truthy
        emit(0x4C); emit(0x89); emit(0xE7);
        rxx(6); emit(0x8D); addrStack(6); disp32((uint32_t)-16);   // lea rsi, Value* 起点
        callAbs((const void*)&lax_jit_truthy);
        emit(0x89); emit(0xC0);              // mov eax, eax（零扩展）
        emit(0x48); emit(0xF7); emit(0xD0);  // not rax（1→0, 0→1——仅低32位有效）
        emit(0x48); emit(0x25); emit(0x01); emit(0x00); emit(0x00); emit(0x00);  // and rax, 1
        jmpTo(done);
        bind(boolL);
        loadSlot(0, -8); emit(0x48); emit(0x85); emit(0xC0);   // test rax, rax
        emit(0x0F); emit(0x94); emit(0xC0);                     // sete al
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        jmpTo(done);
        bind(intL);
        loadSlot(0, -8); emit(0x48); emit(0x85); emit(0xC0);
        emit(0x0F); emit(0x94); emit(0xC0);
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        jmpTo(done);
        bind(floatL);
        emit(0xF2); emit(0x0F); emit(0x10); addrStack(0); disp32((uint32_t)-8);
        emit(0x66); emit(0x0F); emit(0x57); emit(0xC9);   // xorpd xmm1, xmm1
        emit(0x66); emit(0x0F); emit(0x2E); emit(0xC1);   // comisd xmm0, xmm1
        emit(0x0F); emit(0x94); emit(0xC0);
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        jmpTo(done);
        bind(objL);   // None → not = true
        movImm64(0, 1);
        bind(done);
        // rax = bool 结果 → 写回栈顶
        movImm64(1, T_BOOL);
        storeSlot(-8, 1);
        storeSlot(0, 0);
    }

    void truthyBranch(bool ifTrue, size_t target) override {
        size_t boolL = newLabel(), intL = newLabel(), floatL = newLabel();
        size_t objL = newLabel(), noneL = newLabel(), calcDone = newLabel();
        // 计算真值到 [rbx+r15]（临时，未用槽）
        loadSlot(0, -16);
        cmpImm(0, (int32_t)T_NONE); jccTo(0x84, noneL);
        cmpImm(0, (int32_t)T_BOOL); jccTo(0x84, boolL);
        cmpImm(0, (int32_t)T_INT);  jccTo(0x84, intL);
        cmpImm(0, (int32_t)T_FLOAT); jccTo(0x84, floatL);
        // OBJ
        emit(0x4C); emit(0x89); emit(0xE7);
        rxx(6); emit(0x8D); addrStack(6); disp32((uint32_t)-16);
        callAbs((const void*)&lax_jit_truthy);
        emit(0x89); emit(0xC0);              // mov eax, eax（零扩展）
        storeSlot(0, 0);                     // 存临时 [rbx+r15]
        jmpTo(calcDone);
        bind(noneL);
        movImm64(0, 0);
        storeSlot(0, 0);
        jmpTo(calcDone);
        bind(boolL);
        loadSlot(0, -8); emit(0x48); emit(0x85); emit(0xC0);
        emit(0x0F); emit(0x95); emit(0xC0);                     // setne al
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        storeSlot(0, 0);
        jmpTo(calcDone);
        bind(intL);
        loadSlot(0, -8); emit(0x48); emit(0x85); emit(0xC0);
        emit(0x0F); emit(0x95); emit(0xC0);
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        storeSlot(0, 0);
        jmpTo(calcDone);
        bind(floatL);
        emit(0xF2); emit(0x0F); emit(0x10); addrStack(0); disp32((uint32_t)-16 + 8);  // payload
        emit(0x66); emit(0x0F); emit(0x57); emit(0xC9);
        emit(0x66); emit(0x0F); emit(0x2E); emit(0xC1);
        emit(0x0F); emit(0x95); emit(0xC0);
        emit(0x48); emit(0x0F); emit(0xB6); emit(0xC0);
        storeSlot(0, 0);
        bind(calcDone);
        // 释放栈顶（结果已存 [rbx+r15]）
        releaseTop();                        // r15 -= 16, 释放原顶
        // 结果在 [rbx+r15+16]
        loadSlot(0, 16);
        emit(0x48); emit(0x85); emit(0xC0);   // test rax, rax
        if (ifTrue) jccTo(0x85, target);      // jnz target
        else jccTo(0x84, target);             // jz target
    }

    void jump(size_t target) override { jmpTo(target); }

    void finalize() override {
        bind(errLabel);
        errorExit();
        if (getenv("LAX_JIT_DEBUG")) {
            fprintf(stderr, "[jit] branches=%zu labels=%zu code=%zu\n",
                    branches.size(), labels.size(), code.size());
            for (size_t i = 0; i < labels.size(); i++)
                fprintf(stderr, "[jit] label %zu bound=%d pos=%zu\n",
                        i, (int)labels[i].bound, labels[i].pos);
            for (auto& br : branches)
                fprintf(stderr, "[jit] branch at=%zu label=%zu\n", br.operandPos, br.label);
        }
        for (auto& br : branches) {
            if (br.label >= labels.size() || !labels[br.label].bound) continue;
            size_t target = labels[br.label].pos;
            int32_t rel = (int32_t)((int64_t)target - (int64_t)(br.operandPos + 4));
            memcpy(&code[br.operandPos], &rel, 4);
        }
    }
};
#endif  // __x86_64__

// 其余平台工厂（jit_backends2.cpp）
#if defined(__i386__)
Assembler* createX86_32();
#elif defined(__aarch64__)
Assembler* createArm64();
#elif defined(__arm__)
Assembler* createArm32();
#endif

Assembler* createAssembler() {
#if defined(__x86_64__)
    return new AsmX64();
#elif defined(__i386__)
    return createX86_32();
#elif defined(__aarch64__)
    return createArm64();
#elif defined(__arm__)
    return createArm32();
#else
    return nullptr;   // 未知平台：禁用 JIT
#endif
}

} // namespace lax
