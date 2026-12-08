# x-lang 编译器与运行时
CXX ?= g++
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wno-unused-function -Wno-unused-variable -fPIC
LDFLAGS = -ldl -lm -rdynamic

SRCS := $(wildcard src/*.cpp)
OBJS := $(SRCS:src/%.cpp=build/%.o)
DEPS := $(OBJS:.o=.d)

all: build/lax

build/lax: $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LDFLAGS)

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -MP -c -o $@ $<

build:
	mkdir -p build

clean:
	rm -rf build

# ---------- 测试 ----------
# 编译单元测试（复用所有源码 .o，排除含 main 的 main.o）
UNIT_SRCS := $(filter-out src/main.cpp,$(SRCS))
UNIT_OBJS := $(UNIT_SRCS:src/%.cpp=build/test_%.o)

build/test_%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -MP -c -o $@ $<

build/unit_tests: tests/unit_tests.cpp $(UNIT_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ tests/unit_tests.cpp $(UNIT_OBJS) $(LDFLAGS)

# make test：构建 + 单元测试 + .x 集成测试 + JIT 一致性
test: build/lax build/unit_tests
	@echo "== 单元测试 =="
	@./build/unit_tests
	@echo "== 功能测试 =="
	@for t in tests/new_features.x tests/advanced_features.x tests/full_test.x tests/regression.x; do \
		out=$$(./build/lax run $$t 2>&1); \
		if echo "$$out" | grep -q "PASSED"; then echo "  [PASS] $$t"; \
		else echo "  [FAIL] $$t: $$out"; exit 1; fi; \
	done
	@echo "== JIT 一致性 =="
	@./build/lax run tests/regression.x > /tmp/lax_jit_on.txt 2>&1
	@./build/lax run --no-jit tests/regression.x > /tmp/lax_jit_off.txt 2>&1
	@diff -q /tmp/lax_jit_on.txt /tmp/lax_jit_off.txt >/dev/null && echo "  [PASS] JIT/解释器输出一致" || (echo "  [FAIL] JIT 不一致"; exit 1)
	@echo "ALL TESTS PASSED"

# 单独运行单元测试
test-unit: build/unit_tests
	@./build/unit_tests

# 线程安全检测（TSAN）——需重建，结果输出到 stderr
test-san:
	$(MAKE) clean
	$(MAKE) CXXFLAGS="$(CXXFLAGS) -fsanitize=thread -g -O1" LDFLAGS="$(LDFLAGS) -fsanitize=thread"
	@./build/lax run tests/regression.x 2>&1 | grep -E "PASSED|WARNING: ThreadSanitizer" | head -20
	@$(MAKE) clean >/dev/null
	@$(MAKE) >/dev/null

-include $(DEPS)

.PHONY: all clean test test-unit test-san
