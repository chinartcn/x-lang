# JIT 实现

对应源码：`src/jit.h`、`src/jit.cpp`、`src/jit_backends.cpp`、`src/jit_backends2.cpp`。

## 1. 总体设计

x-lang 的 JIT 是**函数级、热点触发、部分指令集**的本地代码生成器：

- 只有被反复调用的函数才会被编译；
- 只编译字节码中的可支持子集；
- 不做完整的 SSA/优化管线，重点加速标量运算与比较；
- 不支持的指令/类型回退到 VM 解释执行。

## 2. JitEngine

```cpp
class JitEngine {
public:
    static constexpr uint32_t THRESHOLD = 8;    // 热点阈值（实测折中值）
    JitFn lookup(const IRFunc* fn);             // 查缓存
    void recordCall(const IRFunc* fn);          // 计数 + 触发编译
    JitFn compile(const IRFunc& fn);
    JitFn compileWithConsts(const IRFunc& fn, const vector<IRConst>& consts);
    bool enabled = true;
    uint64_t compiledCount = 0, attempted = 0;
    const vector<IRConst>* consts = nullptr;    // VM 设置的当前常量池
    unordered_set<const IRFunc*> disabled;      // 编译失败的函数
private:
    unordered_map<const IRFunc*, uint32_t> counts;
    unordered_map<const IRFunc*, JitFn> cache;
    vector<void*> regions;                      // 可执行内存
    void* allocExec(const vector<uint8_t>& code);
};
```

### 2.1 触发流程

1. `VM::callFunction()` 每次调用函数时，若 JIT 启用且非 goroutine、非生成器、未被禁用：
   - `lookup(fn)` 查缓存；
   - 未命中则 `recordCall(fn)`；
2. `recordCall()` 递增 `counts[fn]`；达到 `THRESHOLD = 8` 后：
   - 调用 `compileWithConsts(*fn, *consts)`；
   - 成功 → 写入 `cache`；
   - 失败 → 计数清零并加入 `disabled`，避免反复尝试；
3. 后续调用命中缓存，直接执行本地代码。

### 2.2 生成函数签名

```cpp
using JitFn = int (*)(VM* vm, Frame* frame, Value* ret);
```

返回值约定：

| 值 | 含义 |
|----|------|
| 0 | 正常完成，返回值写入 `*ret` |
| 1 | 运行时错误（VM 状态已设置，调用方重新抛出） |
| 2 | 不支持（回退解释器） |

## 3. 可编译子集

`jitSupports(fn)` 用 `decodeInsn()` 遍历字节码，白名单包括：

- 栈操作：`OP_PUSH_CONST`、`OP_POP`、`OP_DUP`、`OP_STORE_LOCAL`；
- 运算：`OP_BINARY_ADD/SUB/MUL/DIV/MOD/FLOORDIV/LSHIFT/RSHIFT/BAND/BOR/BXOR/POW`；
- 一元：`OP_UNARY_NEG/POS/NOT`；
- 比较：`OP_COMPARE_EQ/NE/LT/LE/GT/GE`；
- 控制流：`OP_JUMP`、`OP_JUMP_IF_FALSE`、`OP_JUMP_IF_TRUE`、`OP_RETURN`。

限制：

- `OP_PUSH_CONST` 的常量必须是标量（非字符串/对象常量放弃编译）；
- `OP_STORE_LOCAL` 在 x86-64 之外暂不支持（正确性优先）；
- 不在白名单的指令（对象操作、调用、容器构建、新特性指令等）导致整个函数放弃 JIT。

## 4. 编译流程

`compileWithConsts()`：

1. 检查 `jitSupports()`；
2. 创建平台 `Assembler`（`createAssembler()`）；
3. 发出 `prologue(stackBytes)`；
4. 逐条遍历指令，翻译为汇编原语调用：
   - 常量 → `pushConstInt` / `pushConstFloat`；
   - 局部变量 → `pushLocal` / `storeLocal`（**内联 incref/decref**）；
   - 二元运算 → `binaryDispatch(op, intL, floatL, helperL)`：运行时检查栈顶两值 tag，分派到 `binaryIntOp`（内联）、`binaryFloatOp`（内联）或 `binaryHelper`（慢速路径）；
   - 比较 → `compareDispatch` / `compareIntOp` / `compareFloatOp` / `compareHelper`；
   - 一元负 → `unaryNegDispatch` / `unaryNegIntOp` / `unaryNegFloatOp` / `unaryNegHelper`；
   - `not` → `unaryNot()`（标量内联 + 对象慢速路径）；
   - 跳转/分支 → `jump()` / `truthyBranch()`；
   - 返回 → `ret()`（把 `stack[0]` 写入 `*ret`，返回 0）；
5. `finalize()` 回填分支偏移、生成错误出口 `errorExit()`；
6. `allocExec(code)` 分配可执行内存并拷贝机器码；
7. 返回 `JitFn`。

### 4.1 本地值栈约定

- `Value` 为 16 字节（tag 8 + payload 8）；
- 栈槽为 `Value stack[slots]`，`sp` 为**字节偏移**，指向下一个可用槽；
- 栈顶槽地址 = `stackBase + sp - 16`；
- 角色寄存器：`VM*`、`Frame*`、`Value* ret`、`sp`、`stackBase`。

### 4.2 慢速路径

`extern "C"` 辅助函数定义在 `jit.cpp`：

| 函数 | 用途 |
|------|------|
| `lax_jit_binary(vm, op, a, b, out)` | 非标量二元运算/错误处理，返回 0=ok，1=错误 |
| `lax_jit_compare(vm, op, a, b, out)` | 非标量比较 |
| `lax_jit_unary(vm, op, a, out)` | 一元运算慢速路径 |
| `lax_jit_truthy(vm, v)` | 真值判断（不抛异常） |
| `lax_jit_release(obj)` | `decref` |
| `jitLastError()` | 最近一次 JIT 错误信息 |

慢速路径调用后检查返回值：错误则跳到 `errLabel`，由 `errorExit()` 恢复帧并返回 1。

## 5. Assembler 抽象

```cpp
class Assembler {
public:
    vector<uint8_t> code;
    struct Label { bool bound; size_t pos; };
    size_t newLabel();
    void bind(size_t label);
    void recordBranch(size_t operandPos, size_t label);

    virtual void prologue(int stackBytes) = 0;
    virtual void ret() = 0;
    virtual void errorExit() = 0;
    virtual void pushConstInt(int64_t v) = 0;
    virtual void pushConstFloat(double v) = 0;
    virtual void pushLocal(int idx) = 0;
    virtual void storeLocal(int idx) = 0;
    virtual void pop() = 0;
    virtual void dup() = 0;
    virtual void binaryDispatch(int op, size_t intL, size_t floatL, size_t helperL) = 0;
    virtual void binaryIntOp(int op) = 0;
    virtual void binaryFloatOp(int op) = 0;
    virtual void binaryHelper(int op) = 0;
    // compare* / unaryNeg* / unaryNot / truthyBranch / jump / finalize ...
    size_t errLabel = 1;
};
```

- 标签 mechanism：`newLabel()` 创建，`bind()` 绑定当前代码位置，`recordBranch()` 记录待回填的分支操作数位置，`finalize()` 统一回填；
- label 0 保留，label 1 固定为错误出口。

## 6. 多平台后端

| 文件 | 平台 | 类 |
|------|------|----|
| `jit_backends.cpp` | x86-64 | `AsmX64` |
| `jit_backends2.cpp` | x86-32 | `AsmX86` |
| `jit_backends2.cpp` | arm64 | `AsmArm64` |
| `jit_backends2.cpp` | arm32 | `AsmArm32` |

`createAssembler()` 按编译目标的条件编译宏（`__x86_64__`、`__i386__`、`__aarch64__`、`__arm__`）选择后端。每个后端实现上述原语，按平台 ABI 生成机器码（调用约定、寄存器分配、立即数编码等）。

## 7. 可执行内存

```cpp
void* JitEngine::allocExec(const vector<uint8_t>& codeBuf) {
    size = align_up(codeBuf.size(), 4096);
    p = mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memcpy(p, codeBuf.data(), codeBuf.size());
    __builtin___clear_cache(p, p + codeBuf.size());   // 指令缓存同步
    regions.push_back(p);
    return p;
}
```

析构时 `munmap()` 释放所有 JIT 区域。`__builtin___clear_cache()` 保证在 arm 等平台写入代码后指令缓存失效。

## 8. 禁用场景

| 场景 | 原因 |
|------|------|
| goroutine 内（`thread_local inGoroutine`） | 避免并发 JIT 编译/执行的线程安全问题 |
| 生成器函数（`FF_GENERATOR`） | 生成器帧可被挂起/恢复，本地栈假设不成立 |
| 编译失败的函数 | 加入 `disabled` 集合，永久回退解释执行 |
| `--no-jit` | 命令行强制关闭 |

## 9. 调试

`LAX_JIT_TRACE=1` 时，JIT 命中会打印调用参数（见 `VM::callFunction()`），用于确认热点函数是否被编译。


## 10. 正确性要点（回归修复）

JIT 跑通与解释器一致的语义是硬性要求。以下为实测发现并修复的问题：

1. **None 常量**：`KC_NONE` 曾被错误地编译为 `pushConstInt(0)`（tag=INT），导致 `return None` 在 JIT 下变成整数 0。现由 `Assembler::pushConstNone()` 生成 `tag=NONE, payload=0`。
2. **取模/整除等运算**：`binaryIntOp` 只内联实现 ADD/SUB/MUL，但 `jitSupports` 曾允许 MOD/DIV/FLOORDIV/位运算走同一快路径，导致这些运算原样返回左操作数（如 `29 % 7` 得到 29）。现在 `binaryDispatch` 对非 `inlineArith` 运算强制走 helper。
3. **一元负号/取反的 tag 偏移**：栈顶 Value 位于 `sp-16`（tag 在 -16，payload 在 -8）。`unaryNegDispatch` 与 `unaryNot` 曾从 `-8` 读取 tag（实为 payload），导致 int 被误判为对象、一元运算失败。现已改为从 `-16` 读取 tag，helper 参数指针也指向 Value 起点。
4. **引擎线程安全**：`JitEngine` 的 `counts`/`cache`/`disabled`/`regions`/`consts` 由互斥锁保护，`recordCall` 在锁外执行编译以避免长时间持锁。

`make test` 中的 JIT 一致性测试会对同一脚本在 JIT 开/关两种模式下运行并比对输出。
