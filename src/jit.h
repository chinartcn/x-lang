// jit.h - x-lang JIT 编译器框架（多平台后端：x86-64 / x86-32 / arm64 / arm32）
#pragma once
#include "common.h"
#include "ir.h"
#include "value.h"

namespace lax {

struct VM;
struct Frame;

// JIT 生成的函数签名
// 返回: 0 = 正常完成（返回值写入 *ret）；1 = 运行时错误（已设置 vm 状态，调用方应 reraise）；
//       2 = 不支持（回退解释器）
using JitFn = int (*)(VM* vm, Frame* frame, Value* ret);

// JIT 调用的 extern "C" 帮助函数（定义在 jit.cpp）
extern "C" {
// 二元运算慢速路径：返回 0=ok，1=错误（错误信息经 jitLastError() 获取）
int lax_jit_binary(VM* vm, int op, Value* a, Value* b, Value* out);
// 比较慢速路径
int lax_jit_compare(VM* vm, int op, Value* a, Value* b, Value* out);
// 一元运算（NEG/POS/NOT）
int lax_jit_unary(VM* vm, int op, Value* a, Value* out);
// 真值判断（不抛异常）
int lax_jit_truthy(VM* vm, Value* v);
// 释放对象（decref）
void lax_jit_release(Obj* o);
// 最近一次 JIT 错误信息
const char* jitLastError();
}

// ---------------------------------------------------------------- 汇编后端接口
// 后端约定（所有平台一致）：
//  - 角色寄存器：VM*, Frame*, Value* ret, sp（字节偏移）, stackBase
//  - 本地值栈：Value stack[slots]（16 字节/槽），sp 指向"下一个可用槽"的字节偏移
//  - 栈顶槽地址 = stackBase + sp - 16
class Assembler {
public:
    std::vector<uint8_t> code;
    virtual ~Assembler() = default;

    struct Label { bool bound = false; size_t pos = 0; };
    // 标签/跳转
    size_t newLabel() { labels.push_back(Label{}); return labels.size() - 1; }
    void bind(size_t label) {
        labels[label].bound = true;
        labels[label].pos = code.size();
    }
    // 分支指令发出后调用：记录 (跳转操作数位置, label)
    void recordBranch(size_t operandPos, size_t label) {
        branches.push_back({operandPos, label});
    }

    // ---- 必须实现的原语 ----
    virtual void prologue(int stackBytes) = 0;
    virtual void ret() = 0;                                // *ret = stack[0]; 返回 0
    virtual void errorExit() = 0;                          // 恢复帧 → return 1（错误）
    virtual void pushConstInt(int64_t v) = 0;
    virtual void pushConstFloat(double v) = 0;
    virtual void pushConstNone() = 0;                 // 压入真正的 None（tag=NONE），非整数 0
    virtual void pushLocal(int idx) = 0;                   // locals[idx]（含 incref 内联）
    virtual void storeLocal(int idx) = 0;                  // 栈顶 → locals[idx]（decref 内联）
    virtual void pop() = 0;
    virtual void dup() = 0;
    // 二元运算：检查栈顶两值 tag → 分支到 int/float/helper 路径（不弹栈）
    virtual void binaryDispatch(int op, size_t intL, size_t floatL, size_t helperL) = 0;
    virtual void binaryIntOp(int op) = 0;                  // int 快速路径（两值合一）
    virtual void binaryFloatOp(int op) = 0;
    virtual void binaryHelper(int op) = 0;                 // call helper + err 检查 + 合栈
    virtual void compareDispatch(int op, size_t intL, size_t floatL, size_t helperL) = 0;
    virtual void compareIntOp(int op) = 0;
    virtual void compareFloatOp(int op) = 0;
    virtual void compareHelper(int op) = 0;
    virtual void unaryNegDispatch(size_t intL, size_t floatL, size_t helperL) = 0;
    virtual void unaryNegIntOp() = 0;
    virtual void unaryNegFloatOp() = 0;
    virtual void unaryNegHelper() = 0;
    virtual void unaryNot() = 0;                           // 完整实现（标量内联 + OBJ helper）
    virtual void truthyBranch(bool ifTrue, size_t target) = 0;  // pop + 真值 + 分支
    virtual void jump(size_t target) = 0;
    virtual void finalize() = 0;                           // 回填分支 + 后端收尾

    // 分支操作数位置由后端在发出分支指令时通过 recordBranch 注册
    size_t errLabel = 1;   // 错误出口标签（finalize 时绑定 errorExit 代码）
protected:
    std::vector<Label> labels{2};   // label 0 保留, label 1 = errLabel
    struct Branch { size_t operandPos; size_t label; };
    std::vector<Branch> branches;
};

// 创建当前平台的后端（按编译目标平台选择）
Assembler* createAssembler();

// ---------------------------------------------------------------- JIT 引擎
class JitEngine {
public:
    // 热点阈值：降低到 8 使真实程序（含短循环/少量调用）更快受益于 JIT。
    // 阈值过低会导致冷函数也编译、增加启动开销；8 是实测的折中值。
    static constexpr uint32_t THRESHOLD = 8;

    JitFn lookup(const IRFunc* fn);
    void recordCall(const IRFunc* fn);
    // 编译（失败返回 nullptr）
    JitFn compile(const IRFunc& fn);
    JitFn compileWithConsts(const IRFunc& fn, const std::vector<IRConst>& consts);
    bool enabled = true;
    uint64_t compiledCount = 0;
    uint64_t attempted = 0;
    const std::vector<IRConst>* consts = nullptr;   // 当前程序常量池（VM 设置）
    std::unordered_set<const IRFunc*> disabled;     // 编译失败的函数
    ~JitEngine();

private:
    // 引擎状态可被 goroutine 间接访问（callFunction → recordCall），
    // 必须用锁保护，否则 TSAN 能稳定复现 counts/cache 的哈希桶数据竞争。
    mutable std::mutex mu;
    std::unordered_map<const IRFunc*, uint32_t> counts;
    std::unordered_map<const IRFunc*, JitFn> cache;
    std::vector<void*> regions;   // 可执行内存
    void* allocExec(const std::vector<uint8_t>& code);
};

// 判断函数是否在 JIT 支持的指令子集内
bool jitSupports(const IRFunc& fn);

} // namespace lax
