// demo.cpp - x-lang C++ 扩展示例
// 提供 mathx 模块：sqr / cube / greet
//
// 编译为动态库（新 ABI：函数指针表，扩展 .so 不依赖宿主符号，
// 静态链接的 lax 同样可以加载）：
//   g++ -shared -fPIC -O2 -std=c++17 -I../src -o mathx.so demo.cpp
// 使用：
//   lax run --ext mathx.so prog.x
// 或直接内嵌打包：
//   lax build prog.x -o prog --ext demo.cpp
// 扩展源码保持老式写法即可；abi.h 的宏会把 lax_value_* / lax_register_function
// 自动重定向到 VM 注入的函数指针表，源码无需任何改动。
#include "abi.h"
#include <string>

static LaxValue* sqr(LaxVM*, LaxValue** args, int argc, void*) {
    int64_t v = argc >= 1 ? lax_value_as_int(args[0]) : 0;
    return lax_value_int(v * v);
}

static LaxValue* cube(LaxVM*, LaxValue** args, int argc, void*) {
    int64_t v = argc >= 1 ? lax_value_as_int(args[0]) : 0;
    return lax_value_int(v * v * v);
}

static LaxValue* greet(LaxVM*, LaxValue** args, int argc, void*) {
    int len = 0;
    const char* name = argc >= 1 ? lax_value_string_data(args[0], &len) : "world";
    std::string s = std::string("Hello, ") + name + "!";
    return lax_value_string_len(s.c_str(), (int)s.size());
}

// 扩展入口：每个 .so 必须导出
extern "C" void lax_extension_register(LaxVM* vm) {
    lax_register_function(vm, "mathx", "sqr", sqr, nullptr);
    lax_register_function(vm, "mathx", "cube", cube, nullptr);
    lax_register_function(vm, "mathx", "greet", greet, nullptr);
}
