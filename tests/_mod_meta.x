# _mod_meta.x - module_name.x 用的被导入模块（下划线开头，不单独运行）
#
# 用于验证导入模块的自省变量：__name__ 应为模块名而非 "__main__"，
# __file__ 应为该模块自身的源码路径。

NAME_AT_IMPORT = __name__
FILE_AT_IMPORT = __file__

# 模块体内的 __name__ 判断：被导入时必须为假
BRANCH = "imported"
if __name__ == "__main__":
    BRANCH = "main"

def whoami():
    return __name__

def meta_pair():
    return (__name__, __file__)
