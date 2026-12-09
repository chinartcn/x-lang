# 模式匹配测试（对照 docs/api/LANGUAGE.md 4.3 / 4.4）
class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y

def m(v):
    match v:
        case 1:
            return "one"
        case "s":
            return "str"
        case True:
            return "bool"
        case None:
            return "none"
        case [a, b]:
            return "list"
        case {"key": k}:
            return "dict"
        case _:
            return "other"

assert m(1) == "one"
assert m("s") == "str"
assert m(True) == "bool"
assert m(None) == "none"
assert m([1, 2]) == "list"
assert m({"key": 7}) == "dict"
assert m(3.14) == "other"

# 捕获（绑定）
def cap(v):
    match v:
        case other:
            return other
assert cap(42) == 42

# as 绑定
def asbind(v):
    match v:
        case [a, b] as pair:
            return str(a) + str(b) + str(len(pair))
assert asbind([1, 2]) == "122"

# 或模式
def orpat(v):
    match v:
        case [1, 2] | [3, 4]:
            return "or"
        case _:
            return "no"
assert orpat([1, 2]) == "or"
assert orpat([3, 4]) == "or"
assert orpat([5, 6]) == "no"

# 类模式（关键字）
def cls(v):
    match v:
        case Point(x=0, y=yy):
            return "origin" + str(yy)
        case Point(x=xx, y=0):
            return "axis" + str(xx)
        case _:
            return "no"
assert cls(Point(0, 7)) == "origin7"
assert cls(Point(3, 0)) == "axis3"
assert cls(Point(1, 2)) == "no"

# 类模式（属性名绑定）
def cls2(v):
    match v:
        case Point(x, y):
            return str(x) + "-" + str(y)
        case _:
            return "no"
assert cls2(Point(4, 5)) == "4-5"

# switch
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

print("PATTERNS PASSED")
