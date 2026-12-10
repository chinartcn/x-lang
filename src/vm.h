// vm.h - x-lang 虚拟机（栈式解释器 + 生成器 + 调用）
#pragma once
#include "common.h"
#include "value.h"
#include "ir.h"
#include "obj.h"
#include "jit.h"

namespace lax {

// 执行帧
struct Frame {
    const IRFunc* fn = nullptr;
    std::vector<Value> locals;
    std::vector<Value> cells;     // 本函数定义的 cell（CellObj）
    std::vector<Value> derefs;    // 继承的外层 cell
    std::vector<Value> stack;
    size_t ip = 0;
    size_t insnIp = 0;            // 当前指令起始偏移（异常表需要）
    // 活动异常处理器栈：(excTable 下标, 进入时的值栈深度)
    std::vector<std::pair<uint32_t, uint32_t>> tryStack;
    Value curExc;                 // 当前正在处理的异常（裸 raise 重新抛出用）
    ModuleObj* module = nullptr;
    std::shared_ptr<const IRProgram> progRef;  // 保持动态编译程序存活（跨 exec 调用）
    Frame* prev = nullptr;
    GeneratorObj* gen = nullptr;  // 非空：属于该生成器（YIELD 时保存状态）
    std::vector<std::pair<Value, CallArgs>> defers;   // defer 列表（LIFO）

    // 读写操作数
    uint8_t rdU8() { return fn->code[ip++]; }
    uint16_t rdU16() {
        uint16_t v = (uint16_t)(fn->code[ip] | (fn->code[ip + 1] << 8));
        ip += 2;
        return v;
    }
    uint32_t rdU32() {
        uint32_t v = (uint32_t)fn->code[ip] | ((uint32_t)fn->code[ip + 1] << 8) |
                     ((uint32_t)fn->code[ip + 2] << 16) | ((uint32_t)fn->code[ip + 3] << 24);
        ip += 4;
        return v;
    }
    int32_t rdI32() { return (int32_t)rdU32(); }
};

// YIELD 返回标记
inline Value yieldMark() { Value v; v.tag = 0xDEAD; return v; }
inline bool isYieldMark(const Value& v) { return v.tag == 0xDEAD; }

class VM {
public:
    VM();
    ~VM();

    // ---- 执行入口 ----
    void run(const IRProgram& prog);                     // 执行主程序
    Value callValue(const Value& callable, CallArgs& args);
    Value callFunction(FuncObj* fn, CallArgs& args);
    Value execute(Frame& frame);                         // 执行帧直到 RETURN

    // ---- 扩展（ABI）----
    void loadExtension(const std::string& path);   // dlopen .so
    void loadEmbeddedExtensions(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& exts);
    std::vector<void*> extHandles;                 // dlopen 句柄

    // ---- 模块 ----
    ModuleObj* loadModule(uint32_t idx);                 // 按 IR 模块表加载（带缓存）
    ModuleObj* builtinModule(const std::string& name);   // 内置模块（惰性创建）

    // ---- 内置注册 ----
    void registerBuiltin(const std::string& name, NativeFunction fn);
    void registerBuiltinInModule(ModuleObj* m, const std::string& name, NativeFunction fn);
    bool findBuiltin(const std::string& name, Value& out);
    Value makeNative(const std::string& name, NativeFunction fn);

    // ---- 运行时编译（compile/exec）----
    Value doCompile(const std::string& src, const std::string& filename,
                    const std::string& mode);
    Value doExec(const Value& code, ModuleObj* globals);
    Value doEval(const Value& expr, ModuleObj* globals);

    // ---- 属性 / 迭代（obj.cpp 实现的辅助需要）----
    Value getGlobal(const std::string& name, Frame* frame);
    void setGlobal(const std::string& name, const Value& v, Frame* frame);

    // 生成器
    Value generatorNext(GeneratorObj* g);   // 无更多值时抛 StopIteration

    // 参数绑定
    void bindArgs(std::vector<Value>& locals, const IRFunc& irf,
                  const std::vector<Value>& defaults, CallArgs& args,
                  const std::vector<std::string>& nameStrs);
    const std::vector<std::string>& names() const;

    // 错误
    [[noreturn]] void runtimeError(const std::string& msg);
    // 抛出 x-lang 级异常（栈展开由 execute 的异常表完成）
    [[noreturn]] void throwException(const Value& exc);
    // 异常分发：在帧的异常表中查找匹配 handler，命中则就地跳转
    bool dispatchException(Frame& frame, const Value& exc);
    std::string backtrace();
    std::string lastBacktrace;   // 最内层异常回溯（顶层打印）
    // 出错位置（最内层帧的文件 / 行），供顶层打印源码行原文
    std::string lastErrorFile;
    int lastErrorLine = 0;

    const IRProgram* prog = nullptr;
    std::vector<std::string> argv;        // 命令行参数（sys.argv）
    // 活动帧（回溯）——thread_local：goroutine 线程各自独立
    static thread_local std::vector<Frame*> callStack;
    // goroutine 标志必须是 thread_local：若为普通成员，跨线程读写本身即数据竞争，
    // 且主线程的值会被子线程误读，导致子线程错误地启用 JIT 并写入共享引擎。
    static thread_local bool inGoroutine;   // goroutine 内禁用 JIT
    std::mutex modMutex;                    // 模块加载锁（goroutine 安全）
    // 概念注册表（名 → 逗号分隔方法名）——ConceptDef 编译期注册
    std::unordered_map<std::string, std::string> conceptMethods;
    std::unordered_map<std::string, Value> builtins;
    std::unordered_map<std::string, Value> builtinModules;   // 已创建的内置模块
    std::vector<Value> loadedModules;                  // 文件模块缓存（按 IR idx，Value 持有引用）
    std::vector<char*> jitRegions;          // JIT 分配的可执行内存
    bool traceMode = false;
    uint64_t insnCount = 0;
    std::unique_ptr<JitEngine> jit;         // JIT 引擎

    // JIT 统计
    uint64_t jitCompiled = 0;
    uint64_t jitHits = 0;

private:
    Value makeClassFromClassDef(uint32_t classIdx, std::vector<Value>& bases, Frame& frame);
    ModuleObj* runModuleFunction(uint32_t funcIdx, const std::string& name);
    friend struct JitHelper;
};

} // namespace lax
