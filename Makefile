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

-include $(DEPS)

.PHONY: all clean
