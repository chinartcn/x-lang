# module_name.x - 模块自省变量 __name__ / __file__
#
# 覆盖：主脚本 __name__ == "__main__"、被导入模块 __name__ == 模块名、
# 模块函数内读 __name__、__file__（主脚本与被导入模块各自是自身路径）、
# if __name__ == "__main__" 惯用法在导入侧的取值、内置模块的 __name__。
#
# 全部为确定性断言；无异常时打印 "MODULE_NAME PASSED"。

import sys
import _mod_meta
from _mod_meta import whoami, meta_pair, NAME_AT_IMPORT, BRANCH

passed = 0

def ok(cond, label):
    global passed
    assert cond, label
    passed += 1

def section(t):
    print("== " + t + " ==")

def ends_with(s, suffix):
    if len(s) < len(suffix):
        return False
    return s[len(s) - len(suffix):] == suffix

# ---------------------------------------------------------------- 1. 主脚本
section("主脚本")
ok(__name__ == "__main__", "主脚本 __name__ 为 __main__")
ok(__name__ != "", "__name__ 非空")
ok(ends_with(__file__, "module_name.x"), "__file__ 指向主脚本自身: " + __file__)
ok(__file__ != "", "__file__ 非空")

# ---------------------------------------------------------------- 2. 被导入模块
section("被导入模块")
ok(_mod_meta.__name__ == "_mod_meta", "import 后模块 __name__: " + _mod_meta.__name__)
ok(NAME_AT_IMPORT == "_mod_meta", "模块顶层读到的 __name__: " + NAME_AT_IMPORT)
ok(whoami() == "_mod_meta", "模块函数内读 __name__: " + whoami())
ok(BRANCH == "imported", "导入侧 if __name__ == '__main__' 为假")
ok(ends_with(_mod_meta.__file__, "_mod_meta.x"), "模块 __file__: " + _mod_meta.__file__)
ok(_mod_meta.__file__ != __file__, "模块 __file__ 与主脚本不同")

pair = meta_pair()
ok(pair[0] == "_mod_meta", "元组返回 __name__")
ok(ends_with(pair[1], "_mod_meta.x"), "元组返回 __file__")

# ---------------------------------------------------------------- 3. 内置模块
section("内置模块")
ok(sys.__name__ == "sys", "内置模块 __name__: " + sys.__name__)

# ---------------------------------------------------------------- 4. 用作普通值
section("作为普通值使用")
label = "main" if __name__ == "__main__" else "lib"
ok(label == "main", "条件表达式按 __main__ 分支")
ok(len(__name__) == 8, "__name__ 参与字符串操作")

def dunder_is_global():
    global __name__
    return __name__ == "__main__"

ok(dunder_is_global(), "函数内经 global 读 __name__ 仍是 __main__")

class Probe:
    tag = __name__
    def name(self):
        return __name__

p = Probe()
ok(Probe.tag == "__main__", "类体内读 __name__")
ok(p.name() == "__main__", "方法内读 __name__")

print("MODULE_NAME PASSED (" + str(passed) + " 项)")
