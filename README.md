# x-lang

**x-lang** 是一门 Python 风格、图灵完备的脚本语言。本项目（`lax`）是它的完整实现：一个用 C++17 编写的编译器与运行时，包含词法分析、语法分析、AST、字节码编译器、寄存器/栈式混合 IR、虚拟机、四平台 JIT、标准库、C/C++ 扩展 ABI，以及将脚本打包为独立可执行文件的能力。

整个运行时不依赖第三方库，仅使用 C++ 标准库与 POSIX 接口（`dlopen`、`mmap`），编译产物为单个可执行文件 `build/lax`。

## 特性速览

- **语法**：缩进块、`if/elif/else`、`for/while`、`break/continue`（含标签 break）、`match/case` 模式匹配、`switch/case`、列表/字典/集合推导式、`lambda`、闭包、生成器、`global/nonlocal`、装饰器。
- **类型**：`class`（继承）、`interface`（`implements` 编译期检查）、`enum`、类型注解与泛型、`as` / `satisfies` / `instanceof` / `typeof` / `!`、联合与可选类型、`concept`、`constexpr`、运算符重载。
- **并发**：`async/await` 协程、`go` goroutine（返回可 `join()` 的 Task 句柄）、`chan` 通道、`select` 非阻塞收发、`defer` 延迟执行、`Lock()` 同步原语。
- **标准库**：约 50 个内置函数与类型，10 个内置模块（`os`、`sys`、`math`、`json`、`time`、`random`、`re`、`argparse`、`ast`、`tokenize`）。
- **执行引擎**：栈式 VM + 热点函数 JIT，支持 x86-64、x86-32、arm64、arm32 四种架构。
- **工程能力**：IR 可序列化为二进制，`lax build` 将 VM 自身与 IR 拼接为独立可执行文件；支持 C/C++ 动态扩展并在打包时内嵌。

完整清单见 [特性总览](docs/FEATURES.md)。

## 快速开始

```bash
# 构建（需要 g++ 与 make，C++17）
make

# 查看版本与帮助
./build/lax version
./build/lax help

# 运行脚本


# 查看 AST（JSON）或 IR 反汇编
./build/lax ast tests/smoke.x
./build/lax ast tests/smoke.x --disasm

# 打包为独立可执行文件
./build/lax build /tmp/hello.x -o /tmp/hello
/tmp/hello
```

一个最小示例：

```python
# hello.x
def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)

print(fib(10))   # 输出 55
```



```bash
./build/lax run hello.x          # 解释执行（含 JIT）
./build/lax build hello.x -o hello
./hello                          # 独立运行，无需 lax
```

## 命令行接口

| 命令                                          | 作用                   |
| ------------------------------------------- | -------------------- |
| `lax run <file.x> [args...]`                | 编译并执行（VM + JIT）      |
| `lax ast <file.x> [--disasm]`               | 输出 AST（JSON）或 IR 反汇编 |
| `lax build <file.x> [-o out] [--ext e.cpp]` | 打包为独立可执行文件           |
| `lax version`                               | 版本与平台信息              |

`run` 常用选项：`--no-opt`（关闭编译优化）、`--no-jit` / `--jit`、`--trace`（执行跟踪）、`--ext <so>`（加载扩展）。详细接口见 [CLI 文档](docs/api/CLI.md)。

## 项目结构

```
x-lang/
├── Makefile               # 构建脚本：src/*.cpp → build/*.o → build/lax
├── src/
│   ├── common.h           # 基础定义、错误类型、工具函数
│   ├── lexer.{h,cpp}      # 词法分析
│   ├── parser.{h,cpp}     # 递归下降语法分析
│   ├── ast.{h,cpp}        # AST 节点体系、Visitor、JSON dump
│   ├── compiler.{h,cpp}   # 作用域分析、闭包分析、代码生成、优化
│   ├── ir.{h,cpp}         # 指令集、IR 数据结构、序列化、反汇编
│   ├── value.h            # 运行时值表示（tagged union）
│   ├── obj.{h,cpp}        # 对象模型、内建类型方法
│   ├── vm.{h,cpp}         # 虚拟机主循环、调用、模块、生成器
│   ├── jit.{h,cpp}        # JIT 引擎框架、慢速路径辅助函数
│   ├── jit_backends.cpp   # x86-64 汇编后端
│   ├── jit_backends2.cpp  # x86-32 / arm64 / arm32 汇编后端
│   ├── builtins.cpp       # 内置函数与内置模块
│   ├── ext_api.cpp        # 扩展 ABI（C 接口 + dlopen）
│   ├── abi.h              # 对外暴露的扩展头文件
│   └── main.cpp           # CLI 入口与打包逻辑
├── tests/                 # .x 测试脚本与 C++ 单元测试
├── extensions/demo.cpp    # C++ 扩展示例（mathx 模块）
├── docs/                  # 文档中心
│   ├── FEATURES.md        # 特性总览
│   ├── ARCHITECTURE.md    # 架构文档
│   ├── CONTRIBUTING.md    # 贡献者文档
│   ├── api/               # API 接口文档（只描述接口与用法）
│   └── Achieve/           # API 实现文档（具体设计与实现）
└── build/                 # 编译产物（lax、.o、.d）
```

## 文档

| 文档                               | 说明              |
| -------------------------------- | --------------- |
| [文档中心](docs/README.md)           | 文档导航与阅读路线       |
| [特性总览](docs/FEATURES.md)         | 语言与运行时能力全景      |
| [架构文档](docs/ARCHITECTURE.md)     | 编译管线、执行引擎、模块关系  |
| [API 总览](docs/api/README.md)     | 全部对外接口索引        |
| [实现文档总览](docs/Achieve/README.md) | 各模块的具体实现说明      |
| [贡献者文档](docs/CONTRIBUTING.md)    | 构建、测试、开发约定与扩展指南 |

## 测试

```bash
make test        # 完整测试：单元测试 + 功能测试 + JIT/解释器一致性
make test-unit   # 仅 C++ 单元测试
make test-san    # TSAN 线程安全检测（需重新编译）
```

单独运行某个 `.x` 脚本：

```bash
./build/lax run tests/new_features.x      # 新特性
./build/lax run tests/advanced_features.x # 高级特性
./build/lax run tests/full_test.x         # 综合测试
./build/lax run tests/regression.x        # 可靠性回归（并发/类型/JIT）
./build/lax run tests/smoke.x             # 全语法冒烟测试（解析用，含未定义名）
```

`tests/smoke.x` 用于覆盖语法解析，其中故意保留了未定义标识符，不适合作为运行时通过性测试。

## 并发速览

```python
t = go worker(10)      # go 返回 Task 句柄，可等待
t.join()               # 等待完成并取返回值

ch = make(chan int, 4) # 带缓冲通道
ch <- 42
v = <-ch

lock = Lock()          # 保护跨线程共享的可变状态
lock.acquire()
# ... 修改共享数据 ...
lock.release()
```
