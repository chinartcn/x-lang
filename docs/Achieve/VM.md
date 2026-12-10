# VM 实现

对应源码：`src/vm.h`、`src/vm.cpp`。

## 1. 执行帧

```cpp
struct Frame {
    const IRFunc* fn = nullptr;
    vector<Value> locals;      // 局部变量槽（含参数）
    vector<Value> cells;       // 本函数定义的 cell
    vector<Value> derefs;      // 继承的外层 cell
    vector<Value> stack;       // 求值栈
    size_t ip = 0;             // 指令指针
    ModuleObj* module = nullptr;
    Frame* prev = nullptr;
    GeneratorObj* gen = nullptr;                    // 非空：生成器挂起态
    vector<pair<Value, CallArgs>> defers;           // defer 列表（LIFO）

    uint8_t rdU8(); uint16_t rdU16(); uint32_t rdU32(); int32_t rdI32();
};
```

操作数读取直接推进 `ip`，小端序。生成器挂起时，`locals/cells/derefs/stack/ip/module` 被整体保存到 `GeneratorObj`，恢复时重建帧。

## 2. 主循环

`VM::run(prog)`：

1. 设置 `prog`、注册内置函数与模块；
2. 创建模块帧，调用 `execute()` 执行 `main_func`。

`VM::execute(Frame&)` 是核心：

```cpp
callStack.push_back(&frame);
try {
    while (true) {
        if (frame.ip >= code.size()) { callStack.pop_back(); return Value(); }
        uint8_t op = code[frame.ip++];
        switch (op) { ... }   // 逐指令分派
    }
} catch (...) {
    if (lastBacktrace.empty()) lastBacktrace = backtrace();
    callStack.pop_back();
    throw;
}
```

- 栈操作 `pop()` / `push()` 带下溢检查；
- 指令分派覆盖 [IR 文档](IR.md) 中全部指令；
- 运算、比较、索引、迭代等委托给 `obj.cpp` 中的通用实现；
- 函数走到代码末尾时隐式返回 `None`；
- `OP_HALT` 结束主程序。

### 2.1 关键指令处理

- `OP_PUSH_CONST`：按 `IRConst` 类型构造 `Value`；
- `OP_LOAD/CELL/DEREF/GLOBAL`：按 `VarKind` 读取，cell 为 `CellObj`，derefs 承接闭包变量；
- `OP_CALL*`：从栈上取出 callable 与参数（栈布局 `[func, self?, pos..., kw...]`），`OP_CALL_EXPAND` 用迭代器展开可迭代对象为位置参数，组装 `CallArgs` 后调用 `callValue()`；
- `OP_BUILD_*`：构造容器对象，`OP_BUILD_SLICE` 按 flags 设置 lower/upper/step；
- `OP_FOR_ITER` / `OP_GET_ITER`：迭代器推进，耗尽时跳转；
- `OP_YIELD`：检查 `frame.gen` 非空，把当前帧状态保存到生成器，返回 `yieldMark()`；
- `OP_RETURN`：先执行 `frame.defers`（LIFO），再返回值；
- `OP_IMPORT_*`：加载模块并压栈/取属性；
- 新特性指令见 [并发实现](CONCURRENCY.md)。

## 3. 调用

### 3.1 `callValue(callable, args)`

按 callable 类型分派：

- `FuncObj`（字节码函数）→ `callFunction()`；
- 内建/原生函数 → 直接调用 `native`；
- `ClassObj` → 构造实例：创建 `InstanceObj`，调用 `__init__`；
- `BoundMethodObj` → 把 `self` 插入参数首位后调用底层函数；
- 内建类型类对象 → 类型转换；
- 不可调用 → `TypeError`。

### 3.2 `callFunction(fn, args)`

1. 创建 `Frame`，`locals` 大小取 `irf.n_locals`；
2. `bindArgs()` 绑定参数（位置、关键字、默认值、`*args`、cell 初始化）；
3. **JIT 接入点**：若 `jit && enabled && !inGoroutine && !FF_GENERATOR && !disabled`，执行：

```cpp
JitFn jf = jit->lookup(&irf);
if (!jf) { jit->recordCall(&irf); jf = jit->lookup(&irf); }
if (jf) { /* 调用本地代码，处理返回值/错误回退 */ }
```

4. 未命中 JIT 则 `execute(frame)` 解释执行；
5. 生成器函数在首次调用时创建 `GeneratorObj` 而不立即执行。

### 3.3 `bindArgs(locals, irf, defaults, args, nameStrs)`

- 按 `n_params` 绑定位置参数（含被 `CALL_METHOD` 插入的 self）；
- 关键字参数按名字绑定；
- 缺失参数用 `defaults`（尾部对齐）；
- 多余位置参数在 `FF_VARARG` 时打包为元组；
- 为 cell 变量创建 `CellObj`（通过 `OP_MAKE_FUNCTION` 传入的 cell 列表）。

## 4. 生成器

```cpp
Value VM::generatorNext(GeneratorObj* g);
```

- 首次调用：从 `g->fn` 重建帧并 `execute()`；
- 后续调用：从 `g` 恢复 `locals/cells/derefs/stack/ip`，继续执行；
- `OP_YIELD` 保存状态并返回 yield 值；
- 执行结束抛 `StopIteration`；
- `await` 的实现复用此接口驱动到完成（见 [并发实现](CONCURRENCY.md)）。

## 5. 模块

- `loadModule(idx)`：按 `IRModuleEntry` 加载，结果缓存于 `loadedModules`（按 IR idx）；
  - `IRMOD_BUILTIN` → `builtinModule(name)`，惰性创建；
  - `IRMOD_FILE` → 执行对应模块函数得到 `ModuleObj`；
- `builtinModule(name)`：调用 `createBuiltinModule()` 并缓存于 `builtinModules`；
- 模块加载用 `modMutex` 保护，支持 goroutine 并发导入。

## 6. 内置注册

```cpp
void registerBuiltin(name, fn);             // 全局
void registerBuiltinInModule(m, name, fn);  // 模块内
bool findBuiltin(name, out);
Value makeNative(name, fn);                 // 包装为 FuncObj
```

`NativeFunction = std::function<Value(VM&, CallArgs&)>`，C++ lambda 直接作为内建函数实现。

## 7. 运行时编译

```cpp
Value doCompile(src, filename, mode);   // 调用 Compiler + serializeIR 生成 CodeObj
Value doExec(code, globals);            // 反序列化 IR 并执行模块函数
Value doEval(expr, globals);            // 编译为表达式并取结果
```

`compile` / `exec` / `eval` 内置函数由此实现，代码对象为 `CodeObj`（持有序列化 IR 字节）。

## 8. 错误与回溯

- `XError`（含文件/行/列）用于编译期错误；`RuntimeError` 用于运行时；
- `VM::callStack` 是 `thread_local vector<Frame*>`，每帧入栈/出栈；
- `backtrace()` 从栈顶到栈底生成 `File "x", line N, in func` 格式文本；
  - **文件名取帧所属模块的 `ModuleObj::path`**，不是主脚本名：子模块里的函数
    过去一律显示主脚本，导致「报错指向 `agent.x` 第 105 行，而那一行是空行」
    这类误导（行号来自子模块，文件名却来自主脚本）；
  - 主脚本的 `path` 是 `IRProgram::source_name`；绝对路径落在当前工作目录下时
    显示成相对路径（`world.x` 而不是 `/home/me/box/world.x`）。
- 异常传播时捕获并把最内层回溯存入 `lastBacktrace`，同时把最内层帧的文件/行
  记入 `lastErrorFile` / `lastErrorLine`，供 CLI 在错误消息下面直接打印那一行源码；
- `runtimeError(msg)` 抛出 `RuntimeError`，位置信息取当前帧的 `lineTable`。

## 9. 扩展与统计

- `loadExtension(path)` / `loadEmbeddedExtensions(exts)` 见 [打包与扩展实现](PACKAGING.md)；
- `traceMode` 打开时，主循环打印指令跟踪；
- `insnCount`、`jitCompiled`、`jitHits` 记录执行统计；
- `jitRegions` 保存 JIT 分配的可执行内存，析构时释放。
