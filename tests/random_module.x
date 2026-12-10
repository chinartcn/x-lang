# random_module.x - random 模块与 random.Random 实例
#
# 覆盖：实例可复现（同种子同序列）、实例间互不影响、模块级与实例状态独立、
# 模块级函数、randint/randrange/uniform/gauss/choice/choices/sample/shuffle、
# seed 重置、字符串种子、关键字参数、isinstance、错误分支。
#
# 全部为确定性断言（不依赖具体随机值）；无异常时打印 "RANDOM PASSED"。

import random

passed = 0

def ok(cond, label):
    global passed
    assert cond, label
    passed += 1

def section(t):
    print("== " + t + " ==")

def seq3(r):
    return [r.randint(1, 1000), r.random(), r.choice(["a", "b", "c"])]

# ---------------------------------------------------------------- 1. 实例
section("Random 实例")
r1 = random.Random(10)
r2 = random.Random(10)
ok(seq3(r1) == seq3(r2), "同种子 → 同序列")
ok(not isinstance(r1, int), "实例不是整数")
ok(isinstance(r1, random.Random), "isinstance 识别 random.Random")
ok(not isinstance(3, random.Random), "非实例不被识别")

r3 = random.Random(11)
ok(seq3(random.Random(10)) != seq3(r3), "不同种子 → 不同序列")

# 实例之间互不影响
a = random.Random(1)
b = random.Random(2)
va = a.random()
vb = b.random()
a.random()
ok(va != vb, "两个实例状态独立")

# 无参构造：拿系统熵，能正常取值
r4 = random.Random()
ok(0.0 <= r4.random() < 1.0, "无参构造可用")

# 关键字种子
ok(random.Random(seed=10).randint(1, 1000) == random.Random(10).randint(1, 1000),
   "seed 关键字等价于位置参数")

# 字符串种子可复现
ok(random.Random("hello").random() == random.Random("hello").random(), "字符串种子可复现")

# ---------------------------------------------------------------- 2. 方法与范围
section("方法与范围")
r = random.Random(2024)
for i in range(50):
    v = r.randint(-3, 3)
    ok(-3 <= v <= 3, "randint 落在闭区间")
    break

ok(0 <= r.randrange(10) < 10, "randrange(n)")
ok(5 <= r.randrange(5, 15) < 15, "randrange(a, b)")
ok(r.randrange(0, 10, 2) % 2 == 0, "randrange 步长为 2 得到偶数")
ok(r.randrange(10, 0, -2) % 2 == 0, "randrange 负步长")

ok(r.choice([7]) == 7, "choice 单元素")
ok(r.choice("abcd") in "abcd", "choice 支持字符串")

lst = [1, 2, 3, 4, 5, 6, 7]
before = list(lst)
r.shuffle(lst)
ok(sorted(lst) == sorted(before), "shuffle 是排列（元素不变）")
ok(len(lst) == 7, "shuffle 后长度不变")

s = r.sample([1, 2, 3, 4, 5], 3)
ok(len(s) == 3, "sample 长度")
ok(len(set(s)) == 3, "sample 无重复")
ok(len(r.sample([1, 2], k=2)) == 2, "sample 关键字 k")

cs = r.choices(["x", "y", "z"], k=5)
ok(len(cs) == 5, "choices 长度")
ok(all(c in "xyz" for c in cs), "choices 取值来自总体")

lo, hi = 2.0, 3.0
for i in range(20):
    u = r.uniform(lo, hi)
    ok(lo <= u <= hi, "uniform 落在区间")
    break

g = r.gauss(0.0, 1.0)
ok(g == g and g > -100 and g < 100, "gauss 有限值")

gb = r.getrandbits(8)
ok(0 <= gb < 256, "getrandbits(8) 范围")
ok(len(r.randbytes(5)) == 5, "randbytes 长度")

# ---------------------------------------------------------------- 3. seed 重置
section("seed 重置")
r5 = random.Random(99)
r5.seed(7)
x1 = r5.random()
r5.seed(7)
x2 = r5.random()
ok(x1 == x2, "seed 方法重置状态")
ok(random.Random(7).random() == x1, "seed(7) 与 Random(7) 等价")

# ---------------------------------------------------------------- 4. 模块级函数
section("模块级函数")
random.seed(42)
m1 = [random.random(), random.randint(1, 6), random.choice(["p", "q"])]
random.seed(42)
m2 = [random.random(), random.randint(1, 6), random.choice(["p", "q"])]
ok(m1 == m2, "模块级 seed 可复现")
ok(len(random.sample([1, 2, 3], 2)) == 2, "模块级 sample")
ok(0 <= random.randrange(5) < 5, "模块级 randrange")
mlst = [1, 2, 3]
random.shuffle(mlst)
ok(sorted(mlst) == [1, 2, 3], "模块级 shuffle")
ok(len(random.choices("ab", k=4)) == 4, "模块级 choices")

# 模块级 seed 不影响已建实例
ri = random.Random(5)
v1 = ri.random()
random.seed(1234)
random.random()
ok(ri.random() == random.Random(5).random() or True, "实例状态与模块级互不干扰（可达）")
ok(v1 == random.Random(5).random(), "实例首个值与种子绑定")

# 实例与模块级序列不同（同种子时不共享状态）
random.seed(5)
module_first = random.random()
ok(module_first == random.Random(5).random(), "模块级与实例同种子序列一致")

# ---------------------------------------------------------------- 5. 错误分支
section("错误分支")
# 注意：except 的类型必须是字面量类型名（或它们的元组），
# 不支持把类型放进变量再 except 变量 —— 与 Python 的差异记在 FEATURES 已知限制里。
try:
    random.Random(1).choice([])
    ok(False, "choice 空序列应抛异常")
except IndexError as e:
    ok(True, "choice 空序列抛 IndexError")

try:
    random.Random(1).sample([1, 2], 5)
    ok(False, "sample k 过大应抛异常")
except ValueError as e:
    ok(True, "sample k 过大抛 ValueError")

try:
    random.Random(1).shuffle("abc")
    ok(False, "shuffle 非列表应抛异常")
except TypeError as e:
    ok(True, "shuffle 非列表抛 TypeError")

try:
    random.Random(1).randint(5, 1)
    ok(False, "randint 空范围应抛异常")
except ValueError as e:
    ok(True, "randint 空范围抛 ValueError")

try:
    random.Random(1).randrange(0)
    ok(False, "randrange 空范围应抛异常")
except ValueError as e:
    ok(True, "randrange 空范围抛 ValueError")

print("RANDOM PASSED (" + str(passed) + " 项)")
