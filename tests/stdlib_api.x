# 标准库 API 覆盖测试（对照 docs/api/STDLIB.md）
import sys, os, math, json, time, random, re, hashlib, base64, binascii, uuid
import urllib.parse, struct, csv, pathlib, collections, itertools, functools
import statistics, heapq, bisect, string, textwrap, datetime, shutil

# sys
assert isinstance(sys.argv, list)
assert sys.version != ""
assert sys.platform != ""

# os
assert os.getcwd() != ""
assert os.path_join("a", "b") == "a/b"
assert os.path_basename("/x/y.txt") == "y.txt"
assert os.path_dirname("/x/y.txt") == "/x"
assert os.path_splitext("/x/y.txt")[0] == "/x/y"

# math
assert math.sqrt(4) == 2.0
assert abs(math.pi - 3.14159265358979) < 1e-9
assert math.floor(2.7) == 2 and math.ceil(2.1) == 3
assert math.pow(2, 3) == 8.0
assert math.gcd(12, 18) == 6
assert math.lcm(4, 6) == 12
assert math.factorial(5) == 120

# json
s = json.dumps({"a": 1, "b": [1, 2, None]}, indent=2)
assert json.loads(s)["b"] == [1, 2, None]
assert json.dumps("你好", ensure_ascii=False) == '"你好"'

# time
assert time.time() > 0
assert time.perf_counter() >= 0
assert time.monotonic() >= 0
assert len(time.localtime()) == 8

# random
r = random.random()
assert 0 <= r < 1
assert random.randint(1, 3) in [1, 2, 3]
assert random.choice([1, 2]) in [1, 2]
random.seed(1)

# re
assert re.match("a+", "aaa") != None
assert re.findall("[0-9]+", "a1b22") == ["1", "22"]
assert re.sub("[0-9]", "#", "a1b2") == "a#b#"
assert re.split(",", "a,b") == ["a", "b"]

# hashlib
assert hashlib.sha256("abc").hexdigest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
h = hashlib.md5()
h.update("ab")
h.update("c")
assert h.hexdigest() == "900150983cd24fb0d6963f7d28e17f72"
assert len(hashlib.algorithms_available) > 0

# base64 / binascii
assert base64.b64encode("hi") == "aGk="
assert base64.b64decode("aGk=") == "hi"
assert binascii.hexlify("hi") == "6869"
assert binascii.unhexlify("6869") == "hi"

# uuid
assert uuid.uuid4() != ""
assert uuid.uuid5(uuid.NAMESPACE_DNS, "x") != ""

# urllib.parse（quote 用 %20 编码空格；quote_plus 用 +）
assert urllib.parse.quote("a b") == "a%20b"
assert urllib.parse.unquote("a%20b") == "a b"
assert urllib.parse.quote_plus("a b") == "a+b"
assert urllib.parse.unquote_plus("a+b") == "a b"

# struct
assert struct.unpack(">hi", struct.pack(">hi", 258, 16909060)) == [258, 16909060]
assert struct.calcsize(">hi") == 6

# csv
assert csv.read("a,b" + chr(10) + "1,2") == [["a", "b"], ["1", "2"]]
assert "a,b" in csv.write([["a", "b"], ["1", "2"]])

# pathlib
pth = pathlib.Path("/tmp/x.txt")
assert pth.name == "x.txt"
assert pth.stem == "x"
assert pth.suffix == ".txt"

# collections
cnt = collections.Counter([1, 1, 2])
assert cnt[1] == 2
assert cnt.get(9) == None
assert cnt.most_common(1)[0][0] == 1
dq = collections.deque([1, 2])
dq.append(3)
assert dq.to_list() == [1, 2, 3]

# itertools
assert list(itertools.chain([1], [2])) == [1, 2]
assert list(itertools.repeat("x", 2)) == ["x", "x"]
assert list(itertools.accumulate([1, 2, 3])) == [1, 3, 6]
assert list(itertools.combinations([1, 2, 3], 2)) == [[1, 2], [1, 3], [2, 3]]

# functools
assert functools.reduce(lambda a, b: a + b, [1, 2, 3]) == 6
add2 = functools.partial(lambda a, b: a + b, 2)
assert add2(3) == 5

# statistics
assert statistics.mean([1, 2, 3]) == 2
assert statistics.median([1, 3, 2]) == 2

# heapq
heap = [3, 1, 2]
heapq.heapify(heap)
assert heapq.heappop(heap) == 1
heapq.heappush(heap, 0)
assert heap[0] == 0
assert heapq.nlargest(2, [1, 5, 3]) == [5, 3]

# bisect
arr = [1, 2, 2, 3]
assert bisect.bisect_left(arr, 2) == 1
assert bisect.bisect_right(arr, 2) == 3
bisect.insort_left(arr, 2)
assert arr[1] == 2

# string
assert string.ascii_lowercase != ""
assert string.capwords("hello world") == "Hello World"

# textwrap
assert len(textwrap.wrap("a b c d", 3)) >= 2
assert textwrap.dedent("  x") == "x"
assert textwrap.indent("x", "  ") == "  x"

# datetime
dt_date = datetime.date(2024, 1, 2)
assert dt_date.year == 2024 and dt_date.month == 1 and dt_date.day == 2
dt = datetime.datetime(2024, 1, 2, 3, 4, 5)
assert dt.hour == 3 and dt.minute == 4 and dt.second == 5
assert dt.isoformat().startswith("2024-01-02")
td = datetime.timedelta(days=1, seconds=30)
assert td.days == 1
assert td.total_seconds() == 86430

print("STDLIB API PASSED")
