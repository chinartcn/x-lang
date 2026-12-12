// ext_api.cpp - 扩展 ABI 实现（C 接口 + dlopen 加载 + 内嵌 abi.h 供 build 使用）
#define LAX_ABI_HOST  // 宿主侧：保留真实函数定义，不启用扩展用的重定向宏
#include "abi.h"
#include "vm.h"
#include "pkg.h"
#include <nlohmann/json.hpp>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>
#include <sys/stat.h>

using namespace lax;

namespace lax {
// dlopen 加载扩展期间的 .so 路径：register_command 用它把全局指令记到该扩展上
std::string g_currentExtPath;
// 全局注册指令（xen 管理：~/.x/cmds.json + ~/.x/cmds/<name>.so）
void registerGlobalCommand(const std::string& name, const std::string& help,
                           const std::string& soPath);
}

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
        mod->setGlobal(name ? name : "ext_fn", f);
    } else {
        v->builtins.set(internUid(name ? name : "ext_fn"), f);
    }
}

// 全局注册指令（由 xen 统一管理）：记录 name → 扩展 .so，
// 之后 `xen <name> [args]` 会加载该 .so 并调用 lax_cmd_main。
// 当前加载中的 .so 路径由 loadExtension 设置。
void lax_register_command(LaxVM* vm, const char* name, const char* help,
                          LaxCommandFn fn, void* userdata) {
    (void)vm; (void)fn; (void)userdata;
    if (!name || !*name) return;
    lax::registerGlobalCommand(name, help ? help : "", lax::g_currentExtPath);
}

} // extern "C"

// ---------------------------------------------------------------- dlopen 加载
namespace lax {

// 注入给扩展的 API 函数指针表。函数指针指向本模块里的 extern "C" 实现，
// 进程生命周期内有效。静态链接时扩展 .so 不再引用这些符号，因此无需宿主
// 导出动态符号表即可加载（解决 "undefined symbol: lax_value_int"）。
static LaxApi g_extApi = {
    &lax_value_none,
    &lax_value_int,
    &lax_value_float,
    &lax_value_bool,
    &lax_value_string,
    &lax_value_string_len,
    &lax_value_type,
    &lax_value_as_int,
    &lax_value_as_float,
    &lax_value_truthy,
    &lax_value_string_data,
    &lax_value_type_name,
    &lax_register_function,
    &lax_register_command
};

void VM::loadExtension(const std::string& path) {
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* err = dlerror();
        throw RuntimeError(strfmt("扩展加载失败: ", path, " - ", err ? err : "未知错误"));
    }
    // 新 ABI：把 API 表注入扩展。老扩展没有 lax_set_api 则跳过，保持兼容。
    using SetApiFn = void (*)(LaxApi*);
    if (auto setApi = (SetApiFn)dlsym(handle, "lax_set_api")) {
        setApi(&g_extApi);
    }
    using RegFn = void (*)(LaxVM*);
    auto reg = (RegFn)dlsym(handle, "lax_extension_register");
    if (!reg) {
        dlclose(handle);
        throw RuntimeError(strfmt("扩展缺少 lax_extension_register 入口: ", path));
    }
    g_currentExtPath = path;   // register_command 记录全局指令时使用
    reg((LaxVM*)this);
    g_currentExtPath.clear();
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

// ---------------------------------------------------------------- 全局注册指令
// 由 xen 统一管理：写 ~/.x/cmds.json（name → {so, help}），.so 复制到 ~/.x/cmds/。
void registerGlobalCommand(const std::string& name, const std::string& help,
                           const std::string& soPath) {
    if (name.empty() || soPath.empty()) return;
    std::string home = pkgHome();
    pkgMkdirs(home + "/cmds");
    std::string dest = home + "/cmds/" + name + ".so";

    // 源与目标是同一个文件（或同 inode）时跳过复制：
    // 派发 `xen <name>` 时扩展的 lax_extension_register 会再次注册，
    // 此时 soPath 就是已 dlopen 映射的 cmds/<name>.so，原地截断重写会
    // 破坏其内存映射，导致 SIGSEGV。
    bool sameFile = (dest == soPath);
    if (!sameFile) {
        struct stat sa{}, sb{};
        if (::stat(soPath.c_str(), &sa) == 0 && ::stat(dest.c_str(), &sb) == 0)
            sameFile = (sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino);
    }
    if (!sameFile) {
        // 原子替换：写临时文件后 rename。rename 不破坏已映射旧 inode
        // 的内存映射（即使目标 .so 正被 dlopen 使用）。
        std::vector<uint8_t> bytes;
        if (pkgReadFile(soPath, bytes)) {
            std::string tmp = dest + ".tmp";
            if (pkgWriteFile(tmp, bytes.data(), bytes.size())) {
                if (::rename(tmp.c_str(), dest.c_str()) != 0) {
                    pkgWriteFile(dest, bytes.data(), bytes.size());
                    ::unlink(tmp.c_str());
                }
            }
        } else {
            dest = soPath;
        }
    }

    std::string jp = home + "/cmds.json";
    nlohmann::json j = nlohmann::json::object();
    {
        std::vector<uint8_t> old;
        if (pkgReadFile(jp, old)) {
            try {
                j = nlohmann::json::parse(std::string(old.begin(), old.end()));
            } catch (...) {
                j = nlohmann::json::object();
            }
        }
    }
    j[name] = {{"so", dest}, {"help", help}};
    std::string js = j.dump(2);
    pkgWriteFile(jp, js.data(), js.size());
}

// 扩展 CLI 指令派发：加载 .so → 注入 API → 初始化注册表 → 调 lax_cmd_main
int runExtCommand(VM& vm, const std::string& soPath, int argc, const char** argv) {
    void* handle = dlopen(soPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* e = dlerror();
        throw RuntimeError(strfmt("扩展加载失败: ", soPath, " - ", e ? e : "未知错误"));
    }
    // 先把符号一次性解析完（注册代码会分配/构造，避开之后再 dlsym 的路径）
    auto setApi = (void (*)(LaxApi*))dlsym(handle, "lax_set_api");
    auto reg = (void (*)(LaxVM*))dlsym(handle, "lax_extension_register");
    using CmdFn = int (*)(LaxVM*, int, const char**);
    auto cmd = (CmdFn)dlsym(handle, "lax_cmd_main");
    if (!cmd) {
        dlclose(handle);
        throw RuntimeError(strfmt("扩展缺少 lax_cmd_main 入口: ", soPath));
    }
    if (setApi) setApi(&g_extApi);
    if (reg) {
        g_currentExtPath = soPath;
        reg((LaxVM*)&vm);
        g_currentExtPath.clear();
    }
    int rc = cmd((LaxVM*)&vm, argc, argv);
    // 不 dlclose：扩展注册的函数对象仍可能被 VM 引用（析构时也不该卸载代码段）
    return rc;
}

// build 时使用的 abi.h 文本（自包含，无需外部头文件）
// 与 src/abi.h 等价：函数指针表 ABI，扩展不引用宿主符号。
const char* embeddedAbiHeader() {
    return R"LAXABI(#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LaxVM LaxVM;
typedef struct LaxValue LaxValue;
enum { LAX_T_NONE = 0, LAX_T_BOOL = 1, LAX_T_INT = 2, LAX_T_FLOAT = 3, LAX_T_OBJ = 4 };
typedef LaxValue* (*LaxNativeFn)(LaxVM* vm, LaxValue** args, int argc, void* userdata);
typedef int (*LaxCommandFn)(LaxVM* vm, int argc, const char** argv, void* userdata);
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
    void (*register_command)(LaxVM* vm, const char* name, const char* help,
                             LaxCommandFn fn, void* userdata);
} LaxApi;
#ifdef __cplusplus
#if defined(__GNUC__)
#define LAX_USED __attribute__((used))
#else
#define LAX_USED
#endif
inline LAX_USED LaxApi* lax_api = nullptr;
inline LAX_USED void lax_set_api(LaxApi* api) { lax_api = api; }
#endif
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
#ifdef __cplusplus
}
#endif
)LAXABI";
}

} // namespace lax
