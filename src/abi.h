// abi.h - x-lang 扩展 ABI（稳定 C 接口，支持用 C/C++ 对 .x 扩展）
//
// 扩展是一个导出 lax_extension_register 的共享库（.so）：
//
//   #include "abi.h"
//   static LaxValue* my_fn(LaxVM* vm, LaxValue** args, int argc, void* ud) {
//       return lax_value_int(42);
//   }
//   extern "C" void lax_extension_register(LaxVM* vm) {
//       lax_register_function(vm, "mymod", "answer", my_fn, NULL);
//   }
//
// 编译：g++ -shared -fPIC -o mymod.so mymod.cpp -I<abi目录>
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

// ---- 值创建（返回对象由调用方持有一个引用；交给 VM 后转移所有权）----
LaxValue* lax_value_none(void);
LaxValue* lax_value_int(int64_t v);
LaxValue* lax_value_float(double v);
LaxValue* lax_value_bool(int v);
LaxValue* lax_value_string(const char* s);
LaxValue* lax_value_string_len(const char* s, int len);

// ---- 值访问（只读）----
int lax_value_type(LaxValue* v);
int64_t lax_value_as_int(LaxValue* v);          // int（bool 亦可）
double lax_value_as_float(LaxValue* v);         // int/float
int lax_value_truthy(LaxValue* v);
// 字符串内容（仅 LAX_T_OBJ 且为 str 时有效；len 可为 NULL）
const char* lax_value_string_data(LaxValue* v, int* len);
// 对象类型名（"str"/"list"/"instance"...）
const char* lax_value_type_name(LaxValue* v);

// ---- 模块/函数注册 ----
// 扩展函数签名：args 为位置参数数组（VM 拥有，只读）；
// 返回值：若返回非 NULL，VM 接管该值（转移引用）；返回 NULL 表示 None。
typedef LaxValue* (*LaxNativeFn)(LaxVM* vm, LaxValue** args, int argc, void* userdata);
// 注册到模块（模块不存在则创建；内置模块名会扩展内置注册表）
void lax_register_function(LaxVM* vm, const char* module, const char* name,
                           LaxNativeFn fn, void* userdata);

// ---- 扩展入口（每个扩展必须导出）----
// void lax_extension_register(LaxVM* vm);

#ifdef __cplusplus
}
#endif
