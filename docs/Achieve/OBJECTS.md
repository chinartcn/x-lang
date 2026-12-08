# 对象模型实现

对应源码：`src/value.h`、`src/obj.h`、`src/obj.cpp`、`src/builtins.cpp`。

## 1. 值表示

```cpp
enum : uint64_t { TAG_NONE = 0, TAG_BOOL = 1, TAG_INT = 2, TAG_FLOAT = 3, TAG_OBJ = 4 };

struct Value {
    uint64_t tag;
    union Payload { bool b; int64_t i; double d; Obj* obj; } u;
};
```

- `Value` 为 16 字节（tag + 8 字节载荷），JIT 友好；
- 标量（None/bool/int/float）直接内联，无需堆分配；
- 对象通过 `Obj*` 表示，侵入式引用计数；
- 类型判断：`isInt()` / `isFloat()` / `isBool()` / `isNone()` / `isObj()` / `isNum()` / `isTrue()`；
- `as<T>()` 模板按 `ObjType::T` 转换指针。

## 2. 对象基类与引用计数

```cpp
struct Obj {
    ObjType type;
    std::atomic<uint32_t> refcount;   // 原子化：goroutine 间共享对象安全
    void incref() { refcount.fetch_add(1, std::memory_order_relaxed); }
    void decref() {
        if (refcount.fetch_sub(1, std::memory_order_acq_rel) == 1) delete this;
    }
    uint32_t useCount() const { return refcount.load(std::memory_order_acquire); }
};
```

引用计数改造为原子操作后，TSAN 不再报告 `incref/decref` 的数据竞争。`Value(Obj*)` 构造**不自动 incref**（接管语义），共享对象时需显式 `incref()`；`Value` 析构/赋值时按语义 `decref()`。JIT 通过 `lax_jit_release()` 调用 `decref()`。

## 3. ObjType

```cpp
enum class ObjType : uint8_t {
    Str, List, Tuple, Dict, Set, Range,
    Func, NativeFunc, Class, Instance, BoundMethod,
    Cell, Generator, Iterator, File, Module, Code, Slice,
    Pattern, RegexMatch, ExceptionObj, Token, AstNode, ArgParser, ArgNamespace,
    BoundProperty, EnumItem, Channel, Code2,
    Int, Float, Bool, NoneType   // 仅用于内建类型类对象
};
```

## 4. 主要对象结构

| 对象 | 关键字段 |
|------|----------|
| `StrObj` | `std::string s` |
| `ListObj` / `TupleObj` | `vector<Value> items` |
| `DictObj` | `vector<pair<Value,Value>> entries`（保序）+ `unordered_map<uint64_t, vector<size_t>> index`（hash → 下标） |
| `SetObj` | `vector<Value> items` + hash 索引，支持 `add/contains/remove` |
| `RangeObj` | `start, stop, step` |
| `SliceObj` | `lower, upper, step`（Value） |
| `ModuleObj` | `name`、`unordered_map<string, Value> attrs` |
| `CellObj` | `Value v`（闭包捕获变量） |
| `FuncObj` | `const IRFunc* fn` 或 `NativeFunction native`、`defaults`、`cells`、`module`、反射元数据（参数名/注解、doc、typeParams） |
| `ClassObj` | `name`、`bases`、`methods`、`attrs`、isInterface/isEnum/isBuiltin、interfaces、注解 |
| `InstanceObj` | `ClassObj* cls`、`attrs` |
| `BoundMethodObj` | `Value self`、`Value func` |
| `GeneratorObj` | `FuncObj* fn`、started/done、挂起的帧状态（locals/cells/derefs/stack/ip/module） |
| `IteratorObj` | `Kind`（ListIt/StrIt/DictIt/SetIt/RangeIt/GenIt/MapIt/FilterIt/ZipIt/EnumIt/ReversedIt/CustomIt）、`Value src`、`index` |
| `ChanObj` | 缓冲队列、互斥量/条件变量（见 [并发实现](CONCURRENCY.md)） |
| `CodeObj` | 序列化 IR 字节（compile 产物） |

`ClassObj` 的 `isBuiltin` / `builtinType` 标记内建类型类对象（`int`/`str`/...），供 `isinstance` 与类型转换使用。

## 5. 通用操作

`obj.cpp` 提供 VM 指令依赖的通用函数：

| 函数族 | 职责 |
|--------|------|
| `strValue/reprValue/typeNameOf` | 字符串化、可读表示、类型名 |
| `binaryOp/vm2` | 二元运算：数值快路径、字符串/列表/元组拼接与重复、容器运算、自定义 `__add__` 等 |
| `compare` | 比较运算：数值、字符串、容器、身份（is）、成员（in） |
| `loadAttr/storeAttr/delAttr` | 属性访问：实例 → 类 → 基类 → 内建方法表，含 `BoundProperty` |
| `getIndex/setIndex` | 下标访问：字符串、列表、元组、字典、自定义 `__getitem__` |
| `makeIterator/iterNext` | 迭代器构造与推进（各 Kind 分支） |
| `nativeMethodsFor(ObjType)` | 返回该类型的方法表 |
| `builtinTypeClass(ObjType)` | 获取/创建内建类型类对象 |

## 6. 方法表

每种内建类型的方法以静态 `unordered_map<string, NativeMethod>` 注册：

```cpp
using NativeMethod = std::function<Value(VM&, Value self, CallArgs&)>;
```

例如字符串方法表：

```cpp
{ "upper", [](VM&, Value s, CallArgs&) { ... } },
{ "lower", ... }, { "split", ... }, { "replace", ... }, ...
```

`NativeMethod` 的第一个参数是 `self`（`Value`），后续参数通过 `CallArgs` 传递。`loadAttr()` 在内建对象上找不到实例属性时，查对应方法表并包装为 `BoundMethodObj`。

标量类型（int/float）的方法在 `loadAttr()` 中特判（`ObjType::Int/Float` 返回 `nullptr`，走标量分支），方法如 `bit_length()`、`is_integer()`。

## 7. 调用协议

```cpp
struct CallArgs {
    vector<Value> pos;
    vector<pair<string, Value>> kw;
    Value get(const string& name, int idx, Value def = Value()) const; // 先 kw 后 pos
    int argc() const;
    bool has(const string& name) const;
};
```

内建函数签名 `NativeFunction = std::function<Value(VM&, CallArgs&)>`，通过 `VM::registerBuiltin()` 注册。

## 8. 内置函数实现

`builtins.cpp` 的 `registerBuiltins(vm)` 注册约 50 个全局函数：

- 输出/输入：`print`（支持 `sep`/`end`）、`input`；
- 反射：`type`、`len`、`isinstance`、`issubclass`、`hasattr/getattr/setattr/delattr`、`dir`、`callable`、`hash`、`repr`、`id`、`locals/globals`；
- 转换：`int`（另有 `str/float/bool/list/tuple/set/dict/range` 作为内建类型类对象注册）；
- 数学/聚合：`abs/round/pow/min/max/sum`；
- 序列：`sorted/reversed/enumerate/zip/map/filter/iter/next/all/any`；
- 字符串：`chr/ord/hex/oct/bin/format`；
- 文件/元编程：`open`、`compile/exec/eval`、`sleep1ms`、`make`。

### 8.1 装箱类型

`makeBoxClass(name, scalar)` 创建 `isBuiltin=true` 的 `ClassObj`，`__init__` 把值存入实例的 `attrs["value"]`，`Integer/Double/Boolean/String` 由此产生，支持与标量的转换/比较。

### 8.2 内建类型类对象

```cpp
vm.builtins["str"]   = builtinTypeClass(ObjType::Str);
vm.builtins["int"]   = builtinTypeClass(ObjType::Int);
// ... float/bool/list/tuple/set/dict/range
```

这些对象可调用（执行转换）、可用于 `isinstance` 判断。

## 9. 内置模块注册

`createBuiltinModule(vm, name)` 按模块名创建 `ModuleObj` 并注册函数：

| 模块 | 关键实现 |
|------|----------|
| `sys` | `argv`（由 `vm.argv` 构造）、`platform`（条件编译）、`version`、`exit` |
| `os` | `getcwd`、`listdir`（`opendir/readdir`）、`remove`、`path_join` |
| `math` | `sqrt/sin/cos/tan/log/log2/log10/exp/pow/floor/ceil/fabs/atan2/degrees/radians`、`pi/e/inf` |
| `json` | `dumps`（递归 `dump` lambda）、`loads`（递归下降 JSON 解析器） |
| `time` | `time`、`sleep`、`perf_counter` |
| `random` | `random`、`randint`、`choice`、`seed` |
| `re` | `match/search/fullmatch/findall/finditer/sub/split`，内部 `PatternObj`/`RegexMatchObj` |
| `argparse` | `ArgumentParser`、`parse` |
| `ast` | `parse`（调用 Lexer/Parser）、`dump`、`walk`、`literal_eval` |
| `tokenize` | `tokenize`（调用 Lexer） |

模块由 `VM::builtinModule()` 惰性创建并缓存于 `builtinModules`。

## 10. 名称解析

`getGlobal/setGlobal` 查当前帧的 `module->attrs`，找不到再查 `vm.builtins`。`OP_LOAD_GLOBAL` 走此路径。
