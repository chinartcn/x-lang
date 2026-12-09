#!/bin/sh
# build-toolchain.sh —— 用 crosstool-NG 构建 x-lang 的交叉编译工具链
#
# 用法：
#   sh crosstool/build-toolchain.sh                 # 构建 $TARGET（默认 arm64）
#   TARGET=arm      sh crosstool/build-toolchain.sh
#   TARGET=arm64    sh crosstool/build-toolchain.sh
#   TARGET=x86-32   sh crosstool/build-toolchain.sh
#   CROSSTOOL_DIR=... TOOLCHAIN_DIR=... sh crosstool/build-toolchain.sh
#
# 产物：$TOOLCHAIN_DIR/<target>/bin/<tuple>-g++，可直接用于
#   make arm64 CROSS=/path/to/bin/aarch64-unknown-linux-gnu-
#
# 设计说明
# ────────
# crosstool-NG 本身是"工具链构建器"，不是工具链。它从源码（binutils / gcc /
# glibc / linux 头文件）逐层构建，因此**首次构建耗时很长**（视机器 30 分钟
# 到 2 小时），且需要 ~5GB 磁盘。本脚本只做三件事：
#
#   1. 检测 crosstool-NG 是否可用（PATH 里的 ct-ng，或 $CROSSTOOL_DIR 源码树）
#   2. 按目标平台生成 `.config`（defconfig），只保留静态编译所需的选项
#   3. 调 ct-ng build，把产物装到 $TOOLCHAIN_DIR/<target>
#
# 若本机已装了系统交叉编译器（如 apt install g++-aarch64-linux-gnu），
# 完全不需要本脚本，直接 `make arm64 CROSS=aarch64-linux-gnu-` 即可。

set -eu

TARGET="${TARGET:-arm64}"
CROSSTOOL_DIR="${CROSSTOOL_DIR:-$HOME/.x-lang/crosstool-ng}"
TOOLCHAIN_DIR="${TOOLCHAIN_DIR:-$HOME/.x-lang/toolchains}"
BUILD_ROOT="${BUILD_ROOT:-$HOME/.x-lang/crosstool-build}"

# ---------------------------------------------------------------- 目标映射
#
# tuple 是 gcc 的 target triple；CT_ARCH 是 crosstool-NG 的架构名。
# 浮点/ABI 选项决定生成的代码能否在常见的 ARM 板子上跑：
#   armv7-a + vfpv3-d16 + hard-float  → 树莓派 2/3（32 位模式）、大多数 Cortex-A
#   armv8-a（AArch64）                → 树莓派 3/4/5、现代服务器
case "$TARGET" in
    arm)
        TRIPLE="arm-unknown-linux-gnueabihf"
        CT_ARCH_ARM=y;          CT_ARCH_ARCH="armv7-a"
        CT_ARCH_FPU="vfpv3-d16"; CT_ARCH_FLOAT_HW=y
        ;;
    arm64)
        TRIPLE="aarch64-unknown-linux-gnu"
        CT_ARCH_ARM=y;          CT_ARCH_64=y
        CT_ARCH_ARCH="armv8-a"
        ;;
    x86-32)
        TRIPLE="i686-unknown-linux-gnu"
        CT_ARCH_X86=y;          CT_ARCH_32=y
        ;;
    native)
        echo "错误: native 不需要交叉工具链，直接 make 即可" >&2
        exit 1
        ;;
    *)
        echo "错误: 未知 TARGET=$TARGET（可选 arm / arm64 / x86-32）" >&2
        exit 1
        ;;
esac

OUT_DIR="$TOOLCHAIN_DIR/$TARGET"
CROSS_PREFIX="$OUT_DIR/bin/$TRIPLE-"

# ---------------------------------------------------------------- 已有产物？
if [ -x "${CROSS_PREFIX}g++" ]; then
    echo "==> 工具链已存在: ${CROSS_PREFIX}g++"
    echo "    直接使用: make $TARGET CROSS=$CROSS_PREFIX"
    exit 0
fi

# ---------------------------------------------------------------- 找 ct-ng
find_ctng() {
    if command -v ct-ng >/dev/null 2>&1; then
        command -v ct-ng
        return 0
    fi
    if [ -x "$CROSSTOOL_DIR/ct-ng" ]; then
        echo "$CROSSTOOL_DIR/ct-ng"
        return 0
    fi
    return 1
}

CTNG="$(find_ctng || true)"
if [ -z "$CTNG" ]; then
    cat >&2 <<EOF
错误: 找不到 crosstool-NG（ct-ng）。

三种选择，任选其一：

  A. 用系统包管理器装交叉编译器（最省事，推荐）
       Debian/Ubuntu:
         sudo apt install g++-aarch64-linux-gnu      # → make arm64
         sudo apt install g++-arm-linux-gnueabihf    # → make arm
         sudo apt install g++-i686-linux-gnu         # → make x86-32
       Fedora:
         sudo dnf install gcc-c++-aarch64-linux-gnu
       装好后直接:  make $TARGET CROSS=aarch64-linux-gnu-
       （Makefile 已内置各目标的默认前缀，多数情况连 CROSS 都不用给。）

  B. 装 crosstool-NG 后重跑本脚本
       git clone https://github.com/crosstool-ng/crosstool-ng "$CROSSTOOL_DIR"
       cd "$CROSSTOOL_DIR" && ./bootstrap && ./configure --prefix=\$HOME/.local
       make -j\$(nproc) && make install
       然后:  make crosstool TARGET=$TARGET

  C. 只用本机原生构建（不需要交叉工具链）
       make
EOF
    exit 1
fi

echo "==> 使用 crosstool-NG: $CTNG"

# ---------------------------------------------------------------- 配置与构建
WORK="$BUILD_ROOT/$TARGET"
mkdir -p "$WORK" "$OUT_DIR"

# 说明：直接写 .config 而不是先跑 `ct-ng menuconfig`，保证可重复构建。
# 只列关键项，其余交给 crosstool-NG 的默认值（defconfig 会自动补全）。
write_config() {
    cat > "$WORK/.config" <<EOF
CT_CONFIG_VERSION="4"
CT_EXPERIMENTAL=y
CT_ARCH_64=${CT_ARCH_64:-n}
CT_ARCH_32=${CT_ARCH_32:-n}
CT_ARCH_ARM=${CT_ARCH_ARM:-n}
CT_ARCH_X86=${CT_ARCH_X86:-n}
CT_ARCH_ARCH="$CT_ARCH_ARCH"
CT_ARCH_FPU="$CT_ARCH_FPU"
CT_ARCH_FLOAT_HW=${CT_ARCH_FLOAT_HW:-n}
CT_TARGET_VENDOR="unknown"
CT_TARGET_KERNEL="linux"
CT_TARGET_LIBC="gnu"
CT_LIBC_glibc=y
CT_CC_GCC=y
CT_CC_LANG_CXX=y
CT_THREADS_NATIVE=y
CT_STATIC_TOOLCHAIN=n
CT_DEBUG_GDB=n
CT_DEBUG_STRACE=n
CT_DEBUG_DUMA=n
CT_DEBUG_DMALLOC=n
CT_DEBUG_GPROF=n
CT_DEBUG_LTRACE=n
CT_DEBUG_OBJDUMP=n
CT_DEBUG_SSTRIP=n
CT_COMP_LIBS_ZLIB=y
CT_COMP_LIBS_EXPAT=n
CT_COMP_LIBS_NCURSES=n
CT_COMP_LIBS_GETTEXT=n
EOF
}

echo "==> 生成配置: $WORK/.config"
write_config

echo "==> 开始构建（首次通常 30 分钟 ~ 2 小时，请耐心等待）"
echo "    日志: $WORK/build.log"
(
    cd "$WORK"
    "$CTNG" defconfig >/dev/null 2>&1 || true
    # defconfig 会覆盖手写项 —— 重新写入并 build，让 crosstool-NG
    # 自己在 build 阶段做 oldconfig 收敛。
    write_config
    "$CTNG" build
) >"$WORK/build.log" 2>&1 || {
    echo "错误: 构建失败，最后 40 行日志：" >&2
    tail -40 "$WORK/build.log" >&2
    exit 1
}

# ---------------------------------------------------------------- 安装
SRC_PREFIX="$WORK/$TRIPLE"
if [ ! -x "$SRC_PREFIX/bin/${TRIPLE}-g++" ]; then
    echo "错误: 构建结束但找不到 ${TRIPLE}-g++（检查 $WORK/build.log）" >&2
    exit 1
fi

echo "==> 安装到 $OUT_DIR"
rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR"
cp -a "$SRC_PREFIX/." "$OUT_DIR/"

echo "==> 完成"
echo "    工具链: ${CROSS_PREFIX}g++"
echo "    构建:   make $TARGET CROSS=$CROSS_PREFIX"
"${CROSS_PREFIX}g++" --version | head -1
