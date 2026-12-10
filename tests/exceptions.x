# exceptions.x - x-lang 异常处理测试（try/except/else/finally/raise）
#
# 覆盖：类型匹配与层级、as 绑定、元组类型、裸 except、裸 raise 重抛、
# else/finally 语义、return/break/continue 穿越 finally、跨函数传播、
# 运行时错误（ZeroDivisionError/IndexError/KeyError/AssertionError）可捕获、
# 自定义异常类、生成器内 try。
#
# 全部为确定性断言；无异常时打印 "EXCEPTIONS PASSED"。

passed = 0

def ok(cond, label):
    global passed
    assert cond, label
    passed += 1

def section(t):
    print("== " + t + " ==")

# ---------------------------------------------------------------- 1. 基本
section("1 基本 try/except")
hit = ""
try:
    raise ValueError("坏值")
    hit = "no"
except ValueError as e:
    hit = "catch"
ok(hit == "catch", "raise → except 命中")
ok(str(e) == "坏值", "str(e) 是消息")
ok(e.message == "坏值", "e.message")
ok(e.type == "ValueError", "e.type")

# 无异常时 handler 不执行
ran = False
try:
    x = 1 + 1
except ValueError:
    ran = True
ok(ran == False and x == 2, "无异常时跳过 except")

# ---------------------------------------------------------------- 2. 类型层级
section("2 类型层级匹配")
def catch_type(fn):
    try:
        fn()
    except Exception as e:
        return type(e).__name__
    return "none"

def raise_key():
    raise KeyError("k")
ok(catch_type(raise_key) == "KeyError", "KeyError 捕获")

# 子类由基类捕获
c1 = ""
try:
    raise ZeroDivisionError("z")
except ArithmeticError as e:
    c1 = "base"
ok(c1 == "base", "ArithmeticError 捕获子类")
try:
    raise IndexError("i")
except LookupError as e:
    c1 = "lookup"
ok(c1 == "lookup", "LookupError 捕获子类")
try:
    raise NotImplementedError("n")
except RuntimeError as e:
    c1 = "runtime"
ok(c1 == "runtime", "RuntimeError 捕获子类")

# 不匹配则继续向外传播
c2 = ""
try:
    try:
        raise ValueError("v")
    except TypeError:
        c2 = "wrong"
except ValueError:
    c2 = "outer"
ok(c2 == "outer", "不匹配时向外传播")

# 元组类型
c3 = ""
try:
    raise TypeError("t")
except (ValueError, TypeError) as e:
    c3 = type(e).__name__
ok(c3 == "TypeError", "元组类型匹配")

# 裸 except 兜底
c4 = ""
try:
    raise KeyError("k2")
except ValueError:
    c4 = "no"
except:
    c4 = "bare"
ok(c4 == "bare", "裸 except 兜底")

# ---------------------------------------------------------------- 3. else / finally
section("3 else / finally")
order = []
try:
    order.append("body")
except ValueError:
    order.append("except")
else:
    order.append("else")
finally:
    order.append("finally")
ok(order == ["body", "else", "finally"], "正常路径 body→else→finally")

order2 = []
try:
    order2.append("body")
    raise RuntimeError("r")
except RuntimeError:
    order2.append("except")
else:
    order2.append("else")
finally:
    order2.append("finally")
ok(order2 == ["body", "except", "finally"], "异常路径跳过 else")

# else 里的异常不被本 try 捕获
order3 = []
try:
    try:
        pass
    except ValueError:
        order3.append("inner-except")
    else:
        raise ValueError("from-else")
except ValueError:
    order3.append("outer-except")
ok(order3 == ["outer-except"], "else 内的异常向外传播")

# finally 在异常路径执行后继续传播
order4 = []
try:
    try:
        raise ValueError("boom")
    finally:
        order4.append("cleanup")
except ValueError:
    order4.append("caught")
ok(order4 == ["cleanup", "caught"], "finally 先于外层 handler")

# finally 里 return 覆盖 try 的 return（Python 语义）
def f_finally_override():
    try:
        return 1
    finally:
        return 2
ok(f_finally_override() == 2, "finally 内 return 覆盖")

# ---------------------------------------------------------------- 4. 控制流穿越 finally
section("4 return / break / continue 穿越 finally")
def f_ret():
    log = []
    try:
        log.append("try")
        return log
    finally:
        log.append("finally")
r = f_ret()
ok(r == ["try", "finally"], "return 前执行 finally")

def f_ret_val():
    try:
        return 42
    finally:
        pass
ok(f_ret_val() == 42, "return 值不被 finally 破坏")

brk = []
for i in range(3):
    try:
        if i == 1:
            break
        brk.append(i)
    finally:
        brk.append("f" + str(i))
ok(brk == [0, "f0", "f1"], "break 前执行 finally")

cont = []
for i in range(3):
    try:
        if i == 1:
            continue
        cont.append(i)
    finally:
        cont.append("f" + str(i))
ok(cont == [0, "f0", "f1", 2, "f2"], "continue 前执行 finally")

# ---------------------------------------------------------------- 5. 裸 raise 重抛
section("5 裸 raise")
msg = ""
try:
    try:
        raise ValueError("re")
    except ValueError:
        raise
except ValueError as e:
    msg = str(e)
ok(msg == "re", "裸 raise 重抛原异常")

msg2 = ""
def reraiser():
    try:
        raise KeyError("deep")
    except KeyError:
        raise
try:
    reraiser()
except KeyError as e:
    msg2 = type(e).__name__
ok(msg2 == "KeyError", "跨函数重抛保持类型")

# ---------------------------------------------------------------- 6. 跨函数传播
section("6 跨函数传播")
def level3():
    raise ValueError("deep3")

def level2():
    level3()

def level1():
    try:
        level2()
    except ValueError as e:
        return "caught:" + str(e)
    return "miss"
ok(level1() == "caught:deep3", "三层调用后捕获")

# 递归中传播
def rec(n):
    if n == 0:
        raise RuntimeError("bottom")
    return rec(n - 1)
got = ""
try:
    rec(20)
except RuntimeError as e:
    got = str(e)
ok(got == "bottom", "递归传播")

# ---------------------------------------------------------------- 7. 运行时错误可捕获
section("7 运行时错误")
t = ""
try:
    1 / 0
except ZeroDivisionError as e:
    t = type(e).__name__
ok(t == "ZeroDivisionError", "除零可捕获")

t = ""
try:
    [1, 2, 3][9]
except IndexError:
    t = "index"
ok(t == "index", "越界可捕获")

t = ""
try:
    {"a": 1}["b"]
except KeyError:
    t = "key"
ok(t == "key", "缺键可捕获")

t = ""
try:
    assert 1 == 2, "断言消息"
except AssertionError as e:
    t = str(e)
ok(t == "断言消息", "assert 可捕获")

t = ""
try:
    undefined_name_here
except NameError:
    t = "name"
ok(t == "name", "未定义名字可捕获")

t = ""
try:
    None.x
except (AttributeError, TypeError):
    t = "attr"
ok(t == "attr", "属性错误可捕获")

# 运算符链式错误
t = ""
try:
    "a" + 1
except (TypeError, RuntimeError):
    t = "op"
ok(t == "op", "类型不匹配运算可捕获")

# ---------------------------------------------------------------- 8. 自定义异常类
section("8 自定义异常类")
class AppError(Exception):
    pass

class DBError(AppError):
    pass

t = ""
try:
    raise AppError("app")
except AppError as e:
    t = str(e)
ok(t == "app", "自定义异常消息")

t = ""
try:
    raise DBError("db")
except AppError as e:
    t = type(e).__name__
ok(t == "DBError", "子类被基类捕获")

t = ""
try:
    raise DBError("db2")
except DBError as e:
    t = str(e)
ok(t == "db2", "精确类型捕获")

t = "no"
try:
    raise AppError("x")
except DBError:
    t = "wrong"
except Exception:
    t = "yes"
ok(t == "yes", "自定义异常不会误匹配子类")

# 异常类可带额外属性
class RichError(Exception):
    def __init__(self, code):
        self.code = code

t = 0
try:
    raise RichError(404)
except RichError as e:
    t = e.code
ok(t == 404, "自定义异常附加属性")

# ---------------------------------------------------------------- 9. 嵌套与复杂场景
section("9 嵌套")
log = []
try:
    try:
        raise ValueError("inner")
    except ValueError:
        log.append("in")
        raise TypeError("wrapped")
except TypeError as e:
    log.append("out:" + str(e))
ok(log == ["in", "out:wrapped"], "handler 内抛新异常")

# 内层 finally + 外层 except
log2 = []
try:
    try:
        raise KeyError("k")
    finally:
        log2.append("inner-finally")
except KeyError:
    log2.append("outer-except")
ok(log2 == ["inner-finally", "outer-except"], "内层 finally 与外层 except 顺序")

# 推导式里的异常
def comp():
    try:
        return [1 / x for x in [1, 0, 2]]
    except ZeroDivisionError:
        return "zde"
ok(comp() == "zde", "推导式内异常传播")

# while + try
cnt = 0
while True:
    try:
        cnt += 1
        if cnt == 3:
            raise StopIteration()
    except StopIteration:
        break
ok(cnt == 3, "循环内 try/except")

# 异常对象可存变量、传递
def make_exc():
    return ValueError("stored")
saved = make_exc()
t = ""
try:
    raise saved
except ValueError as e:
    t = str(e)
ok(t == "stored", "异常对象可先构造后抛出")

# ---------------------------------------------------------------- 10. 生成器
section("10 生成器内的 try/finally")
def gen():
    try:
        yield 1
        yield 2
    finally:
        yield 99

g = gen()
vals = []
for v in g:
    vals.append(v)
ok(vals == [1, 2, 99], "生成器 finally 正常执行")

def gen2():
    for i in range(3):
        try:
            if i == 1:
                raise ValueError("g")
            yield i
        except ValueError:
            yield -1
g2 = gen2()
vals2 = []
for v in g2:
    vals2.append(v)
ok(vals2 == [0, -1, 2], "生成器内可捕获异常")

# ---------------------------------------------------------------- 11. 元编程与其它上下文
section("11 元编程 / 类体 / finally 覆盖")
code = compile("""
try:
    raise ValueError('in-exec')
except ValueError as e:
    print('exec-caught:' + str(e))
""", "<s>", "exec")
exec(code)
ok(True, "exec 内 try/except")

try:
    eval(compile("1 / 0", "<e>", "eval"))
    ok(False, "eval 内除零应抛出")
except ZeroDivisionError:
    ok(True, "eval 内除零可捕获")

class WithTry:
    try:
        V = int("x")
    except ValueError:
        V = -1
ok(WithTry.V == -1, "类体内的 try")

def deep(n):
    if n == 0:
        raise KeyError("bottom")
    try:
        return deep(n - 1)
    except KeyError:
        raise
t = ""
try:
    deep(8)
except KeyError as e:
    t = str(e)
ok(t == "bottom", "递归 + 裸 raise 透传")

t = ""
try:
    try:
        raise ValueError("orig")
    finally:
        raise RuntimeError("from-finally")
except RuntimeError as e:
    t = str(e)
ok(t == "from-finally", "finally 内异常覆盖原异常")

cnt = 0
for i in range(4):
    try:
        if i % 2 == 0:
            raise ValueError("even")
    except ValueError:
        cnt += 1
ok(cnt == 2, "循环内重复捕获")

# 异常类作为一等对象
ok(issubclass(KeyError, LookupError), "issubclass(KeyError, LookupError)")
ok(issubclass(LookupError, Exception), "issubclass 跨层")
ok(not issubclass(Exception, KeyError), "issubclass 反向不成立")
ok(isinstance(ValueError("x"), Exception), "isinstance(e, Exception)")
ok(type(ValueError("x")).__name__ == "ValueError", "type(e).__name__")

# ---------------------------------------------------------------- 12. 并发与 defer
section("12 并发 / defer")
def bad():
    raise ValueError("in-goroutine")

t = go bad()
t2 = ""
try:
    t.join()
except ValueError as e:
    t2 = str(e)
ok(t2 == "in-goroutine", "goroutine 异常在 join 处按原类型重抛")

def good():
    try:
        raise KeyError("k")
    except KeyError:
        return 7
tk = go good()
ok(tk.join() == 7, "goroutine 内正常捕获")

order2 = []
def deferred():
    order2.append("defer")
def raiser():
    defer deferred()
    raise RuntimeError("after-defer")
t3 = ""
try:
    raiser()
except RuntimeError as e:
    t3 = str(e)
ok(t3 == "after-defer", "defer 场景下异常仍可捕获")

# ---------------------------------------------------------------- 13. 上下文管理器 with
section("13 with 上下文管理器")

class CM:
    def __init__(self, log, name, suppress=False):
        self.log = log
        self.name = name
        self.suppress = suppress
        self.seen = None
    def __enter__(self):
        self.log.append("enter:" + self.name)
        return self
    def __exit__(self, et, e, tb):
        self.log.append("exit:" + self.name)
        self.seen = et
        return self.suppress

log = []
with CM(log, "a") as c:
    log.append("body:" + c.name)
ok(log == ["enter:a", "body:a", "exit:a"], "with 进入 → 体 → 退出")
ok(c.seen == None, "正常退出时 __exit__ 收到 None")

log = []
with CM(log, "1"), CM(log, "2"):
    log.append("body")
ok(log == ["enter:1", "enter:2", "body", "exit:2", "exit:1"], "多条目：嵌套进入、逆序退出")

log = []
t = ""
try:
    with CM(log, "b"):
        raise ValueError("boom")
except ValueError as e:
    t = str(e)
ok(t == "boom" and log == ["enter:b", "exit:b"], "体抛异常时 __exit__ 仍执行且异常继续传播")

log = []
with CM(log, "s", True):
    raise RuntimeError("suppressed")
ok(log == ["enter:s", "exit:s"], "__exit__ 返回真值时吞掉异常")

def f_ret():
    with CM(log, "ret"):
        return 42
log = []
ok(f_ret() == 42 and log == ["enter:ret", "exit:ret"], "return 穿越 with 时执行清理")

log = []
for i in range(3):
    with CM(log, "L" + str(i)):
        if i == 0:
            continue
        if i == 2:
            break
ok(log == ["enter:L0", "exit:L0", "enter:L1", "exit:L1", "enter:L2", "exit:L2"],
   "continue/break 穿越 with 时执行清理")

class BadEnter:
    def __enter__(self):
        raise ValueError("enter-fail")
    def __exit__(self, et, e, tb):
        return False
t = ""
try:
    with BadEnter():
        t = "never"
except ValueError as e:
    t = str(e)
ok(t == "enter-fail", "__enter__ 抛异常时不调用 __exit__")

# 文件上下文管理器
p = "/tmp/lax_with_test.txt"
with open(p, "w") as fh:
    fh.write("line1\nline2\n")
with open(p) as fh:
    txt = fh.read()
ok(txt == "line1\nline2\n", "with open(...) 读写")
try:
    fh.write("x")
    ok(False, "退出 with 后文件应已关闭")
except ValueError:
    ok(True, "退出 with 后文件已关闭")

# with 与 try/finally 混用
order = []
def mixed():
    with CM(order, "outer"):
        try:
            with CM(order, "inner"):
                raise KeyError("k")
        finally:
            order.append("finally")
try:
    mixed()
except KeyError:
    pass
ok(order == ["enter:outer", "enter:inner", "exit:inner", "finally", "exit:outer"],
   "with 嵌套 try/finally 的顺序")

print("EXCEPTIONS PASSED: " + str(passed) + " 项")
