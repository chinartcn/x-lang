# 并发实现

对应源码：`compiler.cpp`（代码生成）、`vm.cpp`（运行时）、`obj.h/.cpp`（通道对象）。

x-lang 的并发由五个特性组成：`go`、`chan`、`select`、`await`、`defer`。它们共享一套指令扩展，但实现机制各不相同。

## 1. `go` — goroutine

### 1.1 编译

`go f(args)` 编译为：求值 callable 与参数 → `OP_GO`，操作数 `u8 isMethod, u16 npos, u16 nkw, nkw*u32 kw_name_idx`。栈布局 `[func, self?, pos..., kw...]`，与普通调用一致。

### 1.2 运行时

`VM::execute()` 的 `OP_GO` 分支：

```cpp
std::thread([this, callable, args]() mutable {
    try { callValue(callable, args); }
    catch (XError& e) { fprintf(stderr, "goroutine 错误: %s\n", e.what()); }
}).detach();
```

- 新线程调用 `callValue()`，线程 `detach`；
- 异常只打印到 stderr，不影响主线程；
- `VM::inGoroutine` 标志在 goroutine 内禁用 JIT，避免并发编译问题；
- `callStack` 为 `thread_local`，每个 goroutine 有独立回溯栈。

## 2. `chan` — 通道

### 2.1 对象

`ChanObj` 持有：

- 缓冲队列（容量由 `make(chan T, cap)` 指定，默认 0）；
- 互斥量与条件变量，支持阻塞与超时；
- 方法：`send`、`recv`、`try_send`、`try_recv`、`close`、`__len__`、`__iter__`。

### 2.2 创建

`make(chan T, cap)` 由 `builtins.cpp` 注册：检查第一个参数为以 `"chan"` 开头的字符串，取第二个整数参数为容量，构造 `ChanObj(cap)`。

### 2.3 指令

| 指令 | 行为 |
|------|------|
| `OP_CHAN_SEND` | 弹出 value 与 channel，调用 `ChanObj::send()`（阻塞） |
| `OP_CHAN_RECV` | 弹出 channel，调用 `recv()`；通道关闭且空时压 `None` |
| `OP_CHAN_TRY_RECV` | 非阻塞：成功压 `[value, true]`，失败压 `[None, false]` |
| `OP_CHAN_TRY_SEND` | 非阻塞：压入 `bool` 表示成功与否 |

## 3. `select` — 多路选择

`select` 编译为对多个通道的**非阻塞尝试序列**：

- 每个 `case ch <- v:` → `OP_CHAN_TRY_SEND` + 成功跳转；
- 每个 `case v <- ch:` → `OP_CHAN_TRY_RECV` + 成功跳转；
- 全部失败 → `default` 分支或阻塞等待（循环重试，具体实现在编译器的 select 生成逻辑中）。

它不使用操作系统级的 `select()` 调用，而是基于通道的非阻塞原语轮询。

## 4. `await` — 协程

### 4.1 编译

`await expr` 编译为：生成 `expr` 的值 → `OP_AWAIT`。

### 4.2 运行时

`OP_AWAIT` 分支：

```cpp
Value v = pop();
if (v.isObj() && v.u.obj->type == ObjType::Generator) {
    auto* g = v.as<GeneratorObj>();
    Value last;
    try {
        while (true) last = generatorNext(g);   // 驱动到完成
    } catch (XError&) { /* StopIteration */ }
    push(last);                                  // 最后一个 yield 值
} else {
    push(v);                                     // 非生成器直接返回
}
```

- 被 `await` 的值若是生成器，被驱动到完成，取最后一个 `yield` 值作为结果；
- 非生成器值原样返回；
- `async def` 本质上是生成器函数（含 `await` 的函数被标记为生成器以支持挂起），`await` 负责驱动其执行。

### 4.3 生成器挂起

`OP_YIELD` 在 `frame.gen` 非空时，把当前帧的 `locals/cells/derefs/stack/ip/module` 保存到 `GeneratorObj`；`generatorNext()` 恢复这些状态继续执行。`await` 复用此机制。

## 5. `defer` — 延迟执行

### 5.1 编译

`defer f(args)` 与 `go` 类似，编译为 `OP_DEFER`（共用 `isMethod/npos/nkw` 操作数格式）。

### 5.2 运行时

- `OP_DEFER` 分支：把 `(callable, args)` 压入当前帧的 `defers` 向量；
- `OP_RETURN` 分支：**逆序（LIFO）**遍历 `frame.defers`，逐个 `callValue()`；单个 defer 抛错只打印到 stderr，不影响返回值；执行后清空 `defers`。

```cpp
for (auto it = frame.defers.rbegin(); it != frame.defers.rend(); ++it) {
    try { callValue(it->first, it->second); }
    catch (XError& e) { fprintf(stderr, "defer 执行错误: %s\n", e.what()); }
}
frame.defers.clear();
```

## 6. 线程安全

| 机制 | 说明 |
|------|------|
| `thread_local callStack` | 每个线程独立回溯栈，避免并发执行时帧指针串扰 |
| `modMutex` | 模块加载/创建加锁（`loadModule`），避免 goroutine 并发导入重复创建 |
| `inGoroutine` | goroutine 内禁用 JIT，规避 JIT 引擎缓存与代码生成的竞态 |
| `ChanObj` 内部锁 | 通道队列用互斥量 + 条件变量保护，支持多生产者/消费者 |
| 对象引用计数 | 非原子 `refcount`；共享对象跨线程传递时需使用者注意（现阶段约定：goroutine 参数按值复制 `Value`，对象由 VM 管理） |

## 7. 与解释器的集成

所有并发指令都直接嵌入 `VM::execute()` 的主 `switch`，与其他指令共用求值栈与帧结构。`go` 创建新线程但复用 `callValue()`，因此 goroutine 可以调用任意函数（包括用户函数、内建函数、类构造）。

## 8. 限制

- `go` 无返回值、无 join 机制，需通过 `chan` 通信；
- `await` 是“驱动到完成”的协程，不是可挂起的多任务调度；
- `select` 为轮询实现，公平性与实时性不作保证；
- 引用计数非原子，跨线程共享可变对象需谨慎。
