// main.cpp - lax CLI：run / ast / build（含嵌入式二进制执行）
#include "common.h"
#include "lexer.h"
#include "parser.h"
#include "compiler.h"
#include "ir.h"
#include "sampler.h"
#include "vm.h"
#include <sys/stat.h>
#include <unistd.h>
#include <fstream>
#include <new>
#include <exception>

using namespace lax;

namespace lax { const char* embeddedAbiHeader(); }

static void printSourceLine(const std::string& filename, int targetLine, int targetCol,
                            bool caret);
// 运行时错误输出：消息 + 出错那一行源码 + 回溯（顺序固定，方便对照）
static void printRuntimeError(VM& vm, const char* kind, const std::string& msg);

// 编译 C/C++ 扩展为 .so（build --ext）
static std::string compileExtension(const std::string& srcPath, const std::string& outSo) {
    // 写出内嵌 abi.h 供扩展 include "abi.h"
    std::string abiDir = "/tmp/lax_abi_XXXXXX";
    if (mkdtemp(&abiDir[0]) == nullptr) {
        fprintf(stderr, "错误: 无法创建临时目录\n");
        exit(1);
    }
    std::string abiPath = abiDir + "/abi.h";
    FILE* f = fopen(abiPath.c_str(), "wb");
    fputs(embeddedAbiHeader(), f);
    fclose(f);
    // 按 lax 自身的目标平台选择扩展编译器（交叉编译的 lax 用交叉编译器）
#if defined(__aarch64__)
    const char* cxx = "aarch64-linux-gnu-g++";
#elif defined(__arm__)
    const char* cxx = "arm-linux-gnueabihf-g++";
#elif defined(__i386__)
    const char* cxx = "g++ -m32";
#else
    const char* cxx = "g++";
#endif
    std::string cmd = std::string(cxx) + " -shared -fPIC -O2 -std=c++17 -I'" + abiDir + "' '" +
                      srcPath + "' -o '" + outSo + "' 2>&1";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) { fprintf(stderr, "错误: 无法调用 g++\n"); exit(1); }
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
    int rc = pclose(p);
    if (rc != 0) {
        fprintf(stderr, "扩展编译失败:\n%s\n", out.c_str());
        exit(1);
    }
    return outSo;
}

static std::vector<uint8_t> readBinaryFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { fprintf(stderr, "错误: 无法读取 '%s'\n", path.c_str()); exit(1); }
    std::vector<uint8_t> data;
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.insert(data.end(), buf, buf + n);
    fclose(f);
    return data;
}

static const char* USAGE =
    "x-lang 编译器与运行时\n"
    "\n"
    "用法:\n"
    "  lax run <file.x> [--ext e.so] [参数...]  编译并运行（VM+JIT 解释执行）\n"
    "  lax ast <file.x> [--disasm]             输出 AST（JSON）或反汇编 IR\n"
    "  lax build <file.x> [-o 输出] [--ext e.cpp]  打包为独立可执行文件（扩展一并内嵌）\n"
    "  lax version                             版本信息\n"
    "\n"
    "选项:\n"
    "  --no-opt        关闭编译优化\n"
    "  --trace         执行跟踪（调试）\n"
    "  --jit           强制启用 JIT（默认开启）\n"
    "  --no-jit        禁用 JIT\n"
    "  --jit-threshold N  设置热点阈值（默认 8；1 = 首次调用即编译，用于测试）\n";

static std::string readFileOrDie(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        fprintf(stderr, "错误: 无法打开文件 '%s'\n", path.c_str());
        exit(1);
    }
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

// 读取自身可执行文件内容
static std::string readSelf() {
    std::string path = "/proc/self/exe";
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        fprintf(stderr, "错误: 无法读取自身可执行文件\n");
        exit(1);
    }
    std::string s;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

// 嵌入式 IR 检测：文件尾部 trailer = "LAXTRAIL" + u64 ir_size
static bool loadEmbeddedIR(const std::string& selfPath, std::vector<uint8_t>& out) {
    FILE* f = fopen(selfPath.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (size < 16) { fclose(f); return false; }
    fseek(f, size - 16, SEEK_SET);
    char magic[8];
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "LAXTRAIL", 8) != 0) {
        fclose(f);
        return false;
    }
    uint64_t irSize = 0;
    if (fread(&irSize, 8, 1, f) != 1) { fclose(f); return false; }
    fclose(f);
    if (irSize == 0 || (uint64_t)size < 16 + irSize) return false;
    FILE* f2 = fopen(selfPath.c_str(), "rb");
    fseek(f2, size - 16 - (long)irSize, SEEK_SET);
    out.resize(irSize);
    if (fread(out.data(), 1, irSize, f2) != irSize) { fclose(f2); return false; }
    fclose(f2);
    return true;
}

static int runProgram(const IRProgram& prog, std::vector<std::string> args,
                      const std::vector<std::string>& extPaths = {}) {
    VM vm;
    vm.argv = std::move(args);
    try {
        for (auto& e : extPaths) vm.loadExtension(e);
        vm.loadEmbeddedExtensions(prog.extensions);
        vm.run(prog);
    } catch (XError& e) {
        printRuntimeError(vm, "错误", e.what());
        return 1;
    }
    return 0;
}

// 编译错误定位：把出错那一行原文和脱字符打印出来。
// 行号/列号来自 lexer（列按字节计），中文注释之后的行列可能偏一点，
// 但对「报错位置到底在哪」这个最常见困惑足够。
// caret=false：运行时错误没有列号，只显示源码行。
static void printSourceLine(const std::string& filename, int targetLine, int targetCol,
                            bool caret) {
    if (filename.empty() || targetLine <= 0) return;
    std::ifstream f(filename);
    if (!f) return;
    std::string line, last;
    int ln = 0;
    bool exact = false;
    while (std::getline(f, line)) {
        ++ln;
        if (ln == targetLine) { exact = true; break; }
        last = line;
    }
    if (!exact) {
        if (last.empty()) return;
        line = last;          // 行号越界（如文件末尾缺内容）：显示最后一行
        ln = targetLine;
    }
    if (ln != targetLine) return;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    // 超长行（压缩过的 JSON / 生成的表格）会把整条错误信息冲没，
    // 截断到 200 字符；列号相应夹到截断点，避免 caret 跑到屏幕外。
    static const size_t kMaxShow = 200;
    if (line.size() > kMaxShow) {
        line = line.substr(0, kMaxShow - 3) + "...";
        if (targetCol > (int)kMaxShow) targetCol = (int)kMaxShow;
    }
    std::string num = std::to_string(targetLine);
    std::string pad(num.size(), ' ');
    fprintf(stderr, "  %s | %s\n", num.c_str(), line.c_str());
    if (!caret) return;
    int col = exact ? targetCol : (int)line.size() + 1;   // 越界（EOF）时指向行尾
    if (col > 0) {
        std::string sp;
        for (int i = 0; i < col - 1 && i < (int)line.size(); i++)
            sp += (line[i] == '\t' ? '\t' : ' ');
        fprintf(stderr, "  %s | %s^\n", pad.c_str(), sp.c_str());
    }
}

static void printSourceContext(const lax::XError& e) {
    printSourceLine(e.filename, e.line, e.col, true);
}

static void printRuntimeError(VM& vm, const char* kind, const std::string& msg) {
    // 先取回溯：顺带把「最内层帧的文件/行」记到 vm.lastErrorFile/Line
    std::string bt = vm.lastBacktrace.empty() ? vm.backtrace() : vm.lastBacktrace;
    fprintf(stderr, "%s: %s\n", kind, msg.c_str());
    printSourceLine(vm.lastErrorFile, vm.lastErrorLine, 0, false);
    if (!bt.empty()) fprintf(stderr, "回溯 (最近调用在上):\n%s", bt.c_str());
}

int main(int argc, char** argv) {
    // ---- 嵌入模式：自身带 IR trailer ----
    {
        std::vector<uint8_t> irBytes;
        std::string selfPath = "/proc/self/exe";
        if (loadEmbeddedIR(selfPath, irBytes)) {
            try {
                IRProgram prog = deserializeIR(irBytes);
                std::vector<std::string> args;
                args.push_back(selfPath);
                for (int i = 1; i < argc; i++) args.push_back(argv[i]);
                return runProgram(prog, args);
            } catch (XError& e) {
                fprintf(stderr, "错误: %s\n", e.what());
                return 1;
            }
        }
    }

    if (argc < 2) {
        fputs(USAGE, stderr);
        return 2;
    }
    std::string cmd = argv[1];

    if (cmd == "version" || cmd == "--version" || cmd == "-V") {
        printf("x-lang 1.0.0 (lax)\n");
        // 构建时由 Makefile 注入：一眼看出跑的是不是最新源码（避免"改了没生效"的误会）
#ifdef LAX_COMMIT
        printf("构建: %s", LAX_COMMIT);
#ifdef LAX_BUILD_DATE
        printf(" (%s)", LAX_BUILD_DATE);
#endif
        printf("\n");
#endif
        printf("VM + JIT (x86-64/x86-32/arm64/arm32)\n");
        return 0;
    }
    if (cmd == "help" || cmd == "--help" || cmd == "-h") {
        fputs(USAGE, stdout);
        return 0;
    }

    if (cmd == "run") {
        if (argc < 3) { fprintf(stderr, "错误: 缺少文件参数\n用法: lax run <file.x>\n"); return 2; }
        std::string file;
        std::vector<std::string> progArgs;
        std::vector<std::string> extPaths;
        bool noOpt = false, noJit = false, trace = false;
        uint32_t jitThreshold = 0;
        bool afterDash = false;
        for (int i = 2; i < argc; i++) {
            std::string a = argv[i];
            if (afterDash) { progArgs.push_back(a); continue; }
            if (a == "--") { afterDash = true; continue; }
            if (a == "--ext" && i + 1 < argc) { extPaths.push_back(argv[++i]); continue; }
            if (a == "--no-opt") { noOpt = true; continue; }
            if (a == "--no-jit") { noJit = true; continue; }
            if (a == "--jit") { noJit = false; continue; }
            if (a == "--jit-threshold" && i + 1 < argc) {
                jitThreshold = (uint32_t)strtoul(argv[++i], nullptr, 10);
                continue;
            }
            if (a == "--trace") { trace = true; continue; }
            if (file.empty()) file = a;
            else progArgs.push_back(a);
        }
        if (file.empty()) { fprintf(stderr, "错误: 缺少文件参数\n"); return 2; }

        CompileOptions opts;
        opts.optimize = !noOpt;
        opts.searchDirs.push_back(".");
        Compiler comp(opts);
        IRProgram prog;
        try {
            prog = comp.compileFile(file);
        } catch (XError& e) {
            fprintf(stderr, "编译错误: %s\n", e.what());
            printSourceContext(e);
            if (!e.via.empty())
                fprintf(stderr, "  （该文件由 %s 导入）\n", e.via.c_str());
            return 1;
        }
        std::vector<std::string> args;
        args.push_back(file);
        for (auto& a : progArgs) args.push_back(a);
        VM vm;
        vm.argv = std::move(args);
        vm.traceMode = trace;
        vm.profOn = getenv("LAX_PROF") != nullptr;
        if (noJit && vm.jit) vm.jit->enabled = false;
        if (jitThreshold > 0 && vm.jit) vm.jit->threshold = jitThreshold;
        samplerStart();   // LAX_SAMPLE=1 时启用，否则零开销
        try {
            for (auto& e : extPaths) vm.loadExtension(e);
            vm.loadEmbeddedExtensions(prog.extensions);
            vm.run(prog);
            if (vm.profOn) vm.profDump();
        } catch (UncaughtException& e) {
            printRuntimeError(vm, "未捕获的异常", e.what());
            return 1;
        } catch (XError& e) {
            printRuntimeError(vm, "运行时错误", e.what());
            samplerStop();
            return 1;
        } catch (std::bad_alloc&) {
            // 大分配（如 [0]*1e8 在 ulimit 下）过去直接 std::terminate → rc=134，
            // 脚本层面看不到任何信息。转成可读的 MemoryError。
            printRuntimeError(vm, "运行时错误", "MemoryError: 内存不足");
            samplerStop();
            return 1;
        } catch (std::exception& e) {
            // 兜底：任何未预期的 C++ 异常都要变成一条正常报错，不能让进程 abort
            printRuntimeError(vm, "运行时错误", std::string("内部错误: ") + e.what());
            samplerStop();
            return 1;
        }
        samplerStop();
        return 0;
    }

    if (cmd == "ast") {
        if (argc < 3) { fprintf(stderr, "错误: 缺少文件参数\n"); return 2; }
        std::string file;
        bool disasm = false;
        for (int i = 2; i < argc; i++) {
            std::string a = argv[i];
            if (a == "--disasm") disasm = true;
            else if (file.empty()) file = a;
        }
        std::string src = readFileOrDie(file);
        try {
            if (disasm) {
                CompileOptions opts;
                opts.searchDirs.push_back(".");
                Compiler comp(opts);
                IRProgram prog = comp.compileFile(file);
                printf("%s", disassemble(prog).c_str());
            } else {
                Lexer lx(src, file);
                auto toks = lx.tokenize();
                Parser p(std::move(toks), file);
                auto* mod = p.parseModule();
                printf("%s\n", mod->dump().c_str());
            }
        } catch (XError& e) {
            fprintf(stderr, "错误: %s\n", e.what());
            return 1;
        }
        return 0;
    }

    if (cmd == "build") {
        if (argc < 3) { fprintf(stderr, "错误: 缺少文件参数\n用法: lax build <file.x> [-o out]\n"); return 2; }
        std::string file;
        std::string outPath;
        bool noOpt = false;
        std::vector<std::string> progArgs;
        std::vector<std::string> extSrcs;
        bool afterDash = false;
        for (int i = 2; i < argc; i++) {
            std::string a = argv[i];
            if (afterDash) { progArgs.push_back(a); continue; }
            if (a == "--") { afterDash = true; continue; }
            if (a == "-o" && i + 1 < argc) { outPath = argv[++i]; continue; }
            if (a == "--ext" && i + 1 < argc) { extSrcs.push_back(argv[++i]); continue; }
            if (a == "--no-opt") { noOpt = true; continue; }
            if (file.empty()) file = a;
            else progArgs.push_back(a);
        }
        if (file.empty()) { fprintf(stderr, "错误: 缺少文件参数\n"); return 2; }
        if (outPath.empty()) {
            outPath = file;
            auto dot = outPath.rfind('.');
            if (dot != std::string::npos && outPath.substr(dot) == ".x")
                outPath = outPath.substr(0, dot);
        }

        // 1) 编译为二进制 IR
        CompileOptions opts;
        opts.optimize = !noOpt;
        opts.searchDirs.push_back(".");
        Compiler comp(opts);
        IRProgram prog;
        try {
            prog = comp.compileFile(file);
        } catch (XError& e) {
            fprintf(stderr, "编译错误: %s\n", e.what());
            printSourceContext(e);
            if (!e.via.empty())
                fprintf(stderr, "  （该文件由 %s 导入）\n", e.via.c_str());
            return 1;
        }
        // 编译 C/C++ 扩展并嵌入 IR
        for (auto& es : extSrcs) {
            std::string soPath = "/tmp/lax_build_ext_XXXXXX.so";
            if (mkstemps(&soPath[0], 3) < 0) { fprintf(stderr, "错误: 临时文件创建失败\n"); return 1; }
            compileExtension(es, soPath);
            prog.extensions.push_back({es, readBinaryFile(soPath)});
            unlink(soPath.c_str());
        }

        auto irBytes = serializeIR(prog);

        // 2) 读取自身（VM+JIT+系统 API）
        std::string self = readSelf();

        // 3) 打包：自身 + IR + trailer
        FILE* f = fopen(outPath.c_str(), "wb");
        if (!f) { fprintf(stderr, "错误: 无法写入 '%s'\n", outPath.c_str()); return 1; }
        fwrite(self.data(), 1, self.size(), f);
        fwrite(irBytes.data(), 1, irBytes.size(), f);
        fwrite("LAXTRAIL", 1, 8, f);
        uint64_t irSize = irBytes.size();
        fwrite(&irSize, 8, 1, f);
        fclose(f);
        chmod(outPath.c_str(), 0755);

        printf("已构建 %s（IR %zu 字节，函数 %zu，常量 %zu）\n",
               outPath.c_str(), irBytes.size(), prog.funcs.size(), prog.consts.size());
        return 0;
    }

    fprintf(stderr, "未知命令: %s\n\n%s", cmd.c_str(), USAGE);
    return 2;
}
