# 标准库

x-lang 内置 10 个模块，可用 `import` 或 `from ... import ...` 直接使用。模块在首次导入时创建并缓存。

## 1. `sys` — 解释器状态

| 成员 | 说明 |
|------|------|
| `sys.argv` | 程序参数列表，`argv[0]` 为脚本路径 |
| `sys.platform` | 平台字符串（`linux` / `macos` / `windows` / `unknown`） |
| `sys.version` | 版本字符串 `x-lang 1.0` |
| `sys.exit([code])` | 以指定退出码结束进程，默认 0 |

```python
from sys import argv
print(argv)
```

## 2. `os` — 操作系统接口

| 函数 | 说明 |
|------|------|
| `os.getcwd() -> str` | 当前工作目录 |
| `os.listdir([path]) -> list` | 目录条目名列表；默认 `.` |
| `os.remove(path) -> None` | 删除文件 |
| `os.path_join(*parts) -> str` | 用 `/` 拼接路径片段 |

```python
import os
print(os.listdir("."))
```

## 3. `math` — 数学函数

| 成员 | 说明 |
|------|------|
| `math.pi` / `math.e` / `math.inf` | 常量 |
| `sqrt(x)`、`fabs(x)` | 平方根、绝对值 |
| `sin(x)`、`cos(x)`、`tan(x)`、`atan2(y, x)` | 三角函数 |
| `log(x[, base])`、`log2(x)`、`log10(x)` | 对数 |
| `exp(x)`、`pow(x, y)` | 指数、幂 |
| `floor(x)`、`ceil(x)` | 取整 |
| `degrees(x)`、`radians(x)` | 角度/弧度转换 |

```python
import math
print(math.sqrt(16), math.pi, math.floor(2.9))
```

## 4. `json` — JSON 编解码

| 函数 | 说明 |
|------|------|
| `json.dumps(value) -> str` | 序列化为 JSON 字符串，支持 None/bool/数值/字符串/列表/字典 |
| `json.loads(text) -> value` | 解析 JSON 字符串 |

```python
import json
s = json.dumps({"a": 1, "b": [True, None]})
d = json.loads(s)
```

## 5. `time` — 时间与计时

| 函数 | 说明 |
|------|------|
| `time.time() -> float` | Unix 时间戳（秒） |
| `time.sleep(seconds) -> None` | 睡眠 |
| `time.perf_counter() -> float` | 高精度单调计时器 |

```python
import time
t0 = time.perf_counter()
time.sleep(0.01)
print(time.perf_counter() - t0)
```

## 6. `random` — 随机数

| 函数 | 说明 |
|------|------|
| `random.random() -> float` | `[0, 1)` 随机浮点 |
| `random.randint(a, b) -> int` | `[a, b]` 随机整数 |
| `random.choice(seq)` | 随机选取一个元素 |
| `random.seed(n) -> None` | 设置种子 |

```python
import random
random.seed(1)
print(random.randint(1, 6))
```

## 7. `re` — 正则表达式

| 函数 | 说明 |
|------|------|
| `re.match(pattern, text)` | 从开头匹配 |
| `re.search(pattern, text)` | 任意位置搜索 |
| `re.fullmatch(pattern, text)` | 全串匹配 |
| `re.findall(pattern, text) -> list` | 所有匹配 |
| `re.finditer(pattern, text) -> iterator` | 匹配迭代器 |
| `re.sub(pattern, repl, text) -> str` | 替换 |
| `re.split(pattern, text) -> list` | 分割 |

匹配结果对象（见 [内建类型方法](TYPES.md#9-正则匹配对象)）支持 `group()`、`groups()`、`start()`、`end()`。

```python
import re
m = re.search(r"(\d+)-(\d+)", "a 12-34 b")
if m:
    print(m.group(0), m.group(1), m.group(2))
```

## 8. `argparse` — 命令行参数解析

| 接口 | 说明 |
|------|------|
| `argparse.ArgumentParser()` | 创建解析器 |
| `parser.add_argument(name, ...)` | 添加参数定义 |
| `parser.parse_args()` | 解析 `sys.argv`，返回命名空间 |
| `parser.parse_known_args()` | 解析已知参数，返回 `(namespace, rest)` |

命名空间支持属性访问与 `get/set/keys` 方法（见 [内建类型方法](TYPES.md#10-参数命名空间)）。

```python
import argparse
p = argparse.ArgumentParser()
p.add_argument("--name", default="world")
args = p.parse_args()
print(args.name)
```

## 9. `ast` — 语法树工具

| 函数 | 说明 |
|------|------|
| `ast.parse(source) -> AST` | 解析源码为 AST 节点 |
| `ast.dump(node) -> str` | AST 的字符串表示 |
| `ast.walk(node) -> list` | 深度优先遍历所有节点 |
| `ast.literal_eval(node) -> value` | 从字面量 AST 求值 |

```python
import ast
tree = ast.parse("1 + 2")
for node in ast.walk(tree):
    print(type(node))
```

## 10. `tokenize` — 分词工具

| 函数 | 说明 |
|------|------|
| `tokenize.tokenize(source) -> list` | 返回 token 对象列表 |

Token 对象含类型、文本、行列号等属性。

```python
import tokenize
for tok in tokenize.tokenize("x = 1"):
    print(tok)
```

## 模块导入形式

```python
import os                        # os.getcwd()
import math as m                 # m.sqrt()
from sys import argv             # argv
from os import getcwd, listdir   # getcwd(), listdir()
```

文件模块：`import foo` 查找 `foo.x`（在当前目录及编译搜索目录中）。

各模块的具体实现见 [标准库实现](../Achieve/OBJECTS.md)。
