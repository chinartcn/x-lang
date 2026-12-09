# stdlib.x - 满血标准库回归测试
# 覆盖 22 个内置模块（单文件 C++ 库包装：nlohmann/json + xhash + C++17 标准库）。
# 断言必须完全确定：不得依赖当前时间、随机数具体值、cwd 或环境变量。
# JIT 开/关两模式必须输出完全一致（本文件不调用非确定性 API 的具体结果）。

import json
import base64
import binascii
import hashlib
import uuid
import math
import random
import time
import os
import struct
import csv
import pathlib
import collections
import itertools
import functools
import statistics
import heapq
import bisect
import string
import textwrap
import datetime
import shutil

# ---------------------------------------------------------------- json
j = {"a": 1, "b": [1, 2, None], "c": {"x": True}}
s = json.dumps(j)
assert json.loads(s) == j
assert json.loads('{"n": 3.5}')["n"] == 3.5
assert json.loads('[true, false, null]') == [True, False, None]
assert json.loads('"a\\u0042c"') == "aBc"
assert json.loads('"line\\nnext"') == "line\nnext"
pretty = json.dumps(j, indent=2)
assert "\n" in pretty
assert json.loads(pretty) == j
assert json.dumps("你好") == '"\\u4f60\\u597d"'          # ensure_ascii 默认转义（Python 一致）
assert json.loads(json.dumps("你好")) == "你好"
assert json.dumps("你好", ensure_ascii=False) == '"你好"'
assert json.dumps(j, sort_keys=True).startswith('{"a"')

# ---------------------------------------------------------------- base64
assert base64.b64encode("hello world") == "aGVsbG8gd29ybGQ="
assert base64.b64decode("aGVsbG8gd29ybGQ=") == "hello world"
assert base64.b64encode("f") == "Zg=="
assert base64.b64encode("fo") == "Zm8="
assert base64.urlsafe_b64encode("??") != ""
assert base64.b16encode("hi") == "6869"
assert base64.b16decode("6869") == "hi"

# ---------------------------------------------------------------- binascii
assert binascii.hexlify("abc") == "616263"
assert binascii.unhexlify("616263") == "abc"
assert binascii.crc32("abc") == 891568578

# ---------------------------------------------------------------- hashlib
assert hashlib.md5("abc").hexdigest() == "900150983cd24fb0d6963f7d28e17f72"
assert hashlib.sha1("abc").hexdigest() == "a9993e364706816aba3e25717850c26c9cd0d89d"
assert hashlib.sha256("abc").hexdigest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
assert hashlib.sha512("abc").hexdigest().startswith("ddaf35a193617abacc")
h = hashlib.sha256()
h.update("ab")
h.update("c")
assert h.hexdigest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
assert hashlib.sha256_hex("abc") == hashlib.sha256("abc").hexdigest()
assert len(hashlib.sha256("abc").digest()) == 32
assert len(hashlib.algorithms_available) == 4

# ---------------------------------------------------------------- uuid
u = uuid.uuid4()
assert len(u) == 36
assert u[14] == "4"
assert len(uuid.uuid5(uuid.NAMESPACE_DNS, "example.com")) == 36

# ---------------------------------------------------------------- math
assert math.sqrt(16) == 4.0
assert math.floor(2.9) == 2
assert math.ceil(2.1) == 3
assert math.factorial(5) == 120.0
assert math.gcd(12, 18) == 6
assert math.lcm(4, 6) == 12
assert math.log(8, 2) == 3.0
assert math.degrees(math.pi) == 180.0
assert math.radians(180) == math.pi
assert math.isfinite(1.5) and math.isinf(math.inf) and math.isnan(math.nan)
assert math.fmod(7, 3) == 1.0
assert math.trunc(-2.9) == -2
assert math.copysign(1, -2) == -1.0
assert math.hypot(3, 4) == 5.0
assert math.prod([2, 3, 4]) == 24.0
assert math.isclose(0.1 + 0.2, 0.3)
assert math.tau > 6.28

# ---------------------------------------------------------------- random
random.seed(12345)
r = random.random()
assert r >= 0.0 and r < 1.0
assert random.randint(5, 5) == 5
assert len(random.sample([1, 2, 3, 4, 5], 3)) == 3
assert len(random.choices([1, 2], k=7)) == 7
assert random.uniform(2, 2) == 2.0
assert random.getrandbits(8) < 256
assert len(random.randbytes(4)) == 4
xs = [1, 2, 3]
random.shuffle(xs)
assert len(xs) == 3

# ---------------------------------------------------------------- time
t = time.time()
assert t > 0
assert time.perf_counter() >= 0
assert time.monotonic() >= 0
assert len(time.strftime("%Y")) == 4
assert len(time.localtime()) == 8
assert len(time.gmtime()) == 8

# ---------------------------------------------------------------- os
assert os.path_basename("/a/b/c.txt") == "c.txt"
assert os.path_dirname("/a/b/c.txt") == "/a/b"
assert os.path_splitext("x.py")[1] == ".py"
assert os.path_join("a", "b", "c") == "a/b/c"
assert os.getenv("__XLANG_NO_SUCH_ENV__", "fallback") == "fallback"
assert os.name == "posix"
assert os.sep == "/"
assert os.getpid() > 0
assert os.cpu_count() > 0
assert os.exists(".") == True
assert os.isdir(".") == True

# ---------------------------------------------------------------- struct
assert struct.calcsize(">hi") == 6
p = struct.pack(">hi", 258, 16909060)
assert p == "\x01\x02\x01\x02\x03\x04"
assert struct.unpack(">hi", p) == [258, 16909060]
assert struct.unpack("<I", struct.pack("<I", 16909060)) == [16909060]
assert struct.unpack(">d", struct.pack(">d", 3.5)) == [3.5]
assert struct.unpack("2s", struct.pack("2s", "ab")) == ["ab"]

# ---------------------------------------------------------------- csv
rows = csv.read("a,b\n1,2\n3,4")
assert len(rows) == 3
assert rows[0] == ["a", "b"]
assert rows[2] == ["3", "4"]
assert csv.write([["a", "b"], ["1", "2"]]) == "a,b\n1,2\n"

# ---------------------------------------------------------------- pathlib
p = pathlib.Path("/tmp/foo.txt")
assert p.name == "foo.txt"
assert p.stem == "foo"
assert p.suffix == ".txt"
assert p.parent == "/tmp"
assert p.parts == ["tmp", "foo.txt"]
assert p.joinpath("x") == "/tmp/foo.txt/x"
assert p.__str__() == "/tmp/foo.txt"
assert pathlib.Path("archive.tar.gz").stem == "archive.tar"

# ---------------------------------------------------------------- collections
c = collections.Counter("aabbc")
assert c.get("a") == 2
assert c.get("z") == None
assert c.get("z", 0) == 0
assert c.total() == 5
assert c.most_common(1)[0] == ["a", 2]
d = collections.deque([1, 2, 3])
d.appendleft(0)
d.append(4)
assert d.to_list() == [0, 1, 2, 3, 4]
assert d.pop() == 4
assert d.popleft() == 0
assert d.to_list() == [1, 2, 3]

# ---------------------------------------------------------------- itertools
assert itertools.chain([1, 2], [3, 4]) == [1, 2, 3, 4]
assert itertools.repeat("x", 3) == ["x", "x", "x"]
assert itertools.accumulate([1, 2, 3, 4]) == [1, 3, 6, 10]
assert itertools.combinations([1, 2, 3], 2) == [[1, 2], [1, 3], [2, 3]]
assert len(itertools.permutations([1, 2, 3], 2)) == 6
assert len(itertools.product([1, 2], [3, 4])) == 4

# ---------------------------------------------------------------- functools
def add(a, b):
    return a + b
assert functools.reduce(add, [1, 2, 3, 4]) == 10
assert functools.reduce(add, [1, 2, 3], 10) == 16
inc = functools.partial(add, 10)
assert inc(5) == 15

# ---------------------------------------------------------------- statistics
assert statistics.mean([1, 2, 3, 4]) == 2.5
assert statistics.median([1, 2, 3, 4]) == 2.5
assert statistics.median([3, 1, 2]) == 2.0
assert statistics.mode([1, 1, 2, 3]) == 1.0
assert statistics.variance([1, 2, 3, 4]) > 1.66
assert statistics.pvariance([1, 2, 3, 4]) == 1.25
assert statistics.stdev([1, 2, 3, 4]) > 1.29
assert statistics.min([3, 1, 2]) == 1.0
assert statistics.max([3, 1, 2]) == 3.0

# ---------------------------------------------------------------- heapq
h = [3, 1, 2]
heapq.heapify(h)
heapq.heappush(h, 0)
assert heapq.heappop(h) == 0
assert heapq.nsmallest(2, [5, 3, 9, 1]) == [1, 3]
assert heapq.nlargest(2, [5, 3, 9, 1]) == [9, 5]

# ---------------------------------------------------------------- bisect
a = [1, 3, 5, 7]
assert bisect.bisect_left(a, 5) == 2
assert bisect.bisect_right(a, 5) == 3
assert bisect.bisect_left(a, 0) == 0
assert bisect.bisect_right(a, 9) == 4

# ---------------------------------------------------------------- string
assert string.capwords("hello world") == "Hello World"
assert string.digits == "0123456789"
assert len(string.ascii_letters) == 52
assert "a" in string.hexdigits

# ---------------------------------------------------------------- textwrap
assert textwrap.wrap("hello world foo bar", 9) == ["hello", "world foo", "bar"]
assert textwrap.dedent("  a\n  b") == "a\nb"
assert textwrap.indent("a\nb", ">") == ">a\n>b"
assert textwrap.fill("hello world foo", 9) == "hello\nworld foo"

# ---------------------------------------------------------------- datetime
dt = datetime.datetime(2020, 1, 2, 3, 4, 5)
assert dt.year == 2020
assert dt.month == 1
assert dt.day == 2
assert dt.strftime("%Y/%m/%d") == "2020/01/02"
assert dt.timestamp() > 0
assert dt.isoformat() == "2020-01-02T03:04:05"
td = datetime.timedelta(days=1, seconds=2)
assert td.total_seconds() == 86402.0
assert td.days == 1
assert td.seconds == 2

# ---------------------------------------------------------------- shutil
# 用 pathlib 造一个临时文件，再 copyfile，验证内容一致后清理
tp = pathlib.Path("/tmp/__xlang_stdlib_src__.txt")
tp.write_text("hello shutil")
assert shutil.copyfile("/tmp/__xlang_stdlib_src__.txt", "/tmp/__xlang_stdlib_dst__.txt") == "/tmp/__xlang_stdlib_dst__.txt"
assert pathlib.Path("/tmp/__xlang_stdlib_dst__.txt").read_text() == "hello shutil"
tp.unlink()
os.remove("/tmp/__xlang_stdlib_dst__.txt")
assert os.exists("/tmp") == True

# ---------------------------------------------------------------- urllib
import urllib.parse
assert urllib.parse.quote("a b&c") == "a%20b%26c"
assert urllib.parse.unquote("a%20b%26c") == "a b&c"
assert urllib.parse.urlencode({"a": "b c"}) == "a=b+c"

print("STDLIB PASSED")
