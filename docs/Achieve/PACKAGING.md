# 打包与扩展实现

对应源码：`src/main.cpp`、`src/ext_api.cpp`、`src/abi.h`、`src/ir.cpp`。

## 1. IR 序列化落盘

`lax build` 的第一步是编译并序列化：

```cpp
IRProgram prog = comp.compileFile(file);
// 处理 --ext：编译 .so 并写入 prog.extensions
auto irBytes = serializeIR(prog);
```

序列化格式见 [IR 实现](IR.md#4-二进制序列化)。

## 2. 扩展编译与内嵌

### 2.1 编译扩展源码

`compileExtension(srcPath, outSo)`：

1. 用 `mkdtemp("/tmp/lax_abi_XXXXXX")` 创建临时目录；
2. `embeddedAbiHeader()` 返回内嵌的 `abi.h` 文本，写入临时目录（这样扩展 `#include "abi.h"` 无需外部头文件）；
3. 按 lax 自身目标平台选择编译器：

```cpp
#if defined(__aarch64__)  const char* cxx = "aarch64-linux-gnu-g++";
#elif defined(__arm__)    const char* cxx = "arm-linux-gnueabihf-g++";
#elif defined(__i386__)   const char* cxx = "g++ -m32";
#else                     const char* cxx = "g++";
#endif
```

4. `popen` 执行 `g++ -shared -fPIC -O2 -std=c++17 -I<tmp> <src> -o <out>`，捕获输出；失败则报错退出；
5. 返回 `.so` 路径。

### 2.2 写入 IR

```cpp
prog.extensions.push_back({es, readBinaryFile(soPath)});
unlink(soPath.c_str());
```

扩展源码路径与 `.so` 字节存入 `IRProgram::extensions`，随 IR 一起序列化。

## 3. 自拼接打包

```cpp
std::string self = readSelf();   // /proc/self/exe

FILE* f = fopen(outPath, "wb");
fwrite(self.data(), 1, self.size(), f);           // 1) lax 自身
fwrite(irBytes.data(), 1, irBytes.size(), f);      // 2) IR
fwrite("LAXTRAIL", 1, 8, f);                       // 3) 魔数
uint64_t irSize = irBytes.size();
fwrite(&irSize, 8, 1, f);                          // 4) IR 长度
fclose(f);
chmod(outPath, 0755);
```

产物 = **完整 lax 可执行文件 + IR + 尾部标记**。因为 lax 本身包含编译器、VM、JIT、内置函数和标准库，所以打包产物自带运行所需的一切，无需安装 lax。

## 4. 嵌入模式启动

`main()` 最先检查是否处于嵌入模式：

```cpp
vector<uint8_t> irBytes;
if (loadEmbeddedIR("/proc/self/exe", irBytes)) {
    IRProgram prog = deserializeIR(irBytes);
    vector<string> args = { selfPath, argv[1..] };
    return runProgram(prog, args);
}
```

`loadEmbeddedIR(selfPath, out)`：

1. 打开自身，定位文件末尾 16 字节；
2. 读取 8 字节，校验是否为 `LAXTRAIL`；
3. 读取 `u64 irSize`，校验 `size >= 16 + irSize`；
4. 从 `size - 16 - irSize` 处读取 `irSize` 字节到 `out`；
5. 成功返回 true。

若文件尾部没有标记（普通 `lax`），则走正常 CLI 解析（`run/ast/build/version`）。

## 5. 扩展加载

### 5.1 运行时 `--ext`

`VM::loadExtension(path)`：

```cpp
void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
if (auto setApi = (SetApiFn)dlsym(handle, "lax_set_api"))
    setApi(&g_extApi);                     // 注入 API 函数指针表
auto reg = (RegFn)dlsym(handle, "lax_extension_register");
reg((LaxVM*)this);
extHandles.push_back(handle);
```

- 用 `dlopen` 加载 `.so`；
- 查找并调用 `lax_set_api(LaxApi*)`，把宿主的 API 函数指针表注入扩展持有的 `lax_api`（老扩展无此符号则跳过，保持兼容）；
- 查找并调用 `lax_extension_register(LaxVM*)` 入口；
- 句柄保存在 `extHandles`（进程生命周期内不关闭）。

**为什么用函数指针表**：静态链接的可执行文件不导出动态符号（`--export-dynamic` 对静态链接无效），扩展 `.so` 若直接引用 `lax_value_int` 等宿主符号会在 `dlopen` 时报 `undefined symbol`。改为函数指针表后，`abi.h` 的宏把 `lax_value_int(...)` 展开为 `lax_api->value_int(...)`，扩展 `.so` 里只有自己持有的 `lax_api` 全局符号，**零宿主符号依赖**，因此静态版 `lax` 也能加载扩展。扩展源码写法完全不变。

### 5.2 内嵌扩展

`VM::loadEmbeddedExtensions(exts)`：

```cpp
for (auto& [name, bytes] : exts) {
    char tmpl[] = "/tmp/lax_ext_XXXXXX.so";
    int fd = mkstemps(tmpl, 3);
    write(fd, bytes.data(), bytes.size());
    close(fd);
    loadExtension(tmpl);   // dlopen
    unlink(tmpl);          // 映射已建立，删除临时文件
}
```

内嵌扩展被写入临时 `.so`、加载后立即删除；`dlopen` 的映射在进程内仍有效。

### 5.3 ABI 注册

`lax_register_function(vm, module, name, fn, userdata)`（见 `ext_api.cpp`）：

- `module` 为空 → 注册全局内置函数；否则复用/创建 `ModuleObj` 并注册模块函数；
- 用 lambda 把 `LaxNativeFn`（C 接口）包装为 `NativeFunction`（C++ `std::function`）：
  - 为每个参数 `new Value(x)` 构造临时 `LaxValue*` 数组；
  - 调用 C 函数；
  - 释放临时参数，移动返回值到 `Value`；
  - 返回 `NULL` 视为 `None`。

`LaxValue` 的构造与读取函数（`lax_value_int` 等）直接操作内部 `Value`，屏蔽布局细节。这些函数的指针集中存放在 `g_extApi`（`LaxApi` 表）中，加载扩展时注入。对外头文件文本由 `embeddedAbiHeader()` 提供，与 `src/abi.h` 等价（含函数指针表与重定向宏；宿主侧定义 `LAX_ABI_HOST` 关闭宏以保留真实函数定义）。

## 6. 打包流程总览

```
file.x ──┬─▶ Lexer/Parser/AST/Compiler ──▶ IRProgram
         │
         └─(--ext e.cpp)─▶ 临时 abi.h + g++ ──▶ .so 字节 ──▶ prog.extensions
                                      │
                                      ▼
                            serializeIR(prog) ──▶ irBytes
                                      │
                                      ▼
                   readSelf() + irBytes + "LAXTRAIL" + u64 ──▶ out
                                      │
                                      ▼
                              chmod +x out
```

## 7. 设计取舍

- **自拼接而非链接器注入**：实现简单，无需修改链接脚本；代价是每个产物都携带完整 lax 二进制（体积较大）。
- **尾部标记**：启动时只读末尾 16 字节即可判断模式，开销极小。
- **扩展内嵌为字节**：保证独立程序携带扩展，无需外部 `.so` 文件；代价是启动时写临时文件。
- **临时目录安全**：用 `mkdtemp` / `mkstemps` 生成随机路径，避免冲突。
