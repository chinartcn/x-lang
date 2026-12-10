# 装饰器定义（装饰器在定义时应用于函数）
def decorator(f):
    return f

def decorator2(arg=0):
    def wrap(f):
        return f
    return wrap

# 全语法冒烟测试
import os
from sys import argv
# 括号包裹的跨行导入列表（含尾逗号与 as 别名）
from os import (sep,
                name,)
from sys import (argv as _argv_alias)
assert sep == os.sep
assert name == os.name
assert _argv_alias is argv

interface Shape:
    def area(self) -> float:
        pass

enum Color:
    RED = 1
    GREEN
    BLUE = 3

@decorator
@decorator2(arg=1)
def greet(name: str = "world", n: int = 3) -> str:
    """三引号文档字符串"""
    msg = f"Hello, {name}!"
    return msg

class Animal(Shape):
    species: str = "unknown"

    def __init__(self, name: str, legs: int = 4):
        self.name = name
        self.legs = legs

    def speak(self) -> str:
        return f"{self.name} speaks"

def outer():
    count = 0
    def inner():
        nonlocal count
        count += 1
        return count
    return inner

g = 0
def set_global():
    global g
    g = 1

def gen():
    yield 1
    yield 2
    temp = 3
    yield temp

x: int = 42
y = 3.14
lst = [1, 2, 3, "four"]
tup = (1, 2)
s = {1, 2, 3}
d = {"a": 1, "b": 2}
obj = Object { name: "test", value: 42, nested: [1, 2] }

if x > 10:
    print("big")
elif x > 5:
    print("medium")
else:
    print("small")

match x:
    case 1:
        print("one")
    case [a, b]:
        print("list pair")
    case {"key": k}:
        print("dict")
    case _:
        print("other")

for i in lst:
    if i == 2:
        continue
    print(i)

while x > 0:
    x -= 1
    if x == 3:
        break

f = lambda a, b=2: a + b
mapped = map(lambda v: v * 2, lst)
filtered = filter(lambda v: v > 1, lst)

def float_or_int(v):
    return v

assert x >= 0, "x must be non-negative"
assert 1 in lst
assert "a" not in d or not None
assert lst is not None and float_or_int(y) == y

# 字符串操作与切片
text = "Hello, World"
upper = text.upper()
part = text[0:5]
replaced = text.replace("l", "L")
raw = r"\d+"
tripled = """
multi
line
"""

# 成员与逻辑运算
if "a" in d and d["a"] == 1 or not False:
    pass

t = tup + (3,)
seq = lst[1:]
step = lst[::2]

def identity<T>(value: T) -> T:
    return value

def compute(a, b):
    result = a ** b // 2 % 3
    result <<= 1
    result |= 0b1010
    result ^= 0xFF
    result &= 0o777
    result >>= 1
    return ~result + -y

print(greet(), gen(), outer()())
print("SMOKE PASSED")
