# x-lang 编译器与运行时
#
# 构建目标
# --------
#   make                 构建本机版本
#   make arm             交叉编译 → 32 位 ARM（armv7 hard-float）
#   make arm64           交叉编译 → 64 位 ARM（AArch64）
#   make x86-32          交叉编译 → 32 位 x86（i686）
#   make TARGET=arm64    等价于 make arm64
#   make STATIC=1 [目标] 静态链接（发布交叉构建用，不依赖目标机 glibc / 动态加载器）
#   make CROSS_COMPILE=xxx-linux-gnu-   自定义工具链前缀
#
# 测试
# ----
#   make test            单元测试 + 功能测试 + JIT 一致性
#   make test-san        TSAN 线程安全检测
#   make test-asan       ASAN 内存安全检测
#
# 工具链
# ------
#   make crosstool       用 crosstool-NG 构建交叉编译工具链（见 crosstool/README.md）

CXX ?= g++
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wno-unused-function -Wno-unused-variable -fPIC

# 静态链接开关：STATIC=1 时生成不依赖目标机 glibc / 动态加载器的二进制。
# 交叉编译发布一律用静态链接，避免下载后在架构匹配但运行库不匹配的设备上
# 出现 "cannot execute: required file not found"（缺失交叉动态加载器 / glibc）。
# 注意：静态链接下 dlopen 扩展加载不可用，但脚本执行功能不受影响。
ifeq ($(STATIC),1)
LDFLAGS = -static -ldl -lm
else
LDFLAGS = -ldl -lm -rdynamic
endif

# ---------- 目标平台（交叉编译） ----------
TARGET ?= native
BUILD  := build/$(TARGET)

# 各目标的默认工具链前缀与架构参数
DEFAULT_CROSS :=
ARCH_CXXFLAGS :=
ifeq ($(TARGET),arm)
  DEFAULT_CROSS := arm-linux-gnueabihf-
  ARCH_CXXFLAGS := -marm -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard
endif
ifeq ($(TARGET),arm64)
  DEFAULT_CROSS := aarch64-linux-gnu-
  ARCH_CXXFLAGS := -march=armv8-a
endif
ifeq ($(TARGET),x86-32)
  DEFAULT_CROSS := i686-linux-gnu-
  ARCH_CXXFLAGS := -m32
endif

CROSS ?= $(DEFAULT_CROSS)
ifeq ($(TARGET),native)
  TOOL_CXX := $(CXX)
else
  TOOL_CXX := $(CROSS)$(CXX)
endif

# ---------- 第三方依赖 ----------
# SLJIT（BSD-2-Clause）：跨架构 JIT 代码生成库
# 放在 third_party/sljit，仅保留 x-lang 需要的架构后端（x86/x86-64/ARM/ARM64）。
# SLJIT 通过编译期宏自动选择架构后端，交叉编译无需额外配置。
SLJIT_DIR := third_party/sljit
# 满血标准库的单文件 C++ 依赖：nlohmann/json + 自写 header-only xhash
STDLIB_INC := -Ithird_party -Ithird_party/xhash
SLJIT_INC := -I$(SLJIT_DIR) $(STDLIB_INC)

SRCS := $(wildcard src/*.cpp)
OBJS := $(SRCS:src/%.cpp=$(BUILD)/%.o)
DEPS := $(OBJS:.o=.d)

ALL_CXXFLAGS := $(CXXFLAGS) $(ARCH_CXXFLAGS)

all: $(BUILD)/lax

$(BUILD)/lax: $(OBJS) $(BUILD)/sljit.o
	$(TOOL_CXX) $(ALL_CXXFLAGS) -o $@ $(OBJS) $(BUILD)/sljit.o $(LDFLAGS)

$(BUILD)/%.o: src/%.cpp | $(BUILD)
	$(TOOL_CXX) $(ALL_CXXFLAGS) $(SLJIT_INC) -MMD -MP -c -o $@ $<

# SLJIT 以独立编译单元构建（它是一个大文件，且内部使用条件编译选择架构后端）
$(BUILD)/sljit.o: $(SLJIT_DIR)/sljitLir.c | $(BUILD)
	$(TOOL_CXX) $(ALL_CXXFLAGS) $(SLJIT_INC) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf build

# ---------- 交叉编译快捷目标 ----------
arm:
	@$(MAKE) TARGET=arm all

arm64:
	@$(MAKE) TARGET=arm64 all

x86-32:
	@$(MAKE) TARGET=x86-32 all

# ---------- 测试 ----------
# 编译单元测试（复用所有源码 .o，排除含 main 的 main.o）
UNIT_SRCS := $(filter-out src/main.cpp,$(SRCS))
UNIT_OBJS := $(UNIT_SRCS:src/%.cpp=$(BUILD)/test_%.o)

$(BUILD)/test_%.o: src/%.cpp | $(BUILD)
	$(TOOL_CXX) $(ALL_CXXFLAGS) $(SLJIT_INC) -MMD -MP -c -o $@ $<

$(BUILD)/unit_tests: tests/unit_tests.cpp $(UNIT_OBJS) $(BUILD)/sljit.o
	$(TOOL_CXX) $(ALL_CXXFLAGS) -o $@ tests/unit_tests.cpp $(UNIT_OBJS) $(BUILD)/sljit.o $(LDFLAGS)

# make test：构建 + 单元测试 + .x 集成测试 + JIT 一致性
test: $(BUILD)/lax $(BUILD)/unit_tests
	@echo "== 单元测试 =="
	@$(BUILD)/unit_tests
	@echo "== 功能测试 =="
	@for t in tests/new_features.x tests/advanced_features.x tests/full_test.x tests/regression.x tests/jit_semantics.x tests/stdlib.x \
	          tests/smoke.x tests/language_core.x tests/patterns_features.x tests/oop_types.x \
	          tests/stdlib_api.x tests/concurrency_api.x; do \
		out=$$($(BUILD)/lax run $$t 2>&1); \
		if echo "$$out" | grep -q "PASSED"; then echo "  [PASS] $$t"; \
		else echo "  [FAIL] $$t: $$out"; exit 1; fi; \
	done
	@echo "== JIT 一致性 =="
	@# 三种模式必须逐字节一致：默认阈值 / 强制首调即编译（--jit-threshold 1，
	@# 让每个函数都真正走 JIT 代码路径）/ 纯解释器。
	@for t in tests/regression.x tests/jit_semantics.x tests/full_test.x \
	          tests/new_features.x tests/advanced_features.x tests/smoke.x tests/stdlib.x \
	          tests/language_core.x tests/patterns_features.x tests/oop_types.x \
	          tests/stdlib_api.x tests/concurrency_api.x; do \
		$(BUILD)/lax run --jit-threshold 1 $$t > /tmp/lax_jit_hot.txt 2>&1; \
		$(BUILD)/lax run $$t > /tmp/lax_jit_on.txt 2>&1; \
		$(BUILD)/lax run --no-jit $$t > /tmp/lax_jit_off.txt 2>&1; \
		if diff -q /tmp/lax_jit_hot.txt /tmp/lax_jit_off.txt >/dev/null && \
		   diff -q /tmp/lax_jit_on.txt  /tmp/lax_jit_off.txt >/dev/null; then \
			echo "  [PASS] JIT 一致 $$t"; \
		else \
			echo "  [FAIL] JIT 不一致 $$t"; \
			diff /tmp/lax_jit_hot.txt /tmp/lax_jit_off.txt | head -20; exit 1; \
		fi; \
	done
	@echo "ALL TESTS PASSED"

# 单独运行单元测试
test-unit: $(BUILD)/unit_tests
	@$(BUILD)/unit_tests

# 交叉目标 JIT 一致性测试（需要 qemu-user-static 与对应交叉 g++）
# 用法：make test-cross   验证 arm / arm64 / x86-32 三目标在 JIT 开/关下输出一致。
test-cross:
	@for triple in \
	    "arm arm-linux-gnueabihf qemu-arm-static /usr/arm-linux-gnueabihf" \
	    "arm64 aarch64-linux-gnu qemu-aarch64-static /usr/aarch64-linux-gnu" \
	    "x86-32 i686-linux-gnu qemu-i386-static /usr/i686-linux-gnu"; do \
		set -- $$triple; target=$$1; prefix=$$2; qemu=$$3; sysroot=$$4; \
		command -v $${prefix}-g++ >/dev/null 2>&1 || { echo "  [SKIP] $$target（缺 $${prefix}-g++）"; continue; }; \
		command -v $$qemu >/dev/null 2>&1 || { echo "  [SKIP] $$target（缺 $$qemu）"; continue; }; \
		echo "== 交叉 JIT 一致性 $$target =="; \
		$(MAKE) $$target >/dev/null || exit 1; \
		for t in tests/jit_semantics.x tests/smoke.x tests/stdlib.x; do \
			$$qemu -L $$sysroot build/$$target/lax run --jit-threshold 1 $$t > /tmp/lax_cx_hot.txt 2>&1 || true; \
			$$qemu -L $$sysroot build/$$target/lax run --no-jit $$t > /tmp/lax_cx_off.txt 2>&1 || true; \
			if diff -q /tmp/lax_cx_hot.txt /tmp/lax_cx_off.txt >/dev/null; then \
				echo "  [PASS] $$target JIT 一致 $$t"; \
			else \
				echo "  [FAIL] $$target JIT 不一致 $$t"; \
				diff /tmp/lax_cx_hot.txt /tmp/lax_cx_off.txt | head -20; exit 1; \
			fi; \
		done; \
	done

# 线程安全检测（TSAN）——需重建，结果输出到 stderr
test-san:
	$(MAKE) clean
	$(MAKE) CXXFLAGS="$(CXXFLAGS) -fsanitize=thread -g -O1" LDFLAGS="$(LDFLAGS) -fsanitize=thread"
	@$(BUILD)/lax run tests/regression.x 2>&1 | grep -E "PASSED|WARNING: ThreadSanitizer" | head -20
	@$(MAKE) clean >/dev/null
	@$(MAKE) >/dev/null

# 内存安全检测（ASAN）
test-asan:
	$(MAKE) clean
	$(MAKE) CXXFLAGS="$(CXXFLAGS) -fsanitize=address,undefined -g -O1" LDFLAGS="$(LDFLAGS) -fsanitize=address,undefined"
	@$(BUILD)/lax run tests/regression.x 2>&1 | grep -E "PASSED|ERROR: AddressSanitizer|runtime error" | head -20
	@$(MAKE) clean >/dev/null
	@$(MAKE) >/dev/null

# ---------- crosstool-NG 工具链 ----------
# 用 crosstool-NG 构建交叉编译工具链（默认输出到 ~/.x-lang/toolchains/<target>）
CROSSTOOL_DIR ?= $(HOME)/.x-lang/crosstool-ng
TOOLCHAIN_DIR ?= $(HOME)/.x-lang/toolchains

crosstool:
	@TARGET=$(TARGET) CROSSTOOL_DIR=$(CROSSTOOL_DIR) TOOLCHAIN_DIR=$(TOOLCHAIN_DIR) \
		sh crosstool/build-toolchain.sh

-include $(DEPS)

.PHONY: all clean test test-unit test-san test-asan crosstool arm arm64 x86-32
