# 面向对象与类型系统测试（对照 docs/FEATURES.md 第 4~5 节）
interface Shape:
    def area(self) -> float:
        pass

class Base:
    kind = "base"
    def __init__(self, v: int):
        self.v = v
    def show(self) -> str:
        return "Base" + str(self.v)

class Derived(Base):
    def show(self) -> str:
        return "Derived" + str(self.v)

d = Derived(3)
assert d.v == 3
assert d.show() == "Derived3"
assert Base.show(d) == "Base3"
assert d instanceof Derived
assert d instanceof Base
assert not (d instanceof int)
assert d.kind == "base"

class Sq(Shape):
    def __init__(self, s: int):
        self.s = s
    def area(self) -> float:
        return self.s * self.s
assert Sq(3).area() == 9.0

enum Color:
    RED = 1
    GREEN
    BLUE = 3
assert Color.RED == 1 and Color.GREEN == 2 and Color.BLUE == 3

class Vec:
    def __init__(self, x: int):
        self.x = x
    def __add__(self, o):
        return Vec(self.x + o.x)
    def __eq__(self, o):
        return self.x == o.x
assert (Vec(1) + Vec(2)).x == 3
assert Vec(1) == Vec(1)

# 参数属性：自动赋值给 self
class Priv:
    def __init__(self, private a: int, public b: int, readonly c: int):
        pass
p = Priv(1, 2, 3)
assert p.a == 1 and p.b == 2 and p.c == 3

# 反射：类文档字符串与类级变量注解
class Ann:
    """类文档"""
    x: int = 1
    y: str = "a"
assert Ann.__doc__ == "类文档"
assert Ann.__annotations__["x"] == "int"

# 函数反射
def docfn(a: int, b: str = "x") -> str:
    """函数文档"""
    return b * a
assert docfn.__doc__ == "函数文档"
assert docfn.__annotations__["a"] == "int"
assert docfn.__annotations__["return"] == "str"
assert docfn.__name__ == "docfn"

# 类型系统
x: int = 42
assert x == 42
def identity<T>(v: T) -> T:
    return v
assert identity(5) == 5
assert (42 as string) == "42"
assert ("5" as int) == 5
assert (42 satisfies int) == 42
assert typeof 42 == "int"
assert typeof 3.14 == "float"
assert typeof "s" == "str"
assert typeof True == "bool"
assert typeof None == "NoneType"
assert typeof [1] == "list"
assert typeof (1,) == "tuple"
assert typeof {"a": 1} == "dict"
assert typeof {1} == "set"
assert (42!) == 42
z: int | string = 1
assert z == 1

# 类型别名（编译期展开）
type MyInt = int
def usealias(v: MyInt) -> int:
    return v + 1
assert usealias(1) == 2

# concept 与带约束泛型
concept Numeric:
    def double(self) -> int:
        pass

class HasDouble:
    def double(self) -> int:
        return 2

def gen<T: Numeric>(v: T) -> int:
    return v.double()
assert gen(HasDouble()) == 2
assert isinstance(HasDouble(), HasDouble)

# constexpr
constexpr LIMIT = 10 * 10
assert LIMIT == 100
constexpr def cfun() -> int:
    return 7
assert cfun() == 7

# globals / locals
gx = 42
def showlocals():
    lx = 7
    return locals()["lx"]
assert showlocals() == 7
assert globals()["gx"] == 42

# ---------------------------------------------------------------- super()
class Animal:
    def __init__(self, name):
        self.name = name
    def speak(self):
        return self.name + " ..."
    def who(self):
        return "Animal"

class Dog(Animal):
    def __init__(self, name, breed):
        super().__init__(name)
        self.breed = breed
    def speak(self):
        return super().speak() + " woof"
    def who(self):
        return "Dog<" + super().who() + ">"

dg = Dog("Rex", "lab")
assert dg.name == "Rex" and dg.breed == "lab"      # super().__init__ 初始化父类字段
assert dg.speak() == "Rex ... woof"                # super().method() 调用父类实现
assert dg.who() == "Dog<Animal>"

# 三层继承：super() 指向直接基类
class Puppy(Dog):
    def speak(self):
        return "baby " + super().speak()
assert Puppy("Bit", "mix").speak() == "baby Bit ... woof"

# 关键字参数与语句形式
class Cat(Animal):
    def __init__(self, name):
        super().__init__(name=name)
        super().speak()                             # 语句位置：结果丢弃
assert Cat("Tom").name == "Tom"

# 异常子类里调用父类构造
class MyError(ValueError):
    def __init__(self, msg):
        super().__init__(msg)
assert MyError("oops").message == "oops"

# 嵌套函数里用显式两参形式
class Bird(Animal):
    def make(self):
        def inner():
            return super(Animal, self).who()
        return inner()
assert Bird("Tweety").make() == "Animal"

print("OOP TYPES PASSED")
