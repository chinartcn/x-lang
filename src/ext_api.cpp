// ext_api.cpp - 扩展 ABI 实现（C 接口 + dlopen 加载 + 内嵌 abi.h 供 build 使用）
#include "abi.h"
#include "vm.h"
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>

using namespace lax;

// ---------------------------------------------------------------- C 值接口
extern "C" {

LaxValue* lax_value_none(void) { return (LaxValue*)new Value(); }
LaxValue* lax_value_int(int64_t v) { return (LaxValue*)new Value(v); }
LaxValue* lax_value_float(double v) { return (LaxValue*)new Value(v); }
LaxValue* lax_value_bool(int v) { return (LaxValue*)new Value(v != 0); }
LaxValue* lax_value_string(const char* s) {
    return (LaxValue*)new Value(new StrObj(s ? s : ""));
}
LaxValue* lax_value_string_len(const char* s, int len) {
    return (LaxValue*)new Value(new StrObj(std::string(s ? s : "", len < 0 ? 0 : (size_t)len)));
}

int lax_value_type(LaxValue* v) {
    return v ? (int)((Value*)v)->tag : LAX_T_NONE;
}
int64_t lax_value_as_int(LaxValue* v) {
    if (!v) return 0;
    Value* p = (Value*)v;
    if (p->isBool()) return p->u.b ? 1 : 0;
    if (p->isInt()) return p->u.i;
    if (p->isFloat()) return (int64_t)p->u.d;
    return 0;
}
double lax_value_as_float(LaxValue* v) {
    if (!v) return 0;
    Value* p = (Value*)v;
    if (p->isInt()) return (double)p->u.i;
    if (p->isFloat()) return p->u.d;
    if (p->isBool()) return p->u.b ? 1.0 : 0.0;
    return 0;
}
int lax_value_truthy(LaxValue* v) {
    return v && ((Value*)v)->isTrue() ? 1 : 0;
}
const char* lax_value_string_data(LaxValue* v, int* len) {
    if (!v) { if (len) *len = 0; return ""; }
    Value* p = (Value*)v;
    if (p->isObj() && p->u.obj->type == ObjType::Str) {
        auto& s = p->as<StrObj>()->s;
        if (len) *len = (int)s.size();
        return s.c_str();
    }
    if (len) *len = 0;
    return "";
}
const char* lax_value_type_name(LaxValue* v) {
    if (!v) return "none";
    static thread_local std::string buf;
    buf = typeNameOf(*(Value*)v);
    return buf.c_str();
}

void lax_register_function(LaxVM* vm, const char* module, const char* name,
                           LaxNativeFn fn, void* userdata) {
    VM* v = (VM*)vm;
    if (!v || !fn) return;
    ModuleObj* mod = nullptr;
    if (module && *module) {
        // 已有内置/扩展模块 → 复用；否则创建扩展模块并缓存
        auto it = v->builtinModules.find(module);
        if (it != v->builtinModules.end()) {
            mod = it->second.as<ModuleObj>();
        } else {
            mod = new ModuleObj(module);
            v->builtinModules[module] = Value(mod);
        }
    }
    NativeFunction wrapper = [fn, userdata](VM& vm2, CallArgs& a) -> Value {
        std::vector<Value*> tmp;
        tmp.reserve(a.pos.size() + a.kw.size());
        for (auto& x : a.pos) tmp.push_back(new Value(x));
        for (auto& [k, x] : a.kw) tmp.push_back(new Value(x));
        LaxValue* ret = fn((LaxVM*)&vm2, (LaxValue**)tmp.data(), (int)tmp.size(), userdata);
        for (auto* p : tmp) delete (Value*)p;
        if (ret) {
            Value* rv = (Value*)ret;
            Value out = std::move(*rv);
            delete rv;
            return out;
        }
        return Value();
    };
    Value f = v->makeNative(name ? name : "ext_fn", wrapper);
    if (mod) {
        mod->attrs[name ? name : "ext_fn"] = f;
    } else {
        v->builtins[name ? name : "ext_fn"] = f;
    }
}

} // extern "C"

// ---------------------------------------------------------------- dlopen 加载
namespace lax {

void VM::loadExtension(const std::string& path) {
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* err = dlerror();
        throw RuntimeError(strfmt("扩展加载失败: ", path, " - ", err ? err : "未知错误"));
    }
    using RegFn = void (*)(LaxVM*);
    auto reg = (RegFn)dlsym(handle, "lax_extension_register");
    if (!reg) {
        dlclose(handle);
        throw RuntimeError(strfmt("扩展缺少 lax_extension_register 入口: ", path));
    }
    reg((LaxVM*)this);
    extHandles.push_back(handle);
}

// 从 IR 内嵌的扩展字节加载（build 产物）
void VM::loadEmbeddedExtensions(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& exts) {
    for (auto& [name, bytes] : exts) {
        if (bytes.empty()) continue;
        char tmpl[] = "/tmp/lax_ext_XXXXXX.so";
        int fd = mkstemps(tmpl, 3);
        if (fd < 0) throw RuntimeError("无法创建临时扩展文件");
        size_t off = 0;
        while (off < bytes.size()) {
            ssize_t n = write(fd, bytes.data() + off, bytes.size() - off);
            if (n <= 0) { close(fd); throw RuntimeError("写入扩展失败"); }
            off += (size_t)n;
        }
        close(fd);
        try {
            loadExtension(tmpl);
        } catch (...) {
            unlink(tmpl);
            throw;
        }
        unlink(tmpl);   // dlopen 后可删除（映射仍有效）
    }
}

// build 时使用的 abi.h 文本（自包含，无需外部头文件）
const char* embeddedAbiHeader() {
    return R"LAXABI(#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LaxVM LaxVM;
typedef struct LaxValue LaxValue;
enum { LAX_T_NONE = 0, LAX_T_BOOL = 1, LAX_T_INT = 2, LAX_T_FLOAT = 3, LAX_T_OBJ = 4 };
LaxValue* lax_value_none(void);
LaxValue* lax_value_int(int64_t v);
LaxValue* lax_value_float(double v);
LaxValue* lax_value_bool(int v);
LaxValue* lax_value_string(const char* s);
LaxValue* lax_value_string_len(const char* s, int len);
int lax_value_type(LaxValue* v);
int64_t lax_value_as_int(LaxValue* v);
double lax_value_as_float(LaxValue* v);
int lax_value_truthy(LaxValue* v);
const char* lax_value_string_data(LaxValue* v, int* len);
const char* lax_value_type_name(LaxValue* v);
typedef LaxValue* (*LaxNativeFn)(LaxVM* vm, LaxValue** args, int argc, void* userdata);
void lax_register_function(LaxVM* vm, const char* module, const char* name,
                           LaxNativeFn fn, void* userdata);
#ifdef __cplusplus
}
#endif
)LAXABI";
}

} // namespace lax
