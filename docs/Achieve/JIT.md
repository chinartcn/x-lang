# JIT 实现（SLJIT 后端）

对应源码：`src/jit.h`、`src/jit.cpp`、`src/jit_sljit.cpp`、`third_party/sljit/`。
审计与缺陷记录见 [JIT-AUDIT.md](JIT-AUDIT.md)。

## 1. 总体设计

x-lang 的 JIT 是**函数级、热点触发、部分指令集**的本地代码生成器。自 2026-12 起，全部手写汇编后端（`jit_backends.cpp` / `jit_backends2.cpp`，约 2000 行）已被 **SLJIT** 单后端取代。

- 一套 `SljitAssembler` 通过 SLJIT 抽象层覆盖 x86-64 / x86-32 / arm64 / arm32；
- 只编译字节码中的可支持子集，其余指令回退解释器；
- 不做完整 SSA/优化管线，重点加速标量运算、比较、调用与循环；
- 语义一致性是硬性要求：JIT 与解释器在全部测试脚本上输出必须逐字节相同（含错误回溯）。

**为什么选 SLJIT**：BSD-2-Clause 的运行时代码生成库，C 实现，跨架构机器码发射抽象（寄存器分配、调用约定、指令选择由库负责）。代码量从 4 份后端压缩为 1 份；新增架构只需 SLJIT 上游支持；避免各后端 ABI/指令细节不一致导致的语义偏差。

## 2. JitEngine

```cpp
class JitEngine {
public:
    static constexpr uint32_t DEFAULT_THRESHOLD = 8;  // 默认热点阈值
    uint32_t threshold = DEFAULT_THRESHOLD;           // 可由 --jit-threshold 覆盖
    JitFn lookup(const IRFunc* fn);                   // 查缓存（内部写 thread_local 缓存）
    JitFn resolve(const IRFunc* fn, size_t* outSlots);// 热路径无锁解析，含按阈值触发编译
    void recordCall(const IRFunc* fn);                // 计数 + 触发编译
    JitFn compile(const IRFunc& fn);
    JitFn compileWithConsts(const IRFunc& fn, const vector<IRConst>& consts);
    bool enabled = true;
    uint64_t compiledCount = 0, attempted = 0;
    const vector<IRConst>* consts = nullptr;          // VM 设置的当前常量池
    unordered_set<const IRFunc*> disabled;            // 编译失败/不可编译的函数
private:
    unordered_map<const IRFunc*, uint32_t> counts;
    unordered_map<const IRFunc*, JitFn> cache;
    unordered_map<const IRFunc*, size_t> slotCache;   // 各函数所需值栈槽数
    vector<void*> regions;                            // 可执行内存
};
```

- **循环感知**：含向后跳转（循环）的函数首次调用即编译——热点阈值只统计调用次数，否则「只调用一次但内部跑数百万次循环」的函数永远不会编译。
- **无锁热路径**：`resolve()` 先查 `thread_local` 的 16 项小缓存，命中即返回；未命中才加锁查全局缓存。已判定不可编译的函数也缓存负结果，避免反复加锁。
- **栈槽登记**：`compile()` 与 `compileWithConsts()` 都写 `slotCache`；VM 在进入 JIT 前按 `stackSlots()` 预分配 `frame.stack`，避免写入空 vector。

生成函数签名：

```cpp
using JitFn = int (*)(VM* vm, Frame* frame, Value* ret);
```

| 返回值 | 含义 |
|--------|------|
| 0 | 正常完成，返回值写入 `*ret` |
| 1 | 运行时错误（信息取自 `jitLastError()`） |
| 2 | 回退解释器 |

## 3. 可编译指令子集

`jitSupports()` 白名单：`OP_PUSH_CONST`、`OP_LOAD_LOCAL`、`OP_STORE_LOCAL`、`OP_LOAD_GLOBAL`、`OP_STORE_GLOBAL`、`OP_POP`、`OP_DUP`、全部二元算术与比较、`OP_UNARY_NEG/POS/NOT`、`OP_CALL`/`OP_CALL_METHOD`、`OP_JUMP`/`OP_JUMP_IF_FALSE`/`OP_JUMP_IF_TRUE`、`OP_RETURN`。

有意不纳入：`CALL_EXPAND`（参数个数运行期才定，栈上界无法静态计算）、`COMPARE_IS/IS_NOT/IN/NOT_IN`、`DEFER`、对象/容器操作、新特性指令等。

## 4. 寄存器与值布局

`sljit_emit_enter(c, 0, SLJIT_ARGS3(W,W,W,W), 7 | SLJIT_ENTER_FLOAT(2), 6, 0)`：

| 角色 | SLJIT 寄存器 |
| --- | --- |
| `vm` / `frame` / `ret` | S0 / S1 / S2（saved，跨调用存活） |
| `stack` / `sp` / `locals` | S3 / S4 / S5 |
| 临时 | T0..T6 = R0..R6（scratch，icall 后全部失效） |
| 浮点临时 | F0 = FR0，F1 = FR1 |

**32 位目标特殊处理**：x86-32 下 S3..S8 与 R3..R5 是虚拟寄存器（ebp 相对寻址）不能作内存基址，故 `prologue` 把 frame/stack/locals 重映射到 S0/S1/S2，vm/sp/ret 放 S3/S4/S5；payload 用两个 32 位寄存器分高低搬运，int64 常量用 `fset64` 构造位模式。标量运算回退 C 助手（`supportsNative64()==false`）。细节见 [JIT-AUDIT.md](JIT-AUDIT.md) §7。

`Value` 为 16 字节：`tag`（偏移 0）+ `payload`（偏移 8）。槽顶地址 = `stackBase + sp - 16`，次栈顶 a = `-32`，再次 b = `-48`。Frame 内 `ip` / `locals` / `stack` 的偏移在 `initLayout()` 运行时探测，避免硬编码 `std::vector` 内部布局。

**所有权规则**：二元运算结果写入 a 槽后 `sp -= 16`；凡释放对象必须把槽清空（`tag=TAG_NONE`），所有权转移给 `*ret`/`locals[i]` 时同样清空源槽，否则 Frame 析构会二次 decref（use-after-free）。引用计数统一调用 `lax_jit_incref`/`lax_jit_release`，不内联非原子操作。

## 5. 助手函数（慢速路径）

`extern "C"` 助手定义在 `src/jit.cpp`，声明在 `src/jit.h`：

| 助手 | 用途 |
| --- | --- |
| `lax_jit_binary(vm, op, &a, &b)` | 通用二元运算（对象重载、字符串/列表拼接、POW/MOD/FLOORDIV 等），结果写回 a 槽并释放 b |
| `lax_jit_compare(vm, op, &a, &b)` | 通用比较（IS/IN、跨类型等） |
| `lax_jit_unary(vm, op, &top)` | 通用一元运算（负号/正号的非标量路径） |
| `lax_jit_truthy_pop` / `lax_jit_truthy` | 真值判断（含 OBJ 类型） |
| `lax_jit_incref` / `lax_jit_release` | 原子引用计数 |
| `lax_jit_call(vm, frame, spBytes, packed)` | 函数调用（直接读字节码取参数，避免 `decodeInsn` 的堆分配） |
| `lax_jit_load_global` / `lax_jit_store_global` | 全局读写，返回新 spBytes，出错返回 -1 |
| `jitLastError()` | 最近一次 JIT 错误信息 |

助手都是 `SLJIT_CALL` 调用，遵循 SLJIT 调用约定：整数实参依次放 R0..R3，icall 会破坏全部 scratch 寄存器，saved 寄存器存活。

## 6. 语义一致性关键点

以下都是实测发现的 JIT/解释器差异，均已修复（详见 JIT-AUDIT.md）：

1. **有符号比较**：大小比较必须用 `SLJIT_SIG_LESS/GREATER/...`；`SLJIT_LESS/GREATER` 是无符号，负数会被当成巨大正数。
2. **NaN 比较**：`SLJIT_F_*` 在 NaN 参与时行为未定义（x86 实测 NaN/1 返回 1）；改用 `SLJIT_ORDERED_*` / `SLJIT_UNORDERED_OR_*` 获得 IEEE 语义，与解释器一致。
3. **位移范围**：解释器要求 `0 <= b < 63`，快速路径用有符号比较拦截负移位量。
4. **除零**：DIV 快速路径检查除零（-0.0 也算 0），错误回退助手以保证与解释器「除零错误」一致。
5. **布尔常量**：用 `pushConstBool` 压 `TAG_BOOL`，不能复用 `TAG_INT`（否则 `True == 1` 语义错误）。
6. **助手参数寄存器**：调用前先写 R2/R3（&a/&b），再写 R0/R1（vm/op），避免后写覆盖先写。
7. **一元正号**：必须校验数值类型，非数值回退助手报错。
8. **错误回溯**：JIT 执行期间维护 `frame->ip` 与 `callStack`，出错时用 `frame->ip` 查行表，回溯与解释器逐帧一致。

## 7. 禁用 JIT 的场景

| 场景 | 原因 |
| --- | --- |
| 32 位目标（含调用的函数） | 32 位下 JIT 与嵌套帧/全局助手的 ABI 交互尚未完全验证，含 `OP_CALL*` 的函数回退解释器；纯算术/循环/比较函数仍可 JIT |
| goroutine 内（`thread_local inGoroutine`） | 避免并发编译/执行的线程安全问题 |
| 生成器函数 | 控制流跨 yield，不在可编译子集 |
| 含不可编译指令的函数 | 白名单未覆盖 |

## 8. 调试与验证

- `LAX_JIT_DUMP=1`：打印编译成功/失败与原因（含未绑定标签诊断）；
- `LAX_JIT_TRACE=1`：打印 JIT 命中与返回；
- `make test`：功能测试 + JIT 三模式一致性（强制 JIT / 默认 / 禁用），覆盖 `tests/jit_semantics.x`（13 类语义点）与全部历史回归脚本；
- `--jit-threshold 1`：让每个函数首次调用即编译，用于强制走 JIT 代码路径的测试。
