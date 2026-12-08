// 临时编译测试：.x → IR → 反汇编 + 序列化往返
#include "../src/compiler.h"
#include <cstdio>

using namespace lax;

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_compile file.x [--bin out.ir]\n"); return 2; }
    try {
        Compiler c;
        auto prog = c.compileFile(argv[1]);
        if (argc > 3 && std::string(argv[2]) == "--bin") {
            auto bytes = serializeIR(prog);
            FILE* f = fopen(argv[3], "wb");
            fwrite(bytes.data(), 1, bytes.size(), f);
            fclose(f);
            auto prog2 = deserializeIR(bytes);
            printf("serialized %zu bytes, roundtrip ok (funcs=%zu)\n",
                   bytes.size(), prog2.funcs.size());
            return 0;
        }
        printf("%s", disassemble(prog).c_str());
    } catch (XError& e) {
        fprintf(stderr, "Error: %s\n", e.what());
        return 1;
    }
    return 0;
}
