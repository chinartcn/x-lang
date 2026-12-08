# 全特性测试
import math
from sys import argv

# --- 基本运算 ---
assert 1 + 2 == 3
assert 10 // 3 == 3
assert 10 % 3 == 1
assert 2 ** 10 == 1024
assert -7 // 2 == -4
assert 7 % -2 == -1
assert 1 << 10 == 1024
assert 255 & 0b1010 == 10
assert 1 | 2 == 3
assert 5 ^ 3 == 6
assert ~5 == -6
assert 3.5 * 2 == 7.0
assert abs(-5) == 5
assert round(3.7) == 4

# --- 字符串 ---
s = "Hello, World"
assert s.upper() == "HELLO, WORLD"
assert s.lower() == "hello, world"
assert s[0:5] == "Hello"
assert s[7:] == "World"
assert s[-5:] == "World"
assert s.replace("l", "L") == "HeLLo, WorLd"
assert "World" in s
assert "," in s
assert s.split(", ") == ["Hello", "World"]
assert "-".join(["a", "b", "c"]) == "a-b-c"
assert s.find("World") == 7
assert s.startswith("Hello")
assert s.endswith("World")
assert "abc".title() == "Abc"
assert "  x ".strip() == "x"
assert s.count("l") == 3
assert "a{0}b{1}".format(1, 2) == "a1b2"

# --- 三引号 ---
doc = """
line1
line2
"""
assert "line1" in doc
assert len(doc.splitlines()) == 2

# --- f-string ---
name = "x"
n = 42
assert f"hello {name}" == "hello x"
assert f"{n} = {n}" == "42 = 42"
assert f"{1 + 2}" == "3"

# --- raw 字符串 ---
raw = r"\d+"
assert raw == "\\d+"

# --- 列表 ---
lst = [3, 1, 2]
lst.append(4)
assert lst == [3, 1, 2, 4]
lst.sort()
assert lst == [1, 2, 3, 4]
assert lst.index(3) == 2
assert lst.count(2) == 1
assert lst.pop() == 4
assert len(lst) == 3
assert lst + [9] == [1, 2, 3, 9]
assert lst * 2 == [1, 2, 3, 1, 2, 3]
assert lst[::-1] == [3, 2, 1]
rev = lst.copy()
rev.reverse()
assert rev == [3, 2, 1]
lst.insert(0, 0)
assert lst[0] == 0
lst.remove(0)
assert sum(lst) == 6

# --- 元组 ---
t = (1, "two", 3.0)
assert t[0] == 1
assert len(t) == 3
assert t == (1, "two", 3.0)
t2 = t + (4,)
assert len(t2) == 4

# --- 字典 ---
d = {"a": 1, "b": 2}
assert d["a"] == 1
d["c"] = 3
assert len(d) == 3
assert "a" in d
assert "z" not in d
assert d.get("z", 0) == 0
assert sorted(d.keys()) == ["a", "b", "c"]
assert sum(d.values()) == 6
d.pop("c")
assert len(d) == 2

# --- 集合 ---
st = {1, 2, 3}
st.add(4)
assert len(st) == 4
assert 2 in st
assert st - {1} == {2, 3, 4}
assert st & {3, 4, 5} == {3, 4}
assert st | {9} == {1, 2, 3, 4, 9}

# --- 逻辑与成员运算 ---
x = 5
if x > 3 and x < 10:
    pass
else:
    assert False
assert not False
assert True or False
assert (not False) or (1 == 2)
assert (1 in [1, 2]) and (3 not in [1, 2])
a, b = 1, 2
assert (a is not None) and (b is not None)
n1 = None
assert n1 is None

# --- 控制流 ---
total = 0
for i in range(5):
    total += i
assert total == 10

count = 0
while count < 3:
    count += 1
assert count == 3

found = -1
for i in range(10):
    if i == 7:
        found = i
        break
assert found == 7

# --- 嵌套 if / elif ---
def grade(score):
    if score >= 90:
        return "A"
    elif score >= 80:
        return "B"
    elif score >= 70:
        return "C"
    else:
        return "D"

assert grade(95) == "A"
assert grade(85) == "B"
assert grade(75) == "C"
assert grade(50) == "D"

# --- 函数 ---
def add(a, b=10):
    return a + b

assert add(1) == 11
assert add(1, 2) == 3

def apply(f, x):
    return f(x)

assert apply(lambda v: v * 2, 21) == 42

# --- 闭包 ---
def counter():
    c = 0
    def inc():
        nonlocal c
        c += 1
        return c
    return inc

c1 = counter()
c1()
c1()
assert c1() == 3

# --- 递归 ---
def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)

assert fib(10) == 55

# --- 生成器 ---
def gen():
    yield 1
    yield 2
    yield 3

g = gen()
assert next(g) == 1
assert next(g) == 2
assert list(gen()) == [1, 2, 3]

s2 = 0
for v in gen():
    s2 += v
assert s2 == 6

# --- map / filter ---
squared = list(map(lambda v: v * v, [1, 2, 3, 4]))
assert squared == [1, 4, 9, 16]
evens = list(filter(lambda v: v % 2 == 0, range(10)))
assert evens == [0, 2, 4, 6, 8]

# --- 类 ---
class Animal:
    def __init__(self, name, legs=4):
        self.name = name
        self.legs = legs

    def speak(self):
        return self.name + " makes a sound"

    def __str__(self):
        return self.name

dog = Animal("Dog")
assert dog.speak() == "Dog makes a sound"
assert dog.legs == 4
cat = Animal("Cat", 4)
assert cat.name == "Cat"

class Dog(Animal):
    def speak(self):
        return self.name + " barks"

d1 = Dog("Rex")
assert d1.speak() == "Rex barks"
assert isinstance(d1, Dog)
assert isinstance(d1, Animal)

# --- 类属性与静态行为 ---
class Counter:
    count = 0
    def __init__(self):
        Counter.count += 1

c_a = Counter()
c_b = Counter()
assert Counter.count == 2

# --- 接口 ---
interface Shape:
    def area(self) -> float:
        pass

class Square(Shape):
    def __init__(self, size):
        self.size = size
    def area(self):
        return self.size * self.size

sq = Square(5)
assert sq.area() == 25
assert isinstance(sq, Shape)

# --- 枚举 ---
enum Color:
    RED = 1
    GREEN = 2
    BLUE = 4

assert Color.RED == 1
assert Color.GREEN == 2
assert Color.BLUE == 4

enum Level:
    LOW
    MEDIUM
    HIGH

assert Level.LOW == 0
assert Level.MEDIUM == 1
assert Level.HIGH == 2

# --- Object 字面量 ---
obj = Object { name: "obj", value: 99, tags: [1, 2] }
assert obj.name == "obj"
assert obj.value == 99
assert len(obj.tags) == 2
obj.value = 100
assert obj.value == 100

# --- match-case ---
def describe(v):
    match v:
        case 0:
            return "zero"
        case 1:
            return "one"
        case [a, b]:
            return "pair"
        case {"key": k}:
            return "dict:" + k
        case _:
            return "other"

assert describe(0) == "zero"
assert describe(1) == "one"
assert describe([1, 2]) == "pair"
assert describe({"key": "v"}) == "dict:v"
assert describe(99) == "other"

# --- 模式绑定 ---
def unpack(v):
    match v:
        case [first, second]:
            return first + second
        case _:
            return 0

assert unpack([10, 20]) == 30

# --- 断言 ---
assert True
assert 1 == 1, "message"

# --- 全局变量 ---
g_var = 0
def set_global():
    global g_var
    g_var = 42

set_global()
assert g_var == 42

# --- 装饰器 ---
def bold(fn):
    def wrapper(*args):
        return "[" + fn(*args) + "]"
    return wrapper

# 简单装饰器（无 *args 支持时用固定参数）
def deco(fn):
    def wrapper(a, b):
        return fn(a, b) + "!"
    return wrapper

@deco
def greet(a, b):
    return a + b

assert greet("hi", " there") == "hi there!"

# --- 类型批注 ---
typed_val: int = 10
def typed_fn(x: int) -> str:
    return str(x)

assert typed_fn(5) == "5"

# --- 泛型（擦除，语法可用） ---
def identity<T>(value: T) -> T:
    return value

assert identity(42) == 42
assert identity("s") == "s"

# --- 反射 ---
assert type(1) is int or str(type(1)) == "<class 'int'>"
assert str(type("s")) == "<class 'str'>"
assert isinstance(1, int)
assert isinstance("a", str)
assert isinstance([1], list)
assert isinstance({"a": 1}, dict)
assert hasattr(dog, "name")
assert getattr(dog, "name") == "Dog"
setattr(dog, "name", "Buddy")
assert dog.name == "Buddy"
assert callable(print)
assert callable(len)
dir_names = dir(dog)
assert "speak" in dir_names

# --- 内置函数 ---
assert len("abc") == 3
assert len([1, 2]) == 2
assert max(1, 5, 3) == 5
assert min(1, 5, 3) == 1
assert sorted([3, 1, 2]) == [1, 2, 3]
assert list(reversed([1, 2, 3])) == [3, 2, 1]
assert list(enumerate(["a", "b"])) == [(0, "a"), (1, "b")]
assert list(zip([1, 2], ["a", "b"])) == [(1, "a"), (2, "b")]
assert sum(range(10)) == 45
assert all([True, True]) and not any([False])
assert chr(65) == "A"
assert ord("A") == 65
assert hex(255) == "0xff"
assert bin(5) == "0b101"
assert oct(8) == "0o10"
assert int("42") == 42
assert float("3.5") == 3.5
assert str(42) == "42"
assert bool("") == False
assert pow(2, 8) == 256
assert round(2.6) == 3

# --- 数学模块 ---
assert math.sqrt(16) == 4.0
assert math.floor(3.7) == 3
assert math.ceil(3.2) == 4
assert abs(math.pi - 3.141592653589793) < 0.0000001

# --- 字符串方法链 ---
result = "  Hello World  ".strip().lower().replace("world", "x")
assert result == "hello x"

# --- 列表推导替代（map/filter 已测） ---
words = ["a", "bb", "ccc"]
lengths = list(map(len, words))
assert lengths == [1, 2, 3]

# --- 嵌套数据结构 ---
matrix = [[1, 2], [3, 4]]
assert matrix[1][0] == 3
matrix[0][1] = 99
assert matrix[0][1] == 99

nested = {"users": [{"name": "alice"}, {"name": "bob"}]}
assert nested["users"][0]["name"] == "alice"

# --- 字典推导替代 ---
keys = ["x", "y"]
vals = [1, 2]
pairs = {}
for i in range(len(keys)):
    pairs[keys[i]] = vals[i]
assert pairs["x"] == 1 and pairs["y"] == 2

# --- 切片赋值 ---
sl = [1, 2, 3, 4]
sl[1:3] = [20, 30]
assert sl == [1, 20, 30, 4]

# --- 字符串索引与比较 ---
assert "abc" < "abd"
assert "abc" == "abc"
assert [1, 2] < [1, 3]

# --- 多重赋值与解构 ---
p, q = 10, 20
assert p + q == 30
first, second = [7, 8]
assert first == 7 and second == 8

# --- 链式赋值 ---
m = n = 100
assert m == 100 and n == 100

# --- 增强赋值 ---
e = 10
e += 5
e -= 3
e *= 2
e //= 4
e %= 3
assert e == 0
e **= 5
assert e == 0

# --- 属性增强赋值 ---
obj2 = Object { count: 0 }
obj2.count += 10
assert obj2.count == 10

# --- 元组解构与 for ---
pairs2 = [(1, "a"), (2, "b")]
collected = ""
for k, v in pairs2:
    collected += str(k) + v
assert collected == "1a2b"

# --- 嵌套函数与闭包组合 ---
def adder(x):
    def add(y):
        return x + y
    return add

add5 = adder(5)
assert add5(3) == 8

# --- 生成器与闭包 ---
def gen_counter(n):
    i = 0
    while i < n:
        yield i
        i += 1

assert list(gen_counter(4)) == [0, 1, 2, 3]

# --- 高阶函数 ---
def compose(f, g):
    return lambda x: f(g(x))

double_inc = compose(lambda v: v * 2, lambda v: v + 1)
assert double_inc(5) == 12

print("ALL TESTS PASSED")
