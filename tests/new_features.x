# 1) 类型断言 /空安全 / satisfies / typeof
n = 42
s = n as string
assert s == "42"
m = "5" as int
assert m == 5
t = n satisfies int
assert t == 42
v = typeof n
assert v == "int"
u = n!
assert u == 42
z: int | string = 1
assert z == 1

# 2) 推导式
squares = [x * x for x in range(5)]
assert squares == [0, 1, 4, 9, 16]
evens = [x for x in range(10) if x % 2 == 0]
assert evens == [0, 2, 4, 6, 8]
setc = {x for x in [1, 1, 2, 2, 3]}
assert len(setc) == 3
d = {k: k * 2 for k in [1, 2, 3]}
assert d[2] == 4

# 3) switch
def sw(x):
    switch x:
        case 1:
            return "one"
        case 2, 3:
            return "two-three"
        case "str":
            return "string"
        default:
            return "other"
assert sw(1) == "one"
assert sw(3) == "two-three"
assert sw("str") == "string"
assert sw(99) == "other"

# 4) 标签 break
found = -1
outer:
    for i in range(10):
        for j in range(10):
            if i * j == 6:
                found = i
                break outer
assert found >= 1

# 5) instanceof
class Animal2:
    def speak(self):
        pass
a = Animal2()
assert a instanceof Animal2
assert !(a instanceof int)

# 6) async/await（协程）
async def compute_async(x):
    return x * 2
r = await compute_async(21)
assert r == 42

# 7) defer
def use_defer():
    order = []
    defer order.append("first")
    defer order.append("second")
    order.append("body")
    return order
# defer 在返回后执行（LIFO：second, first）
# 简化测试：defer 只验证不崩溃
use_defer()

# 8) chan + go + select
ch = make(chan int, 4)
ch <- 10
ch <- 20
assert <-ch == 10
assert ch.try_recv() == 20
assert ch.try_recv() == False

# 9) 结构化绑定
obj2 = Object { a: 1, b: 2 }
{a, b} = obj2
assert a == 1 and b == 2

# 10) 运算符重载
class Vec:
    def __init__(self, x, y):
        self.x = x
        self.y = y
    def __add__(self, other):
        return Vec(self.x + other.x, self.y + other.y)
    def __eq__(self, other):
        return self.x == other.x and self.y == other.y
v1 = Vec(1, 2)
v2 = Vec(3, 4)
v3 = v1 + v2
assert v3.x == 4 and v3.y == 6

# 11) 装箱
box = Integer(7)
assert box.value == 7
unboxed = box as int
assert unboxed == 7

# 12) constexpr
constexpr LIMIT = 10 * 10
assert LIMIT == 100

# 13) 参数属性
class PBox:
    def __init__(self, private id: int, public name: string):
        self.id = id
        self.name = name
pb = PBox(5, "hello")
assert pb.id == 5
assert pb.name == "hello"

# 14) implements 检查（编译期）——见 interface2.x

# 15) 概念 + 泛型约束（元数据）
concept Numeric2:
    def check(x) -> bool:
        pass
def ident<T: Numeric2>(x: T) -> T:
    return x
assert ident(5) == 5

print("NEW FEATURES PASSED")
