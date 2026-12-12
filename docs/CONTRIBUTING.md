# 贡献者文档

本文档面向 x-lang 的维护者与贡献者，说明开发环境、构建测试流程、代码组织与添加特性的方法。使用者请先阅读 [文档中心](README.md)。

## 1. 开发环境

- 编译器：支持 C++17 的 `g++`（`clang++` 亦可，需设置 `CXX`）
- 构建工具：`make`
- 平台：Linux（代码使用 `dlopen`、`mmap`、`/proc/self/exe` 等 POSIX 接口）
- 可选：交叉编译器（用于构建其他架构的 `xen` 与扩展）

构建命令：

```bash
make                      # 默认 -O2 -std=c++17
make CXX=clang++          # 使用 clang++
make clean && make        # 全量重建
```

`Makefile` 会把 `src/*.cpp` 编译为 `build/*.o`，并生成依赖文件 `build/*.d`（自动追踪头文件改动）。链接参数为 `-ldl -lm -rdynamic`。

## 2. 测试

```bash
# 一键跑全量（含 C++ 单元测试 + 功能测试 + JIT/解释器三模式一致性）
make test

# 分档门禁
make test-unit   # 仅 C++ 单元测试
make test-asan   # ASAN + UBSan（内存/未定义行为）
make test-san    # TSAN（线程安全，需重新编译）

# 单独跑某个功能测试
./build/native/xen run tests/exceptions.x

# 语法冒烟测试（解析覆盖用，含故意未定义的名字，不用于通过性判断）
./build/native/xen ast tests/smoke.x          # 输出 AST JSON
./build/native/xen ast tests/smoke.x --disasm # 输出 IR 反汇编

# 调试选项
./build/native/xen run --trace tests/full_test.x
LAX_JIT_TRACE=1 ./build/native/xen run tests/full_test.x
LAX_JIT_DUMP=1 ./build/native/xen run tests/full_test.x    # JIT 编译诊断
LAX_SAMPLE=1 ./build/native/xen run tests/full_test.x      # 1ms 采样剖析
LAX_JIT_DENY=OP_LOAD_ATTR ./build/native/xen run tests/jit_semantics.x  # 二分定位
```

新增测试请放在 `tests/` 下，并在提交前用上述命令验证。改性能相关代码时跑
`bench/`（见 [性能记录](PERF.md)）；改 `raise`/`except`、调用约定或 JIT 时，
JIT 三模式一致性比对是硬性门禁。

## 3. 代码组织与职责

| 文件 | 职责 |
|------|------|
| `src/lexer.{h,cpp}` | 词法：`Token`、关键字表、数字/字符串解析、缩进栈 |
| `src/parser.{h,cpp}` | 递归下降：语句/表达式/类型/模式解析 |
| `src/ast.{h,cpp}` | AST 节点、Visitor、反射字段、JSON dump |
| `src/compiler.{h,cpp}` | 作用域/闭包分析、字节码生成、import、推导式、优化 |
| `src/ir.{h,cpp}` | `Op` 枚举、IR 数据结构、序列化、反汇编 |
| `src/value.h` | `Value` tagged union、控制流哨兵与 `ObjType` |
| `src/obj.{h,cpp}` | 对象结构、引用计数、隐藏类、字典/全局表、内建类型方法、运算与索引 |
| `src/vm.{h,cpp}` | `Frame`、`execute()` 主循环、调用链、异常传播、生成器、模块 |
| `src/jit.{h,cpp}` | `JitEngine`、支持性检查、IC 结构、慢速路径辅助函数 |
| `src/jit_sljit.cpp` | 唯一 JIT 后端：基于 SLJIT 的 `Assembler` 实现（全架构） |
| `src/alloc.cpp` | 小对象分配器（mmap 区域 + 尺寸类空闲链表） |
| `src/builtins.cpp` | 内置函数与基础内置模块注册 |
| `src/stdlib.cpp` | 满血标准库模块（json/hashlib/pathlib/…） |
| `src/sampler.cpp` | `LAX_SAMPLE=1` 的 PC 采样剖析器 |
| `src/ext_api.cpp`、`abi.h` | 扩展 ABI |
| `src/main.cpp` | CLI 与打包逻辑 |

架构细节见 [架构文档](ARCHITECTURE.md)。

## 4. 开发约定

- 所有实现位于 `namespace lax`；对外 C 接口位于 `extern "C"`。
- 语言级错误用 `XError`（带文件/行/列），运行时错误用 `RuntimeError`。
- **x-lang 异常不用 C++ `throw` 跨帧传播**：本帧找不到 handler 时写进
  `VM::pendingExc` 并返回 `excMark()` 哨兵，由上一层帧接着找 handler；
  只有穿过 C++ 助手（`callValue`）时才转回 `throw RaisedException`。
  新增任何调用链上的传播点都必须检查 `isExcMark()`，漏掉一处就会把哨兵
  当成普通 `Value` 传进用户代码（见 [VM 实现](Achieve/VM.md) §8.1）。
- 字符串拼接使用 `strfmt()`；AST/IR 的字段列表与访问通过宏统一定义，避免遗漏。
- 新指令必须同步更新：
  1. `ir.h` 的 `Op` 枚举；
  2. `ir.cpp` 的 `opInfo()` 与 `decodeInsn()`；
  3. `vm.cpp` 的 `execute()` 分派；
  4. `ir.cpp` 的 `disassemble()`；
  5. `jit.cpp` 的 `jitSupports()`（若不支持则明确排除）；
  6. 序列化 `serializeIR()` / `deserializeIR()`（若引入新字段）。
- 二进制格式变更必须递增 `serializeIR()` 中的版本号，并保证向后兼容或明确不兼容。

## 5. 添加语言特性的流程

以添加一条新语句为例：

1. **词法**：若引入新关键字，加入 `lexer.cpp` 的 `KEYWORDS`；新运算符加入 `readOperator()`。
2. **AST**：在 `ast.h` 的 `LAX_AST_NODES` 宏中声明节点，定义字段、`fields()`、`fieldTypes()`、`getField/setField`，并在 `ast.cpp` 中实现 `dump/repr` 支持。
3. **语法**：在 `parser.h` 声明解析函数，在 `parser.cpp` 实现，并接入 `parseStatement()` 或表达式优先级链。
4. **语义**：在 `compiler.cpp` 的 `genStmt()` / `genExpr()` 中加入代码生成；涉及变量作用域时更新 `Scope` 解析；涉及循环控制时更新 `LoopCtx`。
5. **IR**：按上文“新指令清单”同步更新。
6. **运行时**：在 `vm.cpp` 实现指令语义；需要对象支持时在 `obj.h/.cpp` 增加对象类型与方法。
7. **JIT**：若该指令出现在可编译函数中，需在 `jitSupports()` 中排除或实现后端原语。
8. **文档**：更新 [特性总览](FEATURES.md)、[API 文档](api/README.md)；实现细节写入 [实现文档](Achieve/README.md)。
9. **测试**：添加 `.x` 测试脚本并验证。

## 6. 添加内置函数或模块

- 全局函数：在 `builtins.cpp` 的 `registerBuiltins()` 中用 `vm.registerBuiltin("name", lambda)` 注册。
- 内置模块：在 `createBuiltinModule()` 中按模块名创建 `ModuleObj`，用 `registerBuiltinInModule()` 注册函数；若新增模块名，还需更新 `compiler.cpp` 的 `isBuiltinModuleName()`。
- 内建类型方法：在 `obj.cpp` 对应类型的方法表中添加 `NativeMethod`。

## 7. 扩展与平台适配

- 扩展 ABI 见 [扩展 ABI 文档](api/EXTENSION.md)；示例见 `extensions/demo.cpp`。
- 新增 JIT 平台优先在 SLJIT 上游确认支持；本仓库在 `src/jit_sljit.cpp` 中按 `NATIVE64` 区分 32/64 位寄存器分配与值搬运策略；新增架构只需确认 SLJIT 上游支持并按需扩展该分支。不要把 `Assembler` 拆回多份手写汇编后端。
- 交叉编译时，`main.cpp` 的 `compileExtension()` 会按目标平台选择 `aarch64-linux-gnu-g++` 等编译器。

## 8. 文档规范

- `docs/api/` 只描述**对外接口**：签名、参数、返回值、行为、示例；不要写内部实现。
- `docs/Achieve/` 描述**具体实现**：数据结构、算法、设计取舍。
- 新增特性时两处都要更新，保持接口与实现文档分离。
- 性能相关的改动（基准数据、优化记录、与 CPython 的对照）写入 [性能记录](PERF.md)。
- 改到异常传播、调用约定、JIT 时，同步检查 [VM 实现](Achieve/VM.md) §8、
  [JIT 实现](Achieve/JIT.md) §5.1、[对象模型实现](Achieve/OBJECTS.md) §1 的哨兵说明。

## 9. 提交规范

提交信息简述变更内容，例如：

```
x-lang: 新增 switch 语句支持
x-lang: 修复闭包变量捕获的引用计数问题
perf(vm,jit): raise 传播改为跨帧状态位 + 显式回退
docs: 补充并发实现文档
```

提交前确认：

```bash
git status --short
make
make test
./build/native/xen run tests/full_test.x
```
