# implements 编译期检查
interface Shape2:
    def area(self) -> float:
        pass
class Sq implements Shape2:
    def __init__(self, s):
        self.s = s
    def area(self):
        return self.s * self.s
sq = Sq(5)
assert sq.area() == 25
assert sq instanceof Shape2

# select（非阻塞多路）
ch = make(chan int, 2)
ch <- 1
got = -1
select:
    case v := <-ch:
        got = v
    default:
        got = 0
assert got == 1

# 空 select（无 default，有就绪通道）
ch2 = make(chan int, 1)
ch2 <- 7
select:
    case x := <-ch2:
        assert x == 7
    default:
        assert false

# goroutine：后台执行 + chan 同步
done = make(chan bool, 1)
def worker():
    done <- true
go worker()
select:
    case <-done:
        pass
    default:
        sleep1ms()
        select:
            case <-done:
                pass
            default:
                pass

# defer 执行顺序（LIFO）
trace = []
def defertest():
    trace.append("enter")
    defer trace.append("first")
    defer trace.append("second")
    trace.append("body")
defertest()
# defer 在 return 后执行：second, first（LIFO）
assert trace == ["enter", "body", "second", "first"]

# 高级类型特性（描述串运行时宽松检查）
type ID = int | string
v1: ID = 5
v2: ID = "abc"
q: `id-${string}` = "id-1"
m: {[K in keyof object]: int} = Object { a: 1 }
c: int extends int ? string : int = "cond"
i: infer T = 1
k: keyof int = "x"
assert v1 == 5 and v2 == "abc"

# typeof/空安全
nn: int? = None
assert nn == None
nn2: int? = 3
assert nn2!

# 运算符重载比较
class Money:
    def __init__(self, amt):
        self.amt = amt
    def __eq__(self, other):
        return self.amt == other.amt
    def __lt__(self, other):
        return self.amt < other.amt
assert Money(1) == Money(1)
assert Money(1) < Money(2)

print("ADVANCED FEATURES PASSED")
