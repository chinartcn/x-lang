# fixes.x - 针对代码审查报告（commit e0fccec）所修缺陷的回归用例
#
# 每个用例对应报告里的一条缺陷，之前都会崩溃 / 报错 / 静默给出错值。
# 全部通过则打印 FIXES PASSED。
#
# 注意：本文件也会被 make test 的「JIT 一致性」检查跑，
# 因此必须在 --no-jit / 默认 / --jit-threshold 1 三种模式下输出完全一致。

# ---------- 1.1 JIT 隐式返回 None ----------
# 函数以 `if cond: return x` 结尾、无末尾 return 时，条件不成立应返回 None。
def maybe(x):
    if x < 0:
        return 1
for i in range(12):          # 超过 JIT 阈值，确保走到编译后的代码
    maybe(i)
assert maybe(1) is None
assert maybe(-1) == 1

# ---------- 1.2 __bool__ 抛异常必须可捕获（不能 abort） ----------
class BadBool:
    def __bool__(self):
        raise ValueError("boom")
def want(c):
    if c:
        return 1
    return 0
caught = ""
try:
    for i in range(12):
        want(BadBool())
except ValueError as e:
    caught = "ok"
assert caught == "ok"

# ---------- 1.3 自引用结构比较不能段错 ----------
a = []
a.append(a)
b = []
b.append(b)
assert (a == b) == True
d1 = {}
d1["self"] = d1
d2 = {}
d2["self"] = d2
assert (d1 == d2) == True

# ---------- 1.4/1.5 __class__ 与局部类的生命周期 ----------
def build_local():
    class Local:
        def tag(self):
            return "local"
    return Local()
obj = build_local()
assert obj.tag() == "local"
for i in range(500):
    assert obj.tag() == "local"
    assert obj.__class__ == obj.__class__
class Base:
    def hello(self):
        return "base"
class Derived(Base):
    pass
dv = Derived()
assert dv.hello() == "base"
for i in range(500):
    assert dv.__class__ is Derived

# ---------- 1.6 深递归抛 RecursionError 而不是段错 ----------
def infinite(n):
    return infinite(n + 1)
deep_err = ""
try:
    infinite(0)
except Exception as e:
    deep_err = "ok"
assert deep_err == "ok"

# ---------- 1.7 INT64_MIN // -1 与 % -1 ----------
imin = -9223372036854775807 - 1
ovf = ""
try:
    x = imin // -1
except Exception as e:
    ovf = "ok"
assert ovf == "ok"
assert imin % -1 == 0
assert 9223372036854775807 // -1 == -9223372036854775807

# ---------- 1.8 / 2.1 常量折叠：不能打死编译器，且精度正确 ----------
assert ((-9223372036854775807 - 1) % -1) == 0
assert (9223372036854775807 // 3) == 3074457345618258602
assert (7 // 2) == 3
assert (-7 // 2) == -4

# ---------- 1.10 标签缩进块不能丢语句 ----------
seen = []
outer:
    pre = 99
    for i in range(3):
        seen.append(i)
assert seen == [0, 1, 2]
assert pre == 99

# ---------- 1.12 struct.unpack 越界必须报错 ----------
import struct
short_err = ""
try:
    struct.unpack(">Q", "a")
except Exception as e:
    short_err = "ok"
assert short_err == "ok"
assert struct.unpack(">Q", "\x00\x00\x00\x00\x00\x00\x00\x07") == [7]

# ---------- 2.3 负步长切片 ----------
assert (1, 2, 3)[::-1] == (3, 2, 1)
lst = [1, 2, 3, 4]
assert lst[::-1] == [4, 3, 2, 1]
assert lst[::-2] == [4, 2]
copied = [1, 2, 3]
del copied[::-1]
assert copied == []

# ---------- 2.6 *args 与 **kwargs 同时存在 ----------
def both(a, *rest, **kw):
    return [a, rest, kw]
assert both(1, 2, 3)[1] == (2, 3)
assert both(1, 2, k=9)[2]["k"] == 9

# ---------- 2.7 select 发送分支 ----------
sch = make(chan int, 1)
sent = []
select:
    case sch <- 5:
        sent.append("send")
    default:
        sent.append("default")
assert sent == ["send"], str(sent)
assert <-sch == 5

# ---------- 2.5 switch 里的 continue 生效 ----------
picked = []
for i in range(6):
    switch i:
        case 1:
            continue
        case 3:
            continue
        default:
            picked.append(i)
assert picked == [0, 2, 4, 5], str(picked)

# ---------- 2.9 自 extend ----------
selfl = [1, 2]
selfl.extend(selfl)
assert selfl == [1, 2, 1, 2]
selfb = bytearray("ab")
selfb.extend(selfb)
assert len(selfb) == 4

# ---------- 2.2 生成器耗尽与内部错误 ----------
def gen():
    yield 1
gi = gen()
assert next(gi) == 1
stop_ok = ""
try:
    next(gi)
except StopIteration:
    stop_ok = "ok"
assert stop_ok == "ok"

def badgen():
    yield 1
    x = 1 // 0
    yield 2
inner_err = ""
try:
    for v in badgen():
        pass
except Exception:
    inner_err = "ok"
assert inner_err == "ok"

# ---------- 2.8 正则不泄漏、缺参报错 ----------
import re
assert re.search("b", "abc") is not None
assert re.findall("\\d+", "a1b22") == ["1", "22"]
for i in range(2000):
    re.search("zzz", "abc")
re_err = ""
try:
    re.search("a")
except Exception:
    re_err = "ok"
assert re_err == "ok"

# ---------- 2.17 整数常量溢出必须报错 ----------
# （编译期拒绝，见 tests/fixes_overflow.x — 这里只验证合法边界可用）
assert 9223372036854775807 == 9223372036854775807

# ---------- 2.20 JSON 嵌套深度 ----------
import json
depth_err = ""
deep = "["
for i in range(1500):
    deep += "["
try:
    json.loads(deep)
except Exception:
    depth_err = "ok"
assert depth_err == "ok"
assert json.loads("[1, 2, 3]") == [1, 2, 3]

# ---------- 3.x list.index 未命中必须 ValueError ----------
idx_err = ""
try:
    [1, 2, 3].index(9)
except ValueError:
    idx_err = "ok"
assert idx_err == "ok"
assert [1, 2, 3].index(2) == 1

# ---------- 3.x sort(reverse=True) 必须保持稳定 ----------
class Item:
    def __init__(self, k, tag):
        self.k = k
        self.tag = tag
items = [Item(1, "a"), Item(1, "b"), Item(0, "c"), Item(1, "d")]
items.sort(key=lambda p: p.k, reverse=True)
tags = [p.tag for p in items]
assert tags == ["a", "b", "d", "c"], str(tags)

# ---------- 3.x pow(x, y, mod) / sum(start) / chr / hex ----------
assert pow(2, 10, 1000) == 24
assert pow(3, 100, 97) == 81
assert sum([1, 2, 3], 10) == 16
assert sum([[1], [2]], []) == [1, 2]
assert chr(65) == "A"
assert chr(0x4E2D) == "中"
assert hex(-255) == "-0xff"
assert oct(-8) == "-0o10"
assert bin(-5) == "-0b101"

# ---------- 2.x 语义修正（与 Python 对齐） ----------
# int 与等值 float 必须同 hash，否则 dict/set 查不到
assert 2**53 == 2.0**53
assert hash(2**53) == hash(2.0**53)
dh = {}
dh[2**53] = "x"
assert dh[2.0**53] == "x"
assert 2.0**53 in {2**53}

# rsplit 从右切并遵守 maxsplit
assert "a,b,c".rsplit(",", 1)[0] == "a,b"
assert "a,b,c".rsplit(",", 1)[1] == "c"

# strip 系列的 chars 参数
assert "hello".lstrip("he") == "llo"
assert "hello".rstrip("lo") == "he"
assert "xxhixx".strip("x") == "hi"

# find/rfind 的 start/end
assert "abcabc".find("c", 2) == 2
assert "abcabc".find("c", 0, 2) == -1
assert "abcabc".rfind("a", 0, 4) == 3

# 混型比较必须报错，不能按 repr 静默排序
mixed_err = ""
try:
    sorted([3, "a", 2])
except TypeError as e:
    mixed_err = "ok"
assert mixed_err == "ok"
assert sorted([3, 1, 2]) == [1, 2, 3]
assert sorted([2**53, 2**53 + 1])[1] == 2**53 + 1

# 负数底数 + 非整数指数：无实数结果，必须报错而不是 NaN
negpow_err = ""
try:
    v = (-1) ** 0.5
except ValueError as e:
    negpow_err = "ok"
assert negpow_err == "ok"
assert (-8) ** 2 == 64

# 迭代期间修改 dict/set 必须报错（只替换 value 允许）
mut_err = ""
dmut = {"a": 1}
try:
    for k in dmut:
        dmut["b"] = 2
except Exception as e:
    mut_err = "ok"
assert mut_err == "ok"
dkeep = {"a": 1}
for k in dkeep:
    dkeep[k] = 99
assert dkeep["a"] == 99

# 锁：非持有者 release 被拒绝
lk = Lock()
lk.acquire()
lk.release()
rel_err = ""
try:
    lk.release()
except Exception as e:
    rel_err = "ok"
assert rel_err == "ok"

# 解包（容器按引用读，不再整体拷贝）
u1, u2 = [10, 20]
assert u1 == 10 and u2 == 20
u3, u4, u5 = (3, 4, 5)
assert u3 + u4 + u5 == 12

print("FIXES PASSED")

# ================= 性能整改后新增的回归（作用域 / select / 属性 IC）=================

# 1) 推导式循环变量是推导式私有的，不得泄漏到外层（Python 3 语义）
gx = 5
glist = [gx for gx in range(3)]
assert glist == [0, 1, 2]
assert gx == 5

def _comp_scope(x):
    r = [x * 2 for x in range(4)]
    return r, x
_rs, _rx = _comp_scope(99)
assert _rs == [0, 2, 4, 6] and _rx == 99

def _comp_scope2():
    y = 1
    z = {y: y for y in range(2)}
    s = {y for y in range(2)}
    return y, z, s
_cy, _cz, _cs = _comp_scope2()
assert _cy == 1 and _cz == {0: 0, 1: 1} and _cs == {0, 1}
# 嵌套推导式：内外层同名变量互不干扰
assert [[i * j for j in range(3)] for i in range(2)] == [[0, 0, 0], [0, 1, 2]]

# 2) select 在无缓冲通道上必须能与阻塞发送方握手（不再 1ms 轮询死等）
import time
def _sel_worker(ch):
    time.sleep(0.02)
    ch <- 7
_u = make(chan int)
_t = go _sel_worker(_u)
_got = -1
select:
    case v := <-_u:
        _got = v
_t.join()
assert _got == 7

# 无 default 的 select 在有缓冲通道上阻塞等待，而不是空转
_b = make(chan int, 1)
def _sel_worker2(ch):
    time.sleep(0.02)
    ch <- 11
_t2 = go _sel_worker2(_b)
_got2 = -1
select:
    case v := <-_b:
        _got2 = v
_t2.join()
assert _got2 == 11
# default 分支：通道无数据时立即走 default
_c = make(chan int, 1)
_hit = ""
select:
    case <-_c:
        _hit = "recv"
    default:
        _hit = "default"
assert _hit == "default"

# 3) 属性访问（JIT 隐藏类 IC）：形状变化、删字段、同类不同序都必须正确回落
class _P:
    def __init__(self):
        self.a = 1
        self.b = 2
class _Q:
    def __init__(self):
        self.b = 20
        self.a = 10

def _attr_hot(n):
    p = _P()
    i = 0
    while i < n:
        p.a = p.a + i
        i = i + 1
    return p.a

# 先让 IC 缓存 (_P, a) 的形状与槽号
assert _attr_hot(50) == 1 + sum(range(50))
# 换成字段顺序不同的类（形状不同 → 槽号可能不同）：IC 必须 miss 并重新学习
def _attr_hot_q(n):
    q = _Q()
    i = 0
    while i < n:
        q.a = q.a + i
        i = i + 1
    return q.a
assert _attr_hot_q(50) == 10 + sum(range(50))
# 同一处代码路径上交替使用两个类，IC 必须保持正确
def _attr_alt(n):
    p = _P()
    q = _Q()
    i = 0
    while i < n:
        p.a = p.a + 1
        q.a = q.a + 1
        i = i + 1
    return p.a, q.a
_pa, _qa = _attr_alt(30)
assert _pa == 1 + 30 and _qa == 10 + 30
# 删字段（形状变化）+ 重新加字段
def _attr_del():
    p = _P()
    p.a = 100
    del p.a
    p.c = 3
    return p.b, p.c
_bv, _cv = _attr_del()
assert _bv == 2 and _cv == 3
# 类属性回落（实例上没有该字段）与 __class__
class _R:
    tag = "cls-attr"
r = _R()
assert r.tag == "cls-attr"
assert r.__class__.__name__ == "_R"
assert _P().__dict__ == {"a": 1, "b": 2}

# ---------- dict 索引：墓碑、压实、指纹碰撞 ----------
# 建 800 条，删掉四分之三（墓碑多于存活），再全部补回：
# 这一步会走「同尺寸压实」而不是扩容，值必须仍然对得上。
_d = {}
_i = 0
while _i < 800:
    _d[_i] = _i * 3
    _i = _i + 1
_i = 0
while _i < 800:
    if _i % 4 != 0:
        del _d[_i]
    _i = _i + 1
assert len(_d) == 200
_i = 0
while _i < 800:
    _d[_i] = _i * 3
    _i = _i + 1
assert len(_d) == 800
_i = 0
while _i < 800:
    assert _d[_i] == _i * 3
    _i = _i + 1

# 同表混装 int / str / tuple 键：指纹碰撞不能让不同 key 串到一起
_m = {}
_i = 0
while _i < 300:
    _m[_i] = _i
    _m["k" + str(_i)] = _i + 1
    _m[(_i, "t")] = _i + 2
    _i = _i + 1
_i = 0
while _i < 300:
    assert _m[_i] == _i
    assert _m["k" + str(_i)] == _i + 1
    assert _m[(_i, "t")] == _i + 2
    _i = _i + 1
assert len(_m) == 900

# set 同构：删除后重插
_s = set()
_i = 0
while _i < 400:
    _s.add(_i)
    _i = _i + 1
_i = 0
while _i < 400:
    _s.remove(_i)
    _i = _i + 2
assert len(_s) == 200
_i = 0
while _i < 400:
    _s.add(_i)
    _i = _i + 2
assert len(_s) == 400 and 0 in _s and 399 in _s

# 用例结束把这些全局容器删掉：否则它们会一直挂在模块全局表里，
# 进程退出时被 LeakSanitizer 记成残留（门禁不看泄漏，但会淹没基线）。
del _d
del _m
del _s

# ---------- 全局表（分页稠密数组 + 位图）与全局读 IC ----------
# 位图存在性：全局值可以是 None，不能靠 tag 区分「未定义」与「已定义为 None」
_g_none = None
assert _g_none == None
assert type(_g_none) == type(None)

# del 之后位图清除；重新赋值必须又能读到（IC 会因位图位被清而 miss）
_gv = 1
assert _gv == 1
del _gv
_gv = 2
assert _gv == 2

# 同一个名字在两个模块里各有一份：IC 的 module 判定不能串
import json as _js
assert _js.dumps([1, 2]) == "[1,2]"
assert _js.dumps({"a": 1}) == "{\"a\":1}"

# 内建名与模块全局同名时，模块全局优先（findBuiltinUid 只在全局未命中时兜底）
len = 3
assert len == 3
del len
assert len([1, 2, 3]) == 3

# 跨 uid 段：内建模块注册的名字 uid 很大，页表要能长到那一段
assert type(1) != None
assert str(1) == "1"

del _g_none
del _gv

print("PERF-REGRESSION PASSED")
