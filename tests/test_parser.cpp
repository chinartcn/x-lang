// 临时解析冒烟测试
#include "../src/lexer.h"
#include "../src/parser.h"
#include <fstream>
#include <sstream>
#include <cstdio>

using namespace lax;

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_parser file.x [--tokens]\n"); return 2; }
    std::ifstream f(argv[1]);
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
    std::stringstream ss; ss << f.rdbuf();
    std::string src = ss.str();
    try {
        Lexer lx(src, argv[1]);
        auto toks = lx.tokenize();
        if (argc > 2 && std::string(argv[2]) == "--tokens") {
            for (auto& t : toks) printf("%-8s %s\n", t.typeName().c_str(), t.text.c_str());
            return 0;
        }
        Parser p(std::move(toks), argv[1]);
        auto* m = p.parseModule();
        printf("%s\n", m->dump().c_str());
    } catch (XError& e) {
        fprintf(stderr, "Error: %s\n", e.what());
        return 1;
    }
    return 0;
}
