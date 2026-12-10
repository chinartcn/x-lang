# genexpr.x - 生成器表达式测试（f(x for x in y) / (x for x in y)）
#
# 覆盖：作为唯一实参的裸生成器表达式、加括号形式、惰性求值（不建中间列表）、
# 短路（any/all 提前停止）、if 过滤、多层 for、元组解包目标、闭包捕获、
# 未耗尽即丢弃（回归：函数对象必须被生成器强引用，否则 UAF 崩溃）。
#
# 全部为确定性断言；无异常时打印 "GENEXPR PASSED"。

passed = 0

def ok(cond, label):
    global passed
    assert cond, label
    passed += 1

def section(t):
    print("== " + t + " ==")

# ---------------------------------------------------------------- 1. 基本形态
section("基本形态")
ok(sum(x for x in [1, 2, 3]) == 6, "sum 裸生成器实参")
ok(sum(x * x for x in range(5)) == 30, "range 生成器")
ok(list(x + 1 for x in [1, 2, 3]) == [2, 3, 4], "list() 消费生成器")
ok(",".join(str(x) for x in [1, 2, 3]) == "1,2,3", "join 消费生成器")
ok(max(x * x for x in range(5)) == 16, "max 生成器")
ok(min(x for x in [5, 2, 9]) == 2, "min 生成器")
ok(sum(x for x in []) == 0, "空序列")

# 加括号形式（不是调用实参）
g = (x * 2 for x in [1, 2, 3])
ok(list(g) == [2, 4, 6], "括号生成器表达式")

# ---------------------------------------------------------------- 2. 惰性与短路
section("惰性与短路")
seen = []

def probe(x):
    seen.append(x)
    return x > 1

ok(any(probe(x) for x in [1, 2, 3]) == True, "any 生成器")
ok(seen == [1, 2], "any 短路：只求值到第 2 项")

seen2 = []
def probe2(x):
    seen2.append(x)
    return x < 2

ok(all(probe2(x) for x in [1, 2, 3]) == False, "all 生成器")
ok(seen2 == [1, 2], "all 短路：遇到第一项假值")

# 生成器不构建中间容器：先取第一个值即可，不需要求值全部
calls = []
def slow(x):
    calls.append(x)
    return x

gg = (slow(x) for x in [1, 2, 3])
ok(next(gg) == 1 and calls == [1], "惰性：只按需计算")

# ---------------------------------------------------------------- 3. 过滤与多层
section("过滤与多层")
ok(sum(x for x in range(10) if x % 2 == 0) == 20, "if 过滤")
ok(sum(x for x in range(20) if x % 3 == 0 if x % 2 == 0) == 36, "多个 if")
ok(sum(x * y for x in [1, 2] for y in [10, 100]) == 330, "两层 for")
ok(sum(u + v for u, v in [(1, 2), (3, 4)]) == 10, "元组解包目标")
ok(sorted(k for k in {"b": 1, "a": 2}) == ["a", "b"], "字典迭代")
ok(sorted(x for x in [3, 1, 2]) == [1, 2, 3], "sorted 生成器")

# ---------------------------------------------------------------- 4. 作用域与闭包
section("作用域与闭包")
n = 10
ok(sum(x * n for x in [1, 2, 3]) == 60, "捕获外层局部变量")

def scaled(k):
    return sum(x * k for x in [1, 2, 3])
ok(scaled(2) == 12 and scaled(3) == 18, "函数内捕获形参")

class Box:
    def __init__(self):
        self.items = {"a": 1, "b": 2}
        self.sizes = {"a": 5, "b": 7}
    def used(self):
        return sum(self.sizes[k] * v for k, v in self.items.items())
    def keys(self):
        return list(k for k in self.items)

b = Box()
ok(b.used() == 19, "方法内生成器捕获 self（5*1 + 7*2）")
ok(b.keys() == ["a", "b"], "方法内生成器返回列表")

# 生成器表达式的循环变量不污染外层作用域（自成作用域）
x = 100
_ = sum(x for x in [1, 2, 3])
ok(x == 100, "循环变量不外泄")

# ---------------------------------------------------------------- 5. 生命周期
section("生命周期（回归）")
# 生成器提前放弃（break / any 短路）时必须安全析构：
# 生成器表达式里的函数对象是临时值，生成器必须持有它的强引用。
def abandon():
    total = 0
    for v in (i * 2 for i in [1, 2, 3, 4]):
        total += v
        if v >= 4:
            break
    return total
ok(abandon() == 6, "break 提前放弃生成器")
ok(sum(1 for x in [1, 2, 3] if probe(x)) == 2, "生成器内调用全局函数（含 if 过滤）")

# 丢弃后不影响后续同名表达式
for _i in range(3):
    _ = next(x for x in [1, 2, 3])
ok(True, "循环中反复创建/丢弃生成器")

# 生成器内调用函数（含异常）正常传播
def boom(v):
    if v == 3:
        raise ValueError("坏值")
    return v

try:
    sum(boom(x) for x in [1, 2, 3])
    ok(False, "生成器内异常应传播")
except ValueError:
    ok(True, "生成器内异常 → 可捕获")

print("GENEXPR PASSED: " + str(passed) + " 项")
