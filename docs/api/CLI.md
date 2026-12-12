# 命令行接口

`lax` 是 x-lang 的编译器与运行时入口。一般用法：

```bash
lax <command> [options] [arguments]
```

不带参数或输入 `lax help` / `lax -h` 会打印用法说明。

## 命令总览

| 命令 | 作用 |
|------|------|
| `lax run <file.x> [args...]` | 编译并运行脚本（VM + JIT） |
| `lax ast <file.x> [--disasm]` | 输出 AST（JSON）或 IR 反汇编 |
| `lax build <file.x> [-o out]` | 打包为独立可执行文件 |
| `lax version` | 打印版本、构建 commit 与支持的 JIT 平台 |

## 1. `lax run`

```bash
lax run <file.x> [--ext <so>] [--no-opt] [--no-jit | --jit] [--trace] [--] [args...]
```

**参数**

| 参数 | 说明 |
|------|------|
| `<file.x>` | 要运行的脚本路径（第一个非选项参数） |
| `--ext <so>` | 加载 C/C++ 扩展动态库，可多次指定；等价于脚本中的 `import` 前置注册 |
| `--no-opt` | 关闭编译优化 |
| `--no-jit` | 禁用 JIT，纯解释执行 |
| `--jit` | 强制启用 JIT（默认启用） |
| `--trace` | 打开执行跟踪，打印指令级信息到 stderr |
| `--` | 之后的全部参数作为程序参数，不再解析为选项 |
| `args...` | 传给程序的参数，脚本内可通过 `from sys import argv` 访问 |

**行为**

1. 编译目标文件（含其 `import` 的文件模块）为 `IRProgram`；
2. 加载 `--ext` 指定的扩展与脚本中内嵌的扩展；
3. 由 VM 执行主模块；
4. 编译错误打印 `编译错误: ...` 并返回 1；运行时错误打印 `运行时错误: ...` 与调用回溯并返回 1。

**示例**

```bash
lax run tests/full_test.x
lax run app.x --port 8080          # --port 作为程序参数传入
lax run app.x --ext ./mathx.so     # 加载扩展
lax run --no-jit app.x             # 对照 JIT 问题
```

## 2. `lax ast`

```bash
lax ast <file.x> [--disasm]
```

**参数**

| 参数 | 说明 |
|------|------|
| `--disasm` | 输出 IR 反汇编而非 AST |

**行为**

- 默认模式：对源码做词法与语法分析，输出 AST 的 JSON 表示（含节点类名、行号、字段）。
- `--disasm` 模式：完整编译为 IR，输出人类可读的字节码清单（常量/名字/函数/类数量、每个函数的指令序列与跳转目标）。

**示例**

```bash
lax ast tests/smoke.x
lax ast tests/smoke.x --disasm
```

输出示例（反汇编）：

```text
; lax IR disassembly — hello.x
; constants: 3, names: 3, funcs: 2, classes: 0

func[0] <module> (params=0, locals=0, cells=0, free=0, module)
     0: MAKE_FUNCTION func=1 defaults=0 free=0
     9: STORE_GLOBAL fib (0)
```

## 3. `lax build`

```bash
lax build <file.x> [-o <out>] [--ext <e.cpp>] [--no-opt] [--] [args...]
```

**参数**

| 参数 | 说明 |
|------|------|
| `<file.x>` | 入口脚本 |
| `-o <out>` | 输出路径；默认去掉 `.x` 后缀 |
| `--ext <e.cpp>` | 把 C/C++ 扩展源码编译为 `.so` 并内嵌进产物，可多次指定 |
| `--no-opt` | 关闭编译优化 |
| `args...` | 预留的启动参数 |

**行为**

1. 编译脚本为 IR；
2. 对每个 `--ext`，用与当前 lax 目标平台匹配的 C++ 编译器生成 `.so`，写入 IR 的扩展表；
3. 序列化 IR；
4. 读取 lax 自身二进制，依次写入「自身 + IR + `LAXTRAIL` 魔数 + IR 长度」，设置可执行权限。

**输出**

```text
已构建 hello（IR 364 字节，函数 2，常量 3）
```

产物可直接运行，启动时会检测自身尾部的 `LAXTRAIL` 标记，反序列化 IR 并进入执行，无需安装 lax 或保留源码。

**示例**

```bash
lax build hello.x -o hello
./hello

lax build app.x --ext extensions/demo.cpp -o app   # 内嵌 mathx 模块
```

## 4. `lax version`

```text
x-lang 1.0.0 (lax)
构建: 926e1da (2026-12-10T12:14:36Z)
VM + JIT (x86-64/x86-32/arm64/arm32)
```

第二行是编译时注入的源码 commit 与 UTC 构建时间（`make` 从 `git rev-parse` 取），用来快速判断「跑的是不是最新代码」：改完源码忘了 `make`、或者 `build/native/lax` 与 `~/.local/bin/lax` 不是同一个文件时，这一行会立刻暴露。

## 环境变量

| 变量 | 作用 |
|------|------|
| `LAX_JIT_TRACE=1` | 打印 JIT 函数调用跟踪（参数列表） |
| `LAX_JIT_STATS=1` | 打印哪些函数编译成功/失败及原因（编译期一次性输出） |
| `LAX_JIT_DUMP=1` | 打印每个函数的 `maxStack`、生成代码长度、未绑定标签等 |
| `LAX_JIT_DENY=OP_XXX,OP_YYY` | 让指定指令不进 JIT，用于二分定位「JIT 与解释器结果不一致」 |
| `LAX_SAMPLE=1` | 1ms 一次 `SIGPROF` 采 PC，退出时按符号聚合打印自身时间占比 |
| `LAX_PROF=1` | 按函数统计解释执行的指令数与指令频次（JIT 帧不计） |

## 退出码

| 码 | 含义 |
|----|------|
| 0 | 成功 |
| 1 | 编译错误、运行时错误或扩展加载失败 |
| 2 | 命令行用法错误（缺少参数、未知命令） |

## 实现说明

命令行的具体处理逻辑见 [打包与扩展实现](../Achieve/PACKAGING.md)。
