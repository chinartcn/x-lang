# comprehensive.x - x-lang 全特性综合测试（集大成）
#
# 把 docs/FEATURES.md 的 10 大类能力集中在同一文件里验证，并在末尾加入
# eval / compile / exec 元编程专项回归（覆盖此前修复的 mode='eval' 被丢弃、
# globals 被忽略、跨 IRProgram 调用段错误等问题）。
#
# 全部为确定性断言，不依赖时间/随机数具体值/当前目录。无异常时打印
# "COMPREHENSIVE PASSED"。可用 lax run / lax run --no-jit / lax run --jit-threshold 1
# 三种模式运行，输出应完全一致。

passed = 0

def ok(cond, label):
    global passed
    assert cond, label
    passed += 1

def section(title):
    print("== " + title + " ==")

# ---------------------------------------------------------------- 1. 基础
section("1 字面量与运算符")
assert 1_000 == 1000
assert 0xFF == 255 and 0o17 == 15 and 0b101 == 5
assert .5 == 0.5 and 1e3 == 1000.0
assert None != False and True != 1
ok(7 // 2 == 3 and 7 % 2 == 1 and 2 ** 10 == 1024, "算术运算")
ok(-7 // 2 == -4 and 7 % -2 == -1, "负数整除/取模")
ok((1 << 3) == 8 and (16 >> 2) == 4, "移位")
ok((5 & 3) == 1 and (5 | 3) == 7 and (5 ^ 3) == 6 and ~0 == -1, "位运算")
a = 5
a += 2; a -= 3; a *= 2; a //= 3; a %= 2; a **= 3
a <<= 2; a >>= 1; a |= 5; a &= 7; a ^= 1
ok(a == 4, "增强赋值")

calls = 0
def mid():
    global calls
    calls += 1
    return 2
ok(1 < mid() < 3 and calls == 1, "链式比较短路一次")
ok(not (1 < 2 < 2) and 3 > 2 > 1 and 1 <= 1 <= 1, "链式比较")

# ---------------------------------------------------------------- 2. 字符串
section("2 字符串")
s = "Hello, World"
ok(s.upper() == "HELLO, WORLD" and s.lower() == "hello, world", "大小写")
ok(s[0:5] == "Hello" and s[-5:] == "World" and s[7:] == "World", "切片")
ok(s.replace("l", "L") == "HeLLo, WorLd", "replace")
ok(s.split(", ") == ["Hello", "World"] and "-".join(["a", "b"]) == "a-b", "split/join")
ok(s.find("World") == 7 and s.count("l") == 3, "find/count")
ok(s.startswith("Hello") and s.endswith("World"), "startswith/endswith")
ok("  x ".strip() == "x" and "abc".title() == "Abc", "strip/title")
ok("a{0}b{1}".format(1, 2) == "a1b2", "format")
ok("a\tb" == "a" + chr(9) + "b" and r"\d+" == "\\d+", "转义/raw")
ok(f"x{1 + 1}y" == "x2y", "f-string")
ok("line1" in """line1
line2""" and len("a\nb".splitlines()) == 2, "三引号")

# ---------------------------------------------------------------- 3. 容器
section("3 容器与切片")
lst = [0, 1, 2, 3, 4, 5]
ok(lst[1:5:2] == [1, 3] and lst[::2] == [0, 2, 4], "步进切片")
ok(lst[::-1] == [5, 4, 3, 2, 1, 0] and lst[1:] == [1, 2, 3, 4, 5], "反向切片")
lst.append(6); lst.sort()
ok(lst == [0, 1, 2, 3, 4, 5, 6] and lst.pop() == 6, "list 方法")
ok(len({1, 2, 2}) == 2, "set 去重")
d = {"b": 1, "a": 2}
ok(list(d.keys()) == ["b", "a"] and d.items()[0] == ("b", 1), "dict 保序")
obj = Object { name: "test", nested: [1, 2] }
ok(obj["name"] == "test", "对象字面量")
ok(list(range(3)) == [0, 1, 2], "range")

# ---------------------------------------------------------------- 4. 控制流
section("4 控制流")
def sw(x):
    switch x:
        case 1, 2:
            return "low"
        default:
            return "high"
ok(sw(1) == "low" and sw(9) == "high", "switch")
acc = ""
for i in range(5):
    if i == 2:
        continue
    acc += str(i)
ok(acc == "0134", "for/continue")
n = 0
while n < 10:
    n += 1
    if n == 3:
        break
ok(n == 3, "while/break")
found = -1
outer:
    for i in range(10):
        for j in range(10):
            if i * j == 6:
                found = i
                break outer
ok(found == 1, "标签 break")
ok(("big" if 5 > 3 else "small") == "big", "条件表达式")

# ---------------------------------------------------------------- 5. 函数
section("5 函数与作用域")
def f(a, b=2, *args):
    return a + b + len(args)
ok(f(1) == 3 and f(1, 3) == 4 and f(1, 3, 4, 5) == 6 and f(1, b=5) == 6, "默认/关键字/*args")
def g(a, **kwargs):
    return a + len(kwargs)
ok(g(1) == 1 and g(1, x=2, y=3) == 3, "**kwargs")
def h(a: int, b: str = "x") -> str:
    """文档"""
    return b * a
ok(h(2) == "xx" and h.__doc__ == "文档", "注解/文档字符串")
ok((lambda v: v * v)(4) == 16, "lambda")
def outer():
    c = 0
    def inner():
        nonlocal c
        c += 1
        return c
    return inner
counter = outer()
ok(counter() == 1 and counter() == 2, "闭包/nonlocal")
gvar = 0
def setg():
    global gvar
    gvar = 9
setg()
ok(gvar == 9, "global")
def gen():
    yield 1
    yield 2
ok(list(gen()) == [1, 2], "生成器")
def deco(fn):
    def wrap(*args):
        return fn(*args) * 2
    return wrap
@deco
def dbl(v):
    return v + 1
ok(dbl(3) == 8, "装饰器")
ok([x * x for x in range(4)] == [0, 1, 4, 9], "列表推导式")
ok([x for x in range(10) if x % 2 == 0] == [0, 2, 4, 6, 8], "推导式过滤")
ok({k: k * 2 for k in [1, 2]} == {1: 2, 2: 4}, "字典推导式")
ok({x for x in [1, 1, 2]} == {1, 2}, "集合推导式")

# ---------------------------------------------------------------- 6. OOP
section("6 面向对象")
interface Shape:
    def area(self) -> float:
        pass
class Base:
    kind = "base"
    def __init__(self, v: int):
        self.v = v
    def show(self) -> str:
        return "Base" + str(self.v)
class Derived(Base):
    def show(self) -> str:
        return "Derived" + str(self.v)
d = Derived(3)
ok(d.v == 3 and d.show() == "Derived3" and Base.show(d) == "Base3", "继承/方法")
ok(d instanceof Derived and d instanceof Base and not (d instanceof int), "instanceof")
ok(d.kind == "base", "类变量")
class Sq(Shape):
    def __init__(self, s: int):
        self.s = s
    def area(self) -> float:
        return self.s * self.s
ok(Sq(3).area() == 9.0, "interface implements")
enum Color:
    RED = 1
    GREEN
    BLUE = 3
ok(Color.RED == 1 and Color.GREEN == 2 and Color.BLUE == 3, "enum")
class Vec:
    def __init__(self, x):
        self.x = x
    def __add__(self, o):
        return Vec(self.x + o.x)
    def __eq__(self, o):
        return self.x == o.x
ok((Vec(1) + Vec(2)).x == 3 and Vec(1) == Vec(1), "运算符重载")
class Priv:
    def __init__(self, private a: int, public b: int, readonly c: int):
        pass
p = Priv(1, 2, 3)
ok(p.a == 1 and p.b == 2 and p.c == 3, "参数属性")

# ---------------------------------------------------------------- 7. 类型系统
section("7 类型系统")
ok((42 as string) == "42" and ("5" as int) == 5, "as 转换")
ok((42 satisfies int) == 42 and (42!) == 42, "satisfies / 非空断言")
ok(typeof 42 == "int" and typeof 3.14 == "float", "typeof 标量")
ok(typeof "s" == "str" and typeof True == "bool" and typeof None == "NoneType", "typeof 标量2")
ok(typeof [1] == "list" and typeof (1,) == "tuple" and typeof {"a": 1} == "dict", "typeof 容器")
def identity<T>(v: T) -> T:
    return v
ok(identity(5) == 5, "泛型函数")
z: int | string = 1
ok(z == 1, "联合类型")
type MyInt = int
def usealias(v: MyInt) -> int:
    return v + 1
ok(usealias(1) == 2, "类型别名")
concept Numeric:
    def double(self) -> int:
        pass
class HasDouble:
    def double(self) -> int:
        return 2
def gen<T: Numeric>(v: T) -> int:
    return v.double()
ok(gen(HasDouble()) == 2, "concept 约束泛型")
constexpr LIMIT = 10 * 10
ok(LIMIT == 100, "constexpr")
gx = 42
def localsfun():
    lx = 7
    return locals()["lx"]
ok(localsfun() == 7 and globals()["gx"] == 42, "locals/globals 快照")

# ---------------------------------------------------------------- 8. 模式匹配
section("8 模式匹配")
def pm(v):
    match v:
        case 1:
            return "one"
        case "s":
            return "str"
        case [x, y]:
            return "list" + str(x) + str(y)
        case {"key": k}:
            return "dict" + str(k)
        case _:
            return "other"
ok(pm(1) == "one" and pm("s") == "str", "match 标量")
ok(pm([1, 2]) == "list12" and pm({"key": 7}) == "dict7", "match 解构")
ok(pm(3.14) == "other", "match 通配")
def orpat(v):
    match v:
        case [1, 2] | [3, 4]:
            return "or"
        case _:
            return "no"
ok(orpat([1, 2]) == "or" and orpat([5, 6]) == "no", "或模式")

# ---------------------------------------------------------------- 9. 并发
section("9 并发")
async def af(x):
    return x * 2
ok(await af(3) == 6, "async/await")
def work():
    return 42
t = go work()
ok(t.join() == 42 and t.done() == True, "go/task.join")
ch = make(chan int, 4)
ch <- 10
ch <- 20
ok(<-ch == 10 and ch.try_recv() == 20 and ch.try_recv() == False, "chan/收发")
ch3 = make(chan int, 1)
ch3 <- 5
select:
    case v := <-ch3:
        ok(v == 5, "select 接收")
    case <-ch3:
        ok(False, "select 不应走此分支")
order = []
def d1():
    order.append("d1")
def d2():
    order.append("d2")
def withdefers():
    defer d1()
    defer d2()
    order.append("body")
withdefers()
ok(order == ["body", "d2", "d1"], "defer LIFO")
lock = Lock()
lock.acquire()
lock.release()
ok(lock.try_acquire() == True, "Lock")
lock.release()
counter = 0
def bump():
    global counter
    # 共享状态必须加锁：counter += 1 是非原子读改写
    lock.acquire()
    counter += 1
    lock.release()
tasks = []
for i in range(4):
    tasks.append(go bump())
for tk in tasks:
    tk.join()
ok(counter == 4, "goroutine 共享状态")

# ---------------------------------------------------------------- 10. 标准库
section("10 标准库")
import math, json, re, hashlib, base64
ok(math.sqrt(4) == 2.0 and math.gcd(12, 18) == 6 and math.factorial(5) == 120, "math")
ok(json.loads(json.dumps({"a": 1, "b": [1, 2]}))["b"] == [1, 2], "json")
ok(re.findall("[0-9]+", "a1b22") == ["1", "22"], "re")
ok(hashlib.sha256("abc").hexdigest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "hashlib")
ok(base64.b64encode("hi") == "aGk=" and base64.b64decode("aGk=") == "hi", "base64")
ok(type(1) == int and isinstance(1, int) and isinstance(1, (int, str)), "type/isinstance")
ok(hasattr("abc", "upper") and callable(print), "hasattr/callable")

# ---------------------------------------------------------------- 11. 元编程专项（本次修复回归）
section("11 元编程 eval/compile/exec 专项")
# 11.1 字符串 eval
ok(eval("1 + 2") == 3, "eval(字符串)")
# 11.2 compile(mode='eval') 的返回值不再丢失（此前返回 None）
c_eval = compile("1 + 2", "<comprehensive>", "eval")
ok(c_eval != None, "compile 返回 code 对象")
ok(eval(c_eval) == 3, "eval(compile(...,'eval')) 返回值")
ok(eval(compile("10 - 4", "<comprehensive>", "eval")) == 6, "eval(compile eval) 再例")
# 11.3 exec 的 globals（dict）被真正使用并写回
ns = {}
exec(compile("z = 99", "<comprehensive>", "exec"), ns)
ok(ns["z"] == 99, "exec dict globals 写回")
ns2 = {"base": 10}
ok(eval(compile("base + 5", "<comprehensive>", "eval"), ns2) == 15, "eval dict globals 读取")
# 11.4 跨 IRProgram 调用：外层函数在被 eval 的动态片段里调用（此前段错误/栈下溢）
def fx(a):
    return a * 2
ok(eval(compile("fx(3)", "<comprehensive>", "eval")) == 6, "跨程序调用 f(x)")
ok(eval(compile("fx(7) + 1", "<comprehensive>", "eval")) == 15, "跨程序调用复合表达式")

section("汇总")
print("断言通过数:", passed)
print("COMPREHENSIVE PASSED")
