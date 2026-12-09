# 并发测试（对照 docs/FEATURES.md 第 6 节）
async def af(x):
    return x * 2
assert await af(3) == 6

def work():
    return 42
t = go work()
assert t.join() == 42
assert t.done() == True

ch = make(chan int, 4)
ch <- 1
ch <- 2
assert <-ch == 1
assert <-ch == 2

ch2 = make(chan int, 1)
assert ch2.try_send(7) == True
assert ch2.try_recv() == 7
assert ch2.try_recv() == False

ch3 = make(chan int, 1)
ch3 <- 5
select:
    case v := <-ch3:
        assert v == 5
    case ch3 <- 9:
        pass

ch4 = make(chan int, 1)
select:
    case <-ch4:
        assert False
    default:
        pass

log = []
def d1():
    log.append("d1")
def d2():
    log.append("d2")
def withdefers():
    defer d1()
    defer d2()
    log.append("body")
withdefers()
assert log == ["body", "d2", "d1"]

lock = Lock()
lock.acquire()
lock.release()
assert lock.try_acquire() == True
lock.release()

counter = 0
def bump():
    global counter
    counter += 1
tasks = []
for i in range(4):
    tasks.append(go bump())
for tk in tasks:
    tk.join()
assert counter == 4

print("CONCURRENCY PASSED")
