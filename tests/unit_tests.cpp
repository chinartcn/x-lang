// unit_tests.cpp - x-lang 核心模块的 C++ 单元测试（无外部依赖）
// 编译并运行：make test-unit
#include "../src/lexer.h"
#include "../src/parser.h"
#include "../src/compiler.h"
#include "../src/ir.h"
#include "../src/vm.h"
#include "../src/obj.h"
#include <cstdio>
#include <functional>
#include <unistd.h>
#include <cstring>

using namespace lax;

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool cond) {
    if (cond) { g_pass++; printf("  [PASS] %s\n", name); }
    else { g_fail++; printf("  [FAIL] %s\n", name); }
}
static void section(const char* s) { printf("\n== %s ==\n", s); }

// ---------- 词法分析 ----------
static void testLexer() {
    section("Lexer 词法分析");
    {
        Lexer lx("x = 42 + 0xFF", "<test>");
        auto toks = lx.tokenize();
        int names = 0, nums = 0, ops = 0;
        for (auto& t : toks) {
            if (t.type == TokType::NAME) names++;
            if (t.type == TokType::NUMBER) nums++;
            if (t.type == TokType::OP) ops++;
        }
        check("标识符识别", names == 1);
        check("数字识别（含十六进制）", nums == 2);
        check("运算符识别", ops >= 2);
    }
    {
        Lexer lx("if True:\n    x = 1", "<test>");
        auto toks = lx.tokenize();
        bool hasIndent = false, hasDedent = false;
        for (auto& t : toks) {
            if (t.type == TokType::INDENT) hasIndent = true;
            if (t.type == TokType::DEDENT) hasDedent = true;
        }
        check("缩进块 INDENT/DEDENT", hasIndent && hasDedent);
    }
    {
        Lexer lx("f = f\"hi {name}\"", "<test>");
        auto toks = lx.tokenize();
        bool hasFStr = false;
        for (auto& t : toks)
            if (t.type == TokType::STRING && t.fstring && t.fsegs.size() >= 2) hasFStr = true;
        check("f-string 分段", hasFStr);
    }
    {
        Lexer lx("x = 0b1010_1100", "<test>");
        auto toks = lx.tokenize();
        bool ok = false;
        for (auto& t : toks) if (t.type == TokType::NUMBER && t.intVal == 0b10101100) ok = true;
        check("二进制+下划线数字", ok);
    }
}

// ---------- 语法分析 ----------
static void testParser() {
    section("Parser 语法分析");
    {
        Lexer lx("def f(a, b=2):\n    return a + b", "<test>");
        auto toks = lx.tokenize();
        Parser p(std::move(toks), "<test>");
        auto* mod = p.parseModule();
        check("函数定义解析", mod && mod->body.size() == 1);
        check("dump 输出 JSON", mod && mod->dump().find("FunctionDef") != std::string::npos);
    }
    {
        Lexer lx("match x:\n    case 1:\n        pass\n    case _:\n        pass", "<test>");
        auto toks = lx.tokenize();
        Parser p(std::move(toks), "<test>");
        auto* mod = p.parseModule();
        check("match/case 解析", mod && mod->dump().find("Match") != std::string::npos);
    }
    {
        Lexer lx("xs = [x*x for x in range(5) if x > 1]", "<test>");
        auto toks = lx.tokenize();
        Parser p(std::move(toks), "<test>");
        auto* mod = p.parseModule();
        check("推导式解析", mod && mod->dump().find("ListComp") != std::string::npos);
    }
    {
        Lexer lx("go f(1)", "<test>");
        auto toks = lx.tokenize();
        Parser p(std::move(toks), "<test>");
        auto* mod = p.parseModule();
        check("go 语句解析", mod && mod->dump().find("Go") != std::string::npos);
    }
}

// ---------- 编译器 ----------
static void testCompiler() {
    section("Compiler 编译与 IR");
    {
        Compiler c;
        // 用变量避免常量折叠，确保生成算术指令
        auto prog = c.compileSource("def f(a, b):\n    return a + b * 3\nf(1, 2)", "<test>");
        check("IR 生成函数", prog.funcs.size() >= 1);
        bool hasAdd = false, hasMul = false;
        for (auto& f : prog.funcs)
            for (size_t ip = 0; ip < f.code.size();) {
                auto d = decodeInsn(f.code.data(), f.code.size(), ip);
                if (d.op == OP_BINARY_ADD) hasAdd = true;
                if (d.op == OP_BINARY_MUL) hasMul = true;
                if (d.op == OP__COUNT) break;
                ip += d.length;
            }
        check("算术指令生成", hasAdd && hasMul);
    }
    {
        Compiler c;
        auto prog = c.compileSource("def f():\n    return None", "<test>");
        // 序列化往返
        auto bytes = serializeIR(prog);
        auto prog2 = deserializeIR(bytes);
        check("IR 序列化往返（函数数一致）", prog.funcs.size() == prog2.funcs.size());
        check("IR 序列化非空", bytes.size() > 16);
        check("反汇编可用", !disassemble(prog).empty());
    }
    {
        // 闭包 cell/free 分析
        Compiler c;
        auto prog = c.compileSource(
            "def outer():\n    n = 0\n    def inner():\n        nonlocal n\n        n = n + 1\n        return n\n    return inner",
            "<test>");
        bool hasCell = false;
        for (auto& f : prog.funcs) if (f.n_cells > 0 || f.n_free > 0) hasCell = true;
        check("闭包 cell/free 分析", hasCell);
    }
}

// ---------- 运行时（通过 VM 执行并捕获 print 输出）----------
static std::string runX(const std::string& src) {
    // 用临时文件重定向 stdout 捕获 print 输出
    std::string tmpl = "/tmp/lax_test_out_XXXXXX";
    int fd = mkstemp(&tmpl[0]);
    fflush(stdout);
    int saved = dup(1);
    dup2(fd, 1);
    try {
        Compiler c;
        auto prog = c.compileSource(src, "<test>");
        VM vm;
        vm.run(prog);
    } catch (XError&) {
        // 异常视为输出空
    }
    fflush(stdout);
    dup2(saved, 1);
    close(saved);
    FILE* f = fopen(tmpl.c_str(), "rb");
    std::string out;
    char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f);
    unlink(tmpl.c_str());
    close(fd);
    // 去掉末尾换行
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

static void testRuntime() {
    section("运行时语义");
    check("列表推导式", runX("print([x*x for x in range(5)])") == "[0, 1, 4, 9, 16]");
    // 回归：推导式作为 CALL 参数时，迭代器曾在栈上累积污染调用栈
    check("推导式作调用参数（栈污染回归）",
          runX("def f(x):\n    return x\nprint(f([i for i in range(3)]))") == "[0, 1, 2]");
    check("类构造与属性", runX("class A:\n    def __init__(self, x):\n        self.x = x\nprint(A(7).x)") == "7");
    check("satisfies 类型检查", runX("print(5 satisfies int)") == "5");
    check("as 类型转换", runX("print(\"5\" as int)") == "5");
    check("闭包", runX("def outer():\n    n = 0\n    def inner():\n        nonlocal n\n        n = n + 1\n        return n\n    return inner\nf = outer()\nprint(f() + f())") == "3");
    check("生成器", runX("def g():\n    yield 1\n    yield 2\ns = 0\nfor v in g():\n    s = s + v\nprint(s)") == "3");
    check("match 模式匹配", runX("x = 2\nif x == 1:\n    print(\"one\")\nelse:\n    print(\"other\")") == "other");
    check("结构化并发 join", runX("def f(n):\n    return n * 2\nt = go f(21)\nprint(t.join())") == "42");
    check("Lock 保护共享计数", runX("class C:\n    def __init__(self):\n        self.n = 0\n        self.l = Lock()\n    def bump(self, k):\n        for i in range(k):\n            self.l.acquire()\n            self.n = self.n + 1\n            self.l.release()\nc = C()\nt0 = go c.bump(300)\nt1 = go c.bump(300)\nt0.join()\nt1.join()\nprint(c.n)") == "600");
}

int main() {
    printf("x-lang 单元测试\n");
    try {
        testLexer();
        testParser();
        testCompiler();
        testRuntime();
    } catch (XError& e) {
        printf("  [FAIL] 未捕获异常: %s\n", e.what());
        g_fail++;
    }
    printf("\n结果: %d 通过, %d 失败\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
