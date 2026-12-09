# 交叉编译工具链（crosstool-NG）

x-lang 的 JIT 后端基于 [SLJIT](https://github.com/zherczeg/sljit)，它通过编译期宏
自动选择目标架构后端，因此**交叉编译不需要手工改任何代码**——只需要一个能生成
目标平台机器码的 C++ 编译器。

本文说明如何获得这样的编译器，以及在三种目标平台（`arm` / `arm64` / `x86-32`）
上构建与验证。

---

## 1. 最快路径：用系统包管理器

绝大多数情况下**不需要 crosstool-NG**。发行版仓库里的交叉编译器足够了：

```sh
# Debian / Ubuntu
sudo apt install g++-aarch64-linux-gnu      # → make arm64
sudo apt install g++-arm-linux-gnueabihf    # → make arm
sudo apt install g++-i686-linux-gnu         # → make x86-32

# Fedora
sudo dnf install gcc-c++-aarch64-linux-gnu
```

然后：

```sh
make arm64      # 等价于 make TARGET=arm64 CROSS=aarch64-linux-gnu-
make arm
make x86-32
```

`Makefile` 已为每个目标内置默认工具链前缀，通常不必显式传 `CROSS`。

自定义前缀（例如工具链在非标准路径）：

```sh
make arm64 CROSS=/opt/gcc-arm-13/bin/aarch64-none-linux-gnu-
```

---

## 2. 需要自己造工具链时：crosstool-NG

以下情况才需要 crosstool-NG：

- 目标 CPU 不在发行版交叉编译器的支持范围内（如特定的 `-march`/`-mfpu` 组合）
- 需要控制 glibc 版本（目标板子上是较老的发行版）
- 需要静态工具链或 musl
- 发行版不提供交叉编译器

### 2.1 安装 crosstool-NG

```sh
git clone https://github.com/crosstool-ng/crosstool-ng "$HOME/.x-lang/crosstool-ng"
cd "$HOME/.x-lang/crosstool-ng"
./bootstrap
./configure --prefix="$HOME/.local"
make -j"$(nproc)"
make install
export PATH="$HOME/.local/bin:$PATH"
ct-ng version
```

crosstool-NG 自身还依赖：`gperf`、`bison`、`flex`、`texinfo`、`help2man`、
`libncurses-dev`、`python3`。

### 2.2 用仓库脚本构建

```sh
make crosstool TARGET=arm64
make crosstool TARGET=arm
make crosstool TARGET=x86-32
```

脚本 `crosstool/build-toolchain.sh` 做三件事：

1. 检测 `ct-ng`（`PATH` 或 `$CROSSTOOL_DIR`）
2. 按目标平台生成 `.config`（`armv7-a + vfpv3-d16 + hard-float` / `armv8-a` / `i686`）
3. `ct-ng build` 后把产物装到 `$TOOLCHAIN_DIR/<target>`

默认路径：

| 变量 | 默认值 | 含义 |
|---|---|---|
| `CROSSTOOL_DIR` | `~/.x-lang/crosstool-ng` | crosstool-NG 源码/安装目录 |
| `TOOLCHAIN_DIR`  | `~/.x-lang/toolchains` | 工具链输出目录 |
| `BUILD_ROOT`     | `~/.x-lang/crosstool-build` | 构建中间产物与日志 |

**首次构建耗时 30 分钟到 2 小时，占用约 5 GB 磁盘**——它要从源码编译
binutils、gcc（两遍）、glibc、linux 头文件。

构建完成后：

```sh
make arm64 CROSS="$HOME/.x-lang/toolchains/arm64/bin/aarch64-unknown-linux-gnu-"
```

### 2.3 目标平台参数

| TARGET | triple | 架构参数 | 典型硬件 |
|---|---|---|---|
| `arm` | `arm-unknown-linux-gnueabihf` | `-marm -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard` | 树莓派 2、Cortex-A7/A15 |
| `arm64` | `aarch64-unknown-linux-gnu` | `-march=armv8-a` | 树莓派 3/4/5、ARM 服务器 |
| `x86-32` | `i686-unknown-linux-gnu` | `-m32` | 32 位 x86 |

---

## 3. JIT 在非 x86-64 平台上的行为

这是**需要明确知道**的一点：

| 目标 | JIT | 说明 |
|---|---|---|
| `x86-64`（native） | ✅ 启用 | SLJIT x86-64 后端，13 个通用寄存器够用 |
| `arm64` | ✅ 启用 | SLJIT ARM64 后端，26 个寄存器，余量充裕 |
| `arm`（32 位） | ❌ 自动禁用 | 见下 |
| `x86-32` | ❌ 自动禁用 | 见下 |

32 位目标上 `createAssembler()` 返回 `nullptr`，JIT 自动降级为**纯解释器**。
原因有两个，都不是配置问题：

1. **字长不匹配**：`Value` 的整数载荷是 `int64_t`，而 32 位目标上 `sljit_sw`
   只有 32 位。加载/运算会被截断，无法与解释器语义保持一致。
   语言的整数语义是 64 位的（`9223372036854775807` 是合法字面量），
   用 32 位寄存器实现必然出错。
2. **寄存器不够**：本后端需要 7 个 scratch + 6 个 saved = 13 个通用寄存器，
   而 SLJIT 在 x86-32 与 arm32 上都只提供 12 个。

降级是**无声且安全**的：程序功能完全正确，只是没有 JIT 加速。
解释器本身是完整的（全部 82 个 opcode 都实现），因此 32 位平台可用，
只是性能等同于解释执行。

> 如果将来需要 32 位 JIT，正确做法是让 64 位整数走"寄存器对"（lo/hi 两个
> 32 位寄存器）建模，而不是直接用 `sljit_sw`。这是一次较大的后端重写。

---

## 4. 验证交叉编译产物

没有目标硬件时，最实用的验证方式是 qemu-user：

```sh
# arm64
sudo apt install qemu-user-static
qemu-aarch64-static -L /usr/aarch64-linux-gnu ./build/arm64/lax run tests/regression.x

# arm（32 位，无 JIT）
qemu-arm-static -L /usr/arm-linux-gnueabihf ./build/arm/lax run tests/regression.x

# x86-32
./build/x86-32/lax run tests/regression.x
```

判据：输出 `REGRESSION PASSED`。32 位平台上 JIT 被禁用，跑的就是解释器路径。

检查某个构建是否真的启用了 JIT：

```sh
LAX_JIT_DUMP=1 ./build/arm64/lax run tests/regression.x 2>&1 | grep 生成
```

有 `[sljit] 生成 N 字节机器码` 输出即为启用；32 位平台上该输出为空。

---

## 5. 常见问题

**`ct-ng: command not found`**
→ 没装 crosstool-NG。若只是想交叉编译，用第 1 节的系统包管理器方案。

**`arm-linux-gnueabihf-g++: not found`**
→ 装 `g++-arm-linux-gnueabihf`，或显式传 `CROSS=`。

**链接时报 `cannot find -lstdc++`**
→ 工具链缺少 C++ 支持。crosstool-NG 要在配置里开 `CT_CC_LANG_CXX=y`
（本仓库脚本已默认开启）。

**32 位构建能跑但比 x86-64 慢很多**
→ 预期行为：JIT 在 32 位目标上被禁用（见第 3 节）。

**交叉编译时 `sljitLir.c` 报架构相关错误**
→ 确认 `third_party/sljit/` 完整（`sljitLir.c`、`sljitLir.h`、
`sljitConfig.h`、`sljitConfigInternal.h`、各 `sljitNative*.c` 都在）。
SLJIT 靠 `#include` 引入对应后端，缺一个文件就会在特定架构上失败。
