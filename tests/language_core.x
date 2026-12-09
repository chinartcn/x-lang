# 语言核心特性测试（对照 docs/FEATURES.md 第 1~3 节）
# --- 1. 字面量 ---
assert 1_000 == 1000
assert 0xFF == 255 and 0o17 == 15 and 0b101 == 5
assert .5 == 0.5 and 1e3 == 1000.0
assert "a\tb" == "a" + chr(9) + "b"
assert r"\d+" == "\\d+"
assert f"x{1 + 1}y" == "x2y"
assert len("""a
b""") >= 3

# --- 2. 运算符 ---
assert 7 // 2 == 3 and 7 % 2 == 1 and 2 ** 10 == 1024
assert 7 / 2 == 3.5
assert (1 << 3) == 8 and (16 >> 2) == 4
assert (5 & 3) == 1 and (5 | 3) == 7 and (5 ^ 3) == 6
assert ~0 == -1
a = 5
a += 2; assert a == 7
a -= 3; assert a == 4
a *= 2; assert a == 8
a //= 3; assert a == 2
a %= 2; assert a == 0
a **= 3; assert a == 0
a <<= 2; assert a == 0
a >>= 1; assert a == 0
a |= 5; assert a == 5
a &= 7; assert a == 5
a ^= 1; assert a == 4

# 链式比较（Python 语义：中间值只求值一次）
calls = 0
def mid():
    global calls
    calls += 1
    return 2
assert 1 < mid() < 3
assert calls == 1
assert 1 < 2 < 3
assert not (1 < 2 < 2)
assert 3 > 2 > 1
assert not (3 > 2 > 4)
assert "a" < "b" < "c"
assert 1 <= 1 <= 1

# --- 3. 容器与切片 ---
lst = [0, 1, 2, 3, 4, 5]
assert lst[1:5:2] == [1, 3]
assert lst[::2] == [0, 2, 4]
assert lst[::-1] == [5, 4, 3, 2, 1, 0]
assert lst[1:] == [1, 2, 3, 4, 5]
assert (1, 2) == (1, 2)
assert len({1, 2, 2}) == 2
d = {"b": 1, "a": 2}
assert list(d.keys()) == ["b", "a"]
assert d.items()[0] == ("b", 1)
obj = Object { name: "test", nested: [1, 2] }
assert obj["name"] == "test"

# --- 4. 控制流 ---
def sw(x):
    switch x:
        case 1, 2:
            return "low"
        default:
            return "high"
assert sw(1) == "low" and sw(9) == "high"

acc = ""
for i in range(5):
    if i == 2:
        continue
    acc += str(i)
assert acc == "0134"

n = 0
while n < 10:
    n += 1
    if n == 3:
        break
assert n == 3

found = -1
outer:
    for i in range(10):
        for j in range(10):
            if i * j == 6:
                found = i
                break outer
assert found == 1

# --- 5. 函数 ---
def f(a, b=2, *args):
    return a + b + len(args)
assert f(1) == 3
assert f(1, 3) == 4
assert f(1, 3, 4, 5) == 6
assert f(1, b=5) == 6

def g(a, **kwargs):
    return a + len(kwargs)
assert g(1) == 1
assert g(1, x=2, y=3) == 3

def h(a: int, b: str = "x") -> str:
    """文档字符串"""
    return b * a
assert h(2) == "xx"

sq = lambda v: v * v
assert sq(4) == 16

# 条件表达式
cond = 5
assert ("big" if cond > 3 else "small") == "big"
assert (1 if False else 2) == 2

# 闭包 / global / nonlocal
def outer():
    c = 0
    def inner():
        nonlocal c
        c += 1
        return c
    return inner
counter = outer()
assert counter() == 1 and counter() == 2

gvar = 0
def setg():
    global gvar
    gvar = 9
setg()
assert gvar == 9

# 生成器
def gen():
    yield 1
    yield 2
assert list(gen()) == [1, 2]

# 装饰器
def deco(fn):
    def wrap(*args):
        return fn(*args) * 2
    return wrap

def deco2(arg=0):
    def wrap(fn):
        return fn
    return wrap

@deco
@deco2(arg=1)
def dbl(v):
    return v + 1
assert dbl(3) == 8

# 推导式
assert [x * x for x in range(4)] == [0, 1, 4, 9]
assert [x for x in range(10) if x % 2 == 0] == [0, 2, 4, 6, 8]
assert {k: k * 2 for k in [1, 2]} == {1: 2, 2: 4}
assert {x for x in [1, 1, 2]} == {1, 2}

print("LANGUAGE CORE PASSED")
