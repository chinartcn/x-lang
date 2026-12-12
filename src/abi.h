// abi.h - x-lang 扩展 ABI（稳定 C 接口，支持用 C/C++ 对 .x 扩展）
//
// 扩展通过「函数指针表」与 VM 通信：扩展源码保持老式写法（lax_value_int 等），
// abi.h 用宏把这些名字重定向到 VM 加载时注入的函数指针表。因此扩展 .so 不引用
// 宿主程序的任何符号 —— 静态链接的 lax 也能 dlopen 加载扩展。
//
//   #include "abi.h"
//   static LaxValue* my_fn(LaxVM* vm, LaxValue** args, int argc, void* ud) {
//       return lax_value_int(42);
//   }
//   extern "C" void lax_extension_register(LaxVM* vm) {
//       lax_register_function(vm, "mymod", "answer", my_fn, NULL);
//   }
//
// 编译：g++ -shared -fPIC -O2 -std=c++17 -I<abi目录> -o mymod.so mymod.cpp
// 使用：lax run --ext mymod.so prog.x   或   lax build prog.x --ext mymod.cpp
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 不透明句柄
typedef struct LaxVM LaxVM;
typedef struct LaxValue LaxValue;

// 值类型（与运行时标签一致）
enum {
    LAX_T_NONE = 0,
    LAX_T_BOOL = 1,
    LAX_T_INT = 2,
    LAX_T_FLOAT = 3,
    LAX_T_OBJ = 4
};

// 扩展函数签名：args 为位置参数数组（VM 拥有，只读）；
// 返回值：若返回非 NULL，VM 接管该值（转移引用）；返回 NULL 表示 None。
typedef LaxValue* (*LaxNativeFn)(LaxVM* vm, LaxValue** args, int argc, void* userdata);

// 扩展 CLI 指令签名（xen <name> 派发）。返回进程退出码。
// 持久注册后 xen 从 .so 里找固定入口：
//   extern "C" int lax_cmd_main(LaxVM* vm, int argc, const char** argv);
typedef int (*LaxCommandFn)(LaxVM* vm, int argc, const char** argv, void* userdata);

// ---- API 函数指针表 ----
// VM 加载扩展时通过 dlsym("lax_set_api") 把自己的 API 表注入进来。
typedef struct LaxApi {
    LaxValue* (*value_none)(void);
    LaxValue* (*value_int)(int64_t v);
    LaxValue* (*value_float)(double v);
    LaxValue* (*value_bool)(int v);
    LaxValue* (*value_string)(const char* s);
    LaxValue* (*value_string_len)(const char* s, int len);
    int (*value_type)(LaxValue* v);
    int64_t (*value_as_int)(LaxValue* v);
    double (*value_as_float)(LaxValue* v);
    int (*value_truthy)(LaxValue* v);
    const char* (*value_string_data)(LaxValue* v, int* len);
    const char* (*value_type_name)(LaxValue* v);
    void (*register_function)(LaxVM* vm, const char* module, const char* name,
                              LaxNativeFn fn, void* userdata);
    // 全局注册指令（由 xen 统一管理：写入 ~/.x/cmds.json，之后可 `xen <name>`）
    void (*register_command)(LaxVM* vm, const char* name, const char* help,
                             LaxCommandFn fn, void* userdata);
} LaxApi;

// 宿主（实现这些 API 的 VM 侧代码）在 include 前定义 LAX_ABI_HOST，
// 以关闭下面的重定向宏，保留真实函数声明/定义。扩展侧默认启用重定向。
#ifndef LAX_ABI_HOST
#ifdef __cplusplus
#if defined(__GNUC__)
#define LAX_USED __attribute__((used))
#else
#define LAX_USED
#endif
// 扩展持有的 API 表指针；VM 通过 lax_set_api 注入。
// inline + used：多 TU 只有一份，且符号必定发出、可被 dlsym 找到。
inline LAX_USED LaxApi* lax_api = nullptr;
inline LAX_USED void lax_set_api(LaxApi* api) { lax_api = api; }
#endif

// ---- 兼容宏 ----
// 老式自由函数名重定向到函数指针表，扩展源码无需任何改动。
#define lax_value_none         (lax_api->value_none)
#define lax_value_int          (lax_api->value_int)
#define lax_value_float        (lax_api->value_float)
#define lax_value_bool         (lax_api->value_bool)
#define lax_value_string       (lax_api->value_string)
#define lax_value_string_len   (lax_api->value_string_len)
#define lax_value_type         (lax_api->value_type)
#define lax_value_as_int       (lax_api->value_as_int)
#define lax_value_as_float     (lax_api->value_as_float)
#define lax_value_truthy       (lax_api->value_truthy)
#define lax_value_string_data  (lax_api->value_string_data)
#define lax_value_type_name    (lax_api->value_type_name)
#define lax_register_function  (lax_api->register_function)
#define lax_register_command   (lax_api->register_command)
#endif // !LAX_ABI_HOST

// ---- 扩展入口（每个扩展必须导出）----
// extern "C" void lax_extension_register(LaxVM* vm);

#ifdef __cplusplus
} // extern "C"
#endif
