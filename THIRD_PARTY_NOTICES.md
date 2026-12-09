# 第三方库许可声明

x-lang 内嵌以下第三方单文件库，各自保留原许可证。

## 1. SLJIT — BSD-2-Clause

- 版本：内嵌于 `third_party/sljit/`
- 用途：跨平台 JIT 代码生成
- 许可证全文见 `third_party/sljit/LICENSE`

## 2. nlohmann/json — MIT

- 版本：v3.11.3，单头文件 `third_party/nlohmann/json.hpp`
- 用途：`json` 模块（dumps/loads/load/dump）
- 上游：https://github.com/nlohmann/json
- 许可证：

```
MIT License

Copyright (c) 2013-2024 Niels Lohmann <https://nlohmann.me/>

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 3. xhash.h — MIT（本项目自写）

- 位置：`third_party/xhash/xhash.h`
- 用途：`hashlib` / `base64` / `binascii` 模块（MD5/SHA1/SHA256/SHA512/CRC32/Base64/URL 编码）
- 实现：纯 C++11 单文件，无外部依赖；SHA 常量由本项目用高精度小数生成并校验

```
MIT License

Copyright (c) 2026 x-lang contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
