# 性能整改记录（对应《性能与 JIT 优化探索》）

本文档记录该优化提案中**已落地**的部分、实测收益、未落地部分的判断依据，以及
可复现的基准方法。所有数字都是本机实测（best-of-3，毫秒），基准源码在 `bench/`。

## 1. 基准与复现

```bash
make -j                                   # 构建 build/native/lax
bench/run.sh                              # 6 个基准，各跑 3 次取最小墙钟
bench/run.sh --no-jit                     # 只看解释器路径
LAX_SAMPLE=1 ./build/native/lax run bench/attr.x          # 1ms PC 采样
LAX_JIT_STATS=1 ./build/native/lax run --jit-threshold 1 bench/call.x
```

同一台机器、同一时段背靠背跑的两轮（避免「早上 vs 晚上」的机器噪声），
best-of-3 毫秒：

| 基准     | 测什么                   | 解释器前 → 后    | JIT 前 → 后     | 提速    |
| ------ | --------------------- | ------------ | ------------- | ----- |
| arith  | 纯整数 `while` 运算        | 351 → 364    | 42 → 42       | —     |
| attr   | `p.x` / `p.y` 读写      | 317 → 317    | **142 → 51**  | 2.8×  |
| call   | `s = add(s, i)`       | 314 → 274    | **175 → 138** | 1.27× |
| dict   | 500k 次 dict 写入 + 读取   | 523 → 252    | **453 → 175** | 2.6×  |
| method | `l.append(i)`         | 316 → 306    | 193 → 184     | 1.05× |
| str    | `str(i)` + `len`      | 108 → 105    | 56 → 56       | —     |

「前」是本轮整改开始时的构建（已包含上一轮缺陷修复），「后」是本次提交。
dict 的 JIT 数在 152–175ms 之间波动（50 万条目对内存布局/分配器状态敏感），
attr 在 40–52ms 之间波动；表里取同批次的一次运行。arith（解释器 351→364 属 ±4%
噪声）与 str 没有实质变化，说明这些改动只作用于它们该作用的路径。

## 2. 已落地

### 2.1 属性访问：JIT 内联隐藏类单态 IC（提案 B1，收益最大）

现状问题：`LOAD_ATTR` / `STORE_ATTR` 全走 `auxCall → lax_jit_*_attr → VM::opLoadAttr
→ loadAttr`。采样显示 `attr` 基准里 **55%** 的时间在「助手 → 解释器指令 → 属性查找」
这条链上，JIT 只占 41%。

实现（`jit.h` 的 `JitAttrIC`、`jit.cpp` 的 `lax_jit_*_attr_ic`、`jit_sljit.cpp` 的
`loadAttrIC/storeAttrIC`）：

- 编译期为函数的每条属性指令分配一份 `JitAttrIC{shape, slot, nameIdx}`，
  地址以立即数编进机器码（块由 `JitEngine` 持有，随代码释放）。
- 生成码内联判定：`tag==OBJ` ∧ `*(u8*)(obj+type)==Instance` ∧ `obj->shape == ic->shape`
  ∧ `ic->slot*16 < slots 字节长度` → 直接从 `slots[slot]` 取值/写值。
  命中路径只有「两次比较 + 一次数组下标 + 一次 incref/decref 调用」。
- 任一条不满足 → 跳通用助手 `lax_jit_*_attr_ic`，它在命中实例槽时**回填 IC**，
  于是同一处属性访问从第二次起走机器码。
- 所有权：LOAD 先写槽再 `lax_jit_incref`（中间无分配/回调，不存在悬空窗口）；
  STORE 先读旧值 → 搬入字段槽 → 清空栈槽 → 释放旧值，顺序与解释器一致。

Shape 一经创建不可变且进程内永不释放，因此「Shape 指针相同 ⇒ 槽号相同」是硬保证。
32 位目标没有这条快路径（载荷要走浮点寄存器中转，收益抵不上复杂度）。

`attr` 基准 142ms → **51ms**（提案估算 40–60ms，实测落在区间内；重复运行在 40–52ms
间波动）。

### 2.2 字典 / 集合：索引去 `vector` 化（提案 D1）

原实现 `std::unordered_map<uint64_t, std::vector<size_t>>`：每个哈希桶一个
`std::vector`，零冲突时也要为桶单独堆分配，rehash 时逐个析构/搬运。
500k 元素 dict = 500k 次桶分配，采样里 22% 时间耗在 `_M_rehash / clear / 桶分配`。

改为 `HashIndex`（`obj.h`）：单块连续数组 + 线性探测 + 墓碑删除，同哈希不同 key
的条目各占一个槽（探测序列天然把它们串起来）。`dict` 基准 453ms → **175ms**，
解释器路径 523ms → 252ms。

### 2.3 函数调用：父帧栈切片直接绑定（提案 A1/A2/A4）

采样显示调用开销分散在 `callFunction` / `bindArgs` / `CallArgs` 增长 /
`locals.resize` / `derefs` 拷贝上，没有单一热点。改动：

- 新增 `VM::callFast(fn, argv, npos)`：实参是父帧值栈上的连续切片，直接绑定进
  新帧 `locals`，**完全跳过 `CallArgs`**。只覆盖「普通用户函数 + 纯位置参数」，
  其余形态（内建函数、`*args`/`**kwargs`、生成器、泛型约束、缺参数需要报错文案）
  回退通用路径，语义只有一份实现。
- `callFunction` 里的 JIT 分派 / 调用栈维护抽成 `VM::execFrame`，两条路径共用。
- 通用路径补 `args.pos.reserve(npos+1)`（方法调用还要插 self，不预留必然重新分配）。
- `frame.derefs = fn->cells` 在 `fn->cells` 为空（绝大多数函数）时整体跳过。
- `n_cells == 0` 时不再走 cell 分配与 `syncCellParams` 循环。

`call` 基准 175ms → **138ms**（解释器 314 → 274）。

### 2.4 select：事件驱动等待替代 1ms 轮询（提案外，缺陷清单遗留项）

原实现「全部 case 未就绪 → `sleep(1ms)` → 重试」：等待期间空转 CPU，且有最高
1ms 的响应延迟。

现在：循环体开头先采样进程级「通道代数」（`__chan_seq()`），尝试完所有 case 仍
无就绪时 `__chan_wait(snap)` 阻塞到代数变化；任何通道的收发/关闭都会推进代数并
唤醒等待者（`ChanObj::send/recv/trySend/tryRecv/close` 全部 `chanBumpSeq()`）。
采样在尝试**之前**，因此不存在「变化发生在尝试之后、等待之前」的丢失唤醒；
另有 200ms 兜底超时，仅用于「某条路径漏了通知」时退回轮询语义。

顺带修正了无缓冲通道的握手语义：改为「在途槽容量 1、发送方等对端取走才返回」，
发送方仍然同步，而接收方（含 select 的非阻塞尝试）只需看槽里有没有值。
原语义要求"先有接收者在等待"，select 只做非阻塞尝试、不会登记为等待者，于是
`select` + 阻塞发送方会双双挂死。

实测：等待 0.3s 的 select，进程 CPU 占用从 ~30%（1ms 轮询）降到 0%。

### 2.5 推导式变量作用域（缺陷清单遗留项）

`[x for x in ...]` 的循环变量此前泄漏到外层作用域。现在每个 target 名字在**当前
函数**里另分配一个匿名 slot，并把「名字 → 变量信息」表临时指向它，推导式结束
（含嵌套）后还原。不重建 `Scope`：cellvars/freevars 在 resolve 阶段已定稿。
已知局限（已在代码注释标注）：外层同名变量已被 cell 化时，推导式体内的嵌套函数
仍捕获外层 cell —— 该捕获关系在 resolve 阶段就已确定。

### 2.6 其他已落地项

| 提案 | 内容 |
| --- | --- |
| B3 | 类层次成员查找去掉 `std::function` 递归（每次未命中都会构造一个 ≥32B 的 `std::function`），改为普通递归函数；实例快路径提到 `loadAttr` 最前面，命中时只碰「类型比较 + IC 槽查找 + 数组下标」 |
| C1' | 模块全局表的键早就是编译期算好的 uid（无字符串哈希）；本轮未改成稠密数组，见 §4 |
| E2/E3 | `hasLoop` 计入 `OP_FOR_ITER` 回边；`CALL_EXPAND` 不再进 JIT 白名单（此前放行但无 `translate` 分支，每次翻译失败并**永久 disabled**） |
| E4 | `JitTlCache` 带代际号，`~JitEngine` 自增使所有线程的命中缓存整体失效 |
| E5 | 只为「可能抛错」的指令写 `frame->ip`；属性 IC 快路径不写（助手带 ipOff） |
| F1–F3 | 分配器区域耗尽标志（避免每次分配抢锁）、`classOf(0)` 归入最小类、释放时类号越界校验 |
| 并发门禁 | `TaskState::done` 改 `std::atomic<bool>`：`t.done()` 是无锁窥视、任务线程在另一把锁内置位，普通 `bool` 构成数据竞争（TSAN 报 `vm.cpp:1224` 写 / `1194` 读）。同时 `make test-san` / `test-asan` 补上失败判定——此前只 grep 打印、不看退出状态，断言中途失败也只是"少打印一行 PASSED"，门禁形同虚设 |

## 3. 验证

- `make test`：ALL TESTS PASSED，含 20 个用例的**三模式一致性**（`--jit-threshold 1`
  / 默认 / `--no-jit` 逐字节相同）。
- `tests/fixes.x` 新增回归：推导式作用域（模块级/函数级/嵌套）、select 与无缓冲
  通道握手、select 的 default 分支、属性 IC 的形状变化/删字段/同类不同序/
  类属性回落/`__class__`/`__dict__`。
- `tests/regression.x` 的 `assert not t.done()` 原本依赖调度：任务函数是纯计算，
  TSAN 构建下子线程常在 `go` 返回前就跑完，断言必失败（与本次改动无关，改动前的
  基线同样失败）。改为任务函数先 `time.sleep(0.05)`，断言强度不变。
- `make test-asan`（ASAN+UBSan）、`make test-san`（TSAN）：`regression.x` /
  `concurrency_api.x` / `fixes.x` 三份用例零 UAF / 越界 / UB / 数据竞争，两个门禁
  现在都会在「缺 PASSED 标记」或「出现 sanitizer 警告」时直接失败。
  LSan 残留 26647 / 15602 / 75959 字节。这些都是进程退出时的全局常量池与编译期
  作用域残留，不在门禁内：`regression.x` 在本轮 src 改动**之前**是 23127 字节，
  差值来自用例新增的 `import time`，JIT 属性 IC 与字典索引没有增加泄漏。

## 4. 未落地项与判断

| 提案 | 状态 | 理由 |
| --- | --- | --- |
| C1 模块全局改稠密数组 | 未做 | 全局名已是 uid 键（无字符串哈希），剩余开销是 `unordered_map` 的节点跳转。改成稠密数组需要处理「uid 进程内唯一但稀疏」以及 goroutine 并发读写下的页表增长，改动面覆盖 import / exec / 反射，收益（call 基准约 8% 中的一部分）与风险不匹配 |
| C2 JIT 内联全局单态 IC | 未做 | 与 B1 同一套机制，但全局读要兼顾 `g_sharedRefs` 下的锁语义，先落地 B1 观察收益更稳 |
| D2 预增长/reserve | 未做 | 字典构造点（`{k:v for ...}`、`dict(...)`）通常不知道容量；`HashIndex` 已把扩容次数降到 2 的幂次增长，rehash 成本从「搬运一堆 vector」变成「搬运一个 POD 数组」 |
| E6 refcount 内联 | 未做 | 需要非原子与原子两条生成路径，且 `g_sharedRefs` 是运行期切换的：JIT 代码在编译期无法知道，内联后必须保证「切换点之前编译的代码仍然正确」，风险高于收益 |
| G1 计算 goto | 未做 | 现代编译器对稠密 `switch` 已生成跳转表，需实测才有结论，列为实验项 |
| method 基准 | 部分 | `l.append(i)` 剩余开销主要是 2M 次 append 引起的列表扩容 + 内建方法查表，与调用/属性两条主线的优化不重叠 |

## 5. 基准源码

`bench/arith.x`、`attr.x`、`call.x`、`dict.x`、`method.x`、`str.x`，驱动脚本
`bench/run.sh`。
