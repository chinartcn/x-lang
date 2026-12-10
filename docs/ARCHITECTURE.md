# 架构文档

本文档描述 x-lang 的整体架构、编译管线、执行引擎与模块关系。各模块的细节见 [实现文档总览](Achieve/README.md)。

## 1. 总体视图

x-lang 是一个「**编译到字节码 + 虚拟机解释 + 热点 JIT**」三段式运行时。编译器与运行时被链接进同一个可执行文件 `lax`；`lax build` 利用这一点，把自身二进制与序列化后的 IR 拼接成独立程序。

```
                     编译期（Compiler）                              运行期（VM）
  ┌────────┐  token  ┌────────┐   AST   ┌──────────┐  IRProgram  ┌─────────┐
  │ 源码.x │ ───────▶│ Lexer  │ ───────▶│  Parser  │ ──────────▶│ Compiler│
  └────────┘         └────────┘         └──────────┘             └────┬────┘
                                                                     │ 序列化
                                                                     ▼
                                                       ┌───────────────────────┐
                                                       │ IRProgram（常量/名字/  │
                                                       │ 函数/类/模块/扩展表）  │
                                                       └───────────┬───────────┘
                                                                   │
                        ┌──────────────────────────────────────────┼──────────────┐
                        │                                          │              │
                        ▼                                          ▼              ▼
              ┌──────────────────┐                    ┌─────────────────┐  ┌────────────┐
              │ lax build 自拼接 │                    │ VM::run → execute│  │ ast --disasm│
              │ → 独立可执行文件 │                    │ （逐指令分派）   │  │ 反汇编查看 │
              └──────────────────┘                    └────────┬────────┘  └────────────┘
                                                               │ 热点调用
                                                               ▼
                                                      ┌────────────────────┐
                                                      │ JitEngine → 本地代码│
                                                      │ （SLJIT 单后端，四架构）  │
                                                      └────────────────────┘
```

## 2. 编译管线

### 2.1 阶段划分

| 阶段 | 输入 → 输出 | 主要文件 | 职责 |
|------|------------|----------|------|
| 词法分析 | 源码文本 → `Token` 流 | `lexer.cpp` | 标识符、数字、字符串（含 f-string 分段）、运算符、缩进栈、注释 |
| 语法分析 | `Token` 流 → AST | `parser.cpp` | 递归下降，表达式优先级链，语句/类型/match 模式解析 |
| AST 构建 | AST 节点 | `ast.h/.cpp` | 节点基类、`Visitor` 双分发、`_fields` 反射、JSON dump |
| 作用域分析 | AST → 作用域树 | `compiler.cpp` | `Local/Cell/Free/Global/Builtin` 变量分类，闭包捕获分析 |
| 代码生成 | AST → 字节码 | `compiler.cpp` | 语句/表达式生成、跳转回填、行号表、import 预处理 |
| 优化 | IR → IR | `compiler.cpp` | 跳转链合并、常量/名字池去重（构建期完成） |
| 序列化（可选） | IR → 字节流 | `ir.cpp` | 二进制持久化，供打包与嵌入模式使用 |

### 2.2 编译入口

`Compiler::compileSource(src, sourceName)` 与 `Compiler::compileFile(path)` 是对外入口。流程为：

1. `Lexer::tokenize()` 产生 token；
2. `Parser::parseModule()` 产生 AST；
3. `buildCtxTree()` / `collectScopes()` / `resolveScope()` 建立函数上下文与作用域树；
4. `assignIRIndices()` 给函数/类分配 IR 索引；
5. `genFunction()` 逐函数生成字节码；
6. `optimize()` 做跳转链合并；
7. 返回 `IRProgram`。

`CompileOptions` 控制 import 查找目录、优化开关、文件读取回调与模块缓存。

## 3. IR 设计

`IRProgram` 是编译产物的数据结构，包含：

| 表 | 内容 |
|----|------|
| `consts` | 常量池：`None` / bool / int / double / string，构建时去重 |
| `names` | 名字池：全局变量名、属性名、关键字参数名 |
| `funcs` | 函数表：字节码、参数/局部/cell/free 数量、反射元数据、行号表 |
| `classes` | 类表：类体函数索引、标志（`CF_INTERFACE` / `CF_ENUM`）、接口列表、注解 |
| `modules` | 模块表：内置模块或文件模块入口函数 |
| `extensions` | 内嵌扩展（`.so` 字节） |
| `concepts` | 概念注册表 |
| `main_func` | 主模块函数索引 |

指令按用途分为：栈操作、常量/变量读写、属性/下标、调用/构造、容器构建、控制流、运算与比较、迭代与返回、生成器与断言、import、新特性（类型检查、通道、并发、await）等。每条指令的操作数编码由 `opInfo()` 描述，`decodeInsn()` 统一解码，供 VM、JIT 和反汇编共用。

序列化格式以 `LAXIR\0` 魔数开头，后跟版本与各表的长度前缀数据，详见 [IR 实现文档](Achieve/IR.md)。

## 4. 执行引擎

### 4.1 虚拟机

`VM::run(prog)` 建立主帧并调用 `execute()`。`execute(Frame&)` 是核心分派循环：

- 每帧持有 `locals`（局部变量槽）、`cells`、`derefs`、`stack`、`ip`、`module`、`gen`（生成器挂起态）、`defers`（延迟调用）；
- 指令从 `fn->code[frame.ip++]` 取出，操作数由 `rdU8/rdU16/rdU32/rdI32` 读取；
- 运算、比较、属性访问、下标等委托给 `obj.cpp` 中的通用函数；
- 调用由 `callValue` / `callFunction` 统一处理：绑定参数、建立新帧、处理生成器、触发 JIT；
- 异常经 `XError` / `RuntimeError` 抛出，`callStack`（`thread_local`）记录活动帧用于回溯；
- `OP_RETURN` 前按 LIFO 执行 `defer` 列表。

### 4.2 对象模型

运行时值 `Value` 是 16 字节的 tagged union：`tag`（`NONE/BOOL/INT/FLOAT/OBJ`）+ 8 字节载荷（bool / int64 / double / `Obj*`）。标量直接内联，对象通过侵入式引用计数管理。

`ObjType` 定义了 str、list、tuple、dict、set、range、func、class、instance、bound method、cell、generator、iterator、file、module、code、slice、pattern、regex match、exception、token、ast node、arg parser、channel、bytearray/bytes（`ByteArrayObj`，`uint8_t` 连续存储）等对象类型。容器方法以静态表形式注册（`obj.cpp`），属性访问走统一路径。

### 4.3 JIT

JIT 基于内嵌的 **SLJIT**（`third_party/sljit/`，BSD-2-Clause）。一套 `SljitAssembler` 实现覆盖 x86-64 / x86-32 / arm64 / arm32，不再有平台专属的手写汇编后端。

触发与缓存：

- `recordCall(fn)` 统计调用次数；**含向后跳转（循环）的函数首次调用即编译**，其余达到可配置阈值（默认 8，`--jit-threshold N` 可调）后编译；
- `jitSupports(fn)` 检查函数字节码是否落在可编译子集（含 `OP_CALL`/`OP_CALL_METHOD`/`OP_LOAD_GLOBAL`/`OP_STORE_GLOBAL`；不含 `CALL_EXPAND`、对象操作等）；
- 热路径通过 `resolve()` 的 `thread_local` 无锁缓存命中，未编译函数不碰互斥锁；
- `compileWithConsts()` 由 `SljitAssembler` 生成机器码，`sljit_generate_code()` 分配可执行内存，`JitEngine` 析构时统一释放；
- 生成的 `JitFn` 签名为 `int (*)(VM*, Frame*, Value*)`，返回 0 正常、1 错误、2 回退解释执行。

代码生成：

- 整数/浮点标量运算、比较走 SLJIT 内联快速路径（有符号比较用 `SLJIT_SIG_*`，浮点比较用 `SLJIT_ORDERED_*` 保证 NaN 语义与解释器一致）；
- 其余类型/对象操作通过 `lax_jit_binary` / `lax_jit_compare` 等 `extern "C"` 助手走慢速路径；
- 出错时通过 `frame->ip` 查行表生成与解释器一致的回溯；
- 32 位目标已启用 JIT：寄存器重映射 + 8 字节安全搬运 + 标量运算回退助手；仅含函数调用的函数回退解释器（ABI 交互保守处理）。goroutine 内、生成器函数同样禁用，保证正确性优先。

语义一致性由 `make test` 的「JIT 三模式一致性」保证：同一脚本在强制 JIT（`--jit-threshold 1`）、默认、禁用 JIT 下输出必须逐字节相同。审计细节见 [JIT-AUDIT.md](Achieve/JIT-AUDIT.md)。

## 5. 并发模型

| 特性 | 实现要点 |
|------|----------|
| `go` | `OP_GO` 在新线程调用目标函数，返回可 `join()` 的 Task 句柄（结构化并发） |
| `chan` | `ChanObj` 带缓冲队列与互斥量/条件变量，支持阻塞 `send/recv` 与非阻塞 `try_send/try_recv` |
| `select` | 编译为对多个通道的 `try_recv/try_send` 轮询 |
| `await` | `OP_AWAIT` 驱动生成器执行到完成，取最后一个 `yield` 值；非生成器直接返回 |
| `defer` | 调用与参数压入当前帧的 `defers`，`OP_RETURN` 时逆序执行 |

线程安全方面（经 TSAN 验证无 data race）：对象引用计数为原子操作；`callStack` 与 `inGoroutine` 为 `thread_local`；`ModuleObj.attrs` 与 `JitEngine` 状态均加锁保护；模块加载使用 `modMutex`；用户级共享可变状态通过 `Lock()` 同步原语显式保护。

## 6. 模块与扩展

### 6.1 模块

`import` 在编译期解析为 `IRModuleEntry`：内置模块（`IRMOD_BUILTIN`）在运行时由 `createBuiltinModule()` 惰性创建并缓存；文件模块（`IRMOD_FILE`）编译为独立入口函数，运行时执行其模块函数得到 `ModuleObj`。模块缓存防止循环导入。

`createBuiltinModule()` 开头调用扩展钩子 `createExtendedModule()`（`stdlib.cpp`），优先提供 23 个满血标准库模块（与内核模块 `sys`/`argparse`/`ast`/`tokenize`/`re` 合计 28 个可导入模块）；其中 json / hashlib / base64 / binascii 由 header-only 单文件库（nlohmann/json、自写 xhash）实现，其余由 C++17 标准库包装。类式对象（哈希对象、Path、Counter/deque）复用 `InstanceObj` + 闭包捕获状态实现，不新增 ObjType，因此与 JIT 完全解耦。详见 [标准库实现](Achieve/STDLIB.md)。

### 6.2 扩展 ABI

扩展为动态库，导出 `extern "C" void lax_extension_register(LaxVM*)`，通过 `lax_register_function()` 注册全局函数或模块函数。ABI 提供 `LaxValue` 的构造与读取函数，屏蔽内部 `Value` 布局。详见 [扩展 ABI 文档](api/EXTENSION.md) 与 [打包与扩展实现](Achieve/PACKAGING.md)。

## 7. 打包格式

`lax build file.x -o out` 的产物布局：

```
┌──────────────────────────────────┐
│ lax 自身可执行文件（VM + JIT +  │
│ 内置函数 + 标准库）               │
├──────────────────────────────────┤
│ 序列化 IR（serializeIR 输出）     │
├──────────────────────────────────┤
│ "LAXTRAIL"（8 字节魔数）          │
├──────────────────────────────────┤
│ u64 IR 长度（8 字节）             │
└──────────────────────────────────┘
```

启动时 `main()` 通过 `/proc/self/exe` 读取自身，检查尾部 16 字节的 `LAXTRAIL` 魔数；若存在则反序列化 IR 并直接运行，跳过 CLI 解析。这就是独立可执行文件的原理。

## 8. 模块依赖图

```
common.h ──▶ lexer.h ──▶ parser.h ──▶ ast.h
    │                                    │
    └──▶ value.h ◀── obj.h ◀── ir.h ◀────┘
                        │        │
                        │        ├──▶ compiler.h（AST → IR）
                        │        │
                        ▼        ▼
                     vm.h ──▶ jit.h ──▶ jit_sljit.cpp ──▶ sljit/
                        │
                        ├──▶ builtins.cpp
                        ├──▶ ext_api.cpp
                        └──▶ main.cpp
```

- `common.h`：基础类型、错误、格式化
- `value.h` / `obj.h`：运行时值与对象
- `ir.h`：字节码与程序结构
- `lexer/parser/ast`：前端
- `compiler`：中端
- `vm/jit/jit_sljit.cpp`：SLJIT 单后端（third_party/sljit/）
- `builtins/ext_api/main`：外围设施
