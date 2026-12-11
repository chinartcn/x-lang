# regression.x - 回归测试：覆盖并发/类型/JIT 修复
# 所有断言通过则打印 REGRESSION PASSED

import time

# ---------- 类型系统 ----------
assert isinstance(5, int)
assert isinstance("a", str)
assert isinstance(5, (int, str))
assert (5 satisfies int) == 5
assert ("5" as int) == 5
assert type(True) == bool

# concept：标量宽松通过，自定义类型检查方法集
concept Greeter:
    def greet(x) -> str:
        pass
class Dog:
    def greet(self):
        return "woof"
    def bark(self):
        return "woof"
class Rock:
    def weight(self):
        return 1
assert isinstance(Dog(), Greeter)
assert not isinstance(Rock(), Greeter)

# 泛型约束：标量宽松，自定义类型严格
def take<T: Greeter>(x: T):
    return x
assert take(3) == 3
assert take(Dog()).greet() == "woof"

# ---------- 并发 ----------
# 任务函数先睡一会儿：`t.done()` 的断言才有意义。
# 原来这里直接 `return n * 2`，在 TSAN 构建下子线程常常在 go 返回前就跑完了，
# 断言失败与被测行为无关，纯属「用例依赖调度时间」。
def double(n):
    time.sleep(0.05)
    return n * 2
t = go double(21)
assert not t.done()
assert t.join() == 42
assert t.done()

# 通道
ch = make(chan int, 4)
ch <- 10
ch <- 20
assert (<-ch) == 10
assert (<-ch) == 20

# Lock 保护的共享计数（多 goroutine）
class Counter:
    def __init__(self):
        self.n = 0
        self.l = Lock()
    def bump(self, k):
        for i in range(k):
            self.l.acquire()
            self.n = self.n + 1
            self.l.release()
c = Counter()
t0 = go c.bump(200)
t1 = go c.bump(200)
t2 = go c.bump(200)
t0.join()
t1.join()
t2.join()
assert c.n == 600

# ---------- JIT 一致性（JIT 开关下结果应一致）----------
def calc(a, b):
    x = a + b
    y = x * 2 - b // 2
    z = y % 7
    if z > 3:
        return z * z
    return -z
def maybe_none(x):
    if x > 0:
        return x
    return None
for i in range(20):
    calc(i, i + 3)
    maybe_none(i - 10)
assert calc(7, 10) == -1
assert calc(15, 18) == -1
assert maybe_none(-5) is None
assert maybe_none(3) == 3

def neg(x):
    return -x
for i in range(20):
    neg(i)
assert neg(5) == -5

print("REGRESSION PASSED")
