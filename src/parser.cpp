// parser.cpp - x-lang 语法分析器实现（递归下降）
#include "parser.h"

namespace lax {

using namespace ast;

// ---------------------------------------------------------------- token 工具
Token Parser::expectOp(const char* op) {
    if (!checkOp(op)) err(strfmt("期望 '", op, "'，但得到 '", cur().text, "'"));
    return toks[pos++];
}
Token Parser::expectName(const char* what) {
    if (cur().type != TokType::NAME) err(strfmt("期望", what, "，但得到 ", cur().typeName()));
    if (isKeyword(cur().text) && cur().text != "Object")
        err(strfmt("'", cur().text, "' 是关键字，不能作为标识符"));
    return toks[pos++];
}
Token Parser::expectType(TokType t, const char* what) {
    if (cur().type != t) err(strfmt("期望", what, "，但得到 ", cur().typeName()));
    return toks[pos++];
}
void Parser::expectNewline() {
    if (cur().type == TokType::NEWLINE) { pos++; return; }
    if (atEnd()) return;
    err(strfmt("期望语句结束（换行），但得到 '", cur().text, "'"));
}

Parser::Parser(std::vector<Token> toks, const std::string& filename)
    : toks(std::move(toks)), filename(filename) {}

// ---------------------------------------------------------------- 模块
Module* Parser::parseModule() {
    Module* m = make<Module>();
    while (!atEnd()) {
        if (checkType(TokType::NEWLINE)) { pos++; continue; }
        auto stmts = parseStatement();
        for (auto* s : stmts) m->body.push_back(s);
    }
    return m;
}

// ---------------------------------------------------------------- 语句
std::vector<AST*> Parser::parseStmtList(bool) {
    std::vector<AST*> out;
    while (!checkType(TokType::DEDENT) && !atEnd()) {
        auto stmts = parseStatement();
        out.insert(out.end(), stmts.begin(), stmts.end());
    }
    return out;
}

std::vector<AST*> Parser::parseBlock() {
    expectOp(":");
    if (!checkType(TokType::NEWLINE)) {
        // 单行块：if x: pass
        std::vector<AST*> body;
        while (true) {
            body.push_back(parseSimpleStmt());
            if (matchOp(";")) {
                if (checkType(TokType::NEWLINE) || atEnd()) break;
                continue;
            }
            break;
        }
        expectNewline();
        return body;
    }
    expectType(TokType::NEWLINE, "换行");
    expectType(TokType::INDENT, "缩进块");
    auto body = parseStmtList();
    expectType(TokType::DEDENT, "块结束");
    if (body.empty()) err("块不能为空（可用 pass）");
    return body;
}

std::vector<AST*> Parser::parseStatement() {
    // 装饰器
    if (checkOp("@")) {
        std::vector<AST*> decorators;
        while (matchOp("@")) {
            decorators.push_back(parseTest());
            expectNewline();
        }
        if (checkName("def")) return {parseFunctionDef(decorators)};
        if (checkName("class")) return {parseClassDef(decorators)};
        err("装饰器后面必须是 def 或 class");
    }
    if (checkName("def")) return {parseFunctionDef({})};
    if (checkName("class")) return {parseClassDef({})};
    if (checkName("interface")) return {parseInterfaceDef()};
    if (checkName("enum")) return {parseEnumDef()};
    if (checkName("if")) return {parseIf()};
    if (checkName("while")) return {parseWhile()};
    if (checkName("for")) return {parseFor()};
    if (checkName("match")) return {parseMatch()};
    if (checkName("case")) err("case 只能出现在 match 语句中");
    if (checkName("elif") || checkName("else")) err("意外的 'else'/'elif'（没有匹配的 if）");

    // 简单语句行（可含分号）
    std::vector<AST*> out;
    while (true) {
        out.push_back(parseSimpleStmt());
        if (matchOp(";")) {
            if (checkType(TokType::NEWLINE) || atEnd()) break;
            continue;
        }
        break;
    }
    expectNewline();
    return out;
}

AST* Parser::parseSimpleStmt() {
    if (checkName("return")) return parseReturn();
    if (checkName("pass")) { AST* n = make<Pass>(); pos++; return n; }
    if (checkName("break")) { AST* n = make<Break>(); pos++; return n; }
    if (checkName("continue")) { AST* n = make<Continue>(); pos++; return n; }
    if (checkName("global")) return parseGlobalNonlocal(true);
    if (checkName("nonlocal")) return parseGlobalNonlocal(false);
    if (checkName("assert")) return parseAssert();
    if (checkName("import")) return parseImport();
    if (checkName("from")) return parseImport();

    // 赋值 / 注解赋值 / 增强赋值 / 表达式语句
    AST* first = parseExprList();

    // 增强赋值
    static const std::unordered_map<std::string, int64_t> augOps = {
        {"+=", Add}, {"-=", Sub}, {"*=", Mult}, {"/=", Div}, {"//=", FloorDiv},
        {"%=", Mod}, {"**=", Pow}, {"<<=", LShift}, {">>=", RShift},
        {"&=", BitAnd}, {"|=", BitOr}, {"^=", BitXor},
    };
    if (checkOp("+=") || checkOp("-=") || checkOp("*=") || checkOp("/=") ||
        checkOp("//=") || checkOp("%=") || checkOp("**=") || checkOp("<<=") ||
        checkOp(">>=") || checkOp("&=") || checkOp("|=") || checkOp("^=")) {
        AugAssign* n = make<AugAssign>();
        n->target = first;
        auto it = augOps.find(cur().text);
        n->op = it->second;
        pos++;
        n->value = parseExprList();
        return n;
    }

    // 注解赋值：x: T = v 或 x: T
    if (checkOp(":") && first->clsName() == std::string("Name")) {
        pos++;
        AnnAssign* n = make<AnnAssign>();
        n->target = first;
        n->annotation = parseTest();
        if (matchOp("=")) n->value = parseExprList();
        return n;
    }

    // 赋值（支持链式 a = b = c）
    if (checkOp("=")) {
        Assign* n = make<Assign>();
        n->targets.push_back(first);
        AST* value = nullptr;
        while (matchOp("=")) {
            value = parseExprList();
            if (checkOp("=")) { n->targets.push_back(value); continue; }
            break;
        }
        n->value = value;
        return n;
    }

    ExprStmt* n = make<ExprStmt>();
    n->value = first;
    return n;
}

AST* Parser::parseReturn() {
    Return* n = make<Return>();
    pos++;
    if (!checkType(TokType::NEWLINE) && !checkOp(";") && !atEnd() &&
        !checkType(TokType::DEDENT)) {
        n->value = parseExprList();
    }
    return n;
}

AST* Parser::parseAssert() {
    Assert* n = make<Assert>();
    pos++;
    n->test = parseTest();
    if (matchOp(",")) n->msg = parseTest();
    return n;
}

AST* Parser::parseGlobalNonlocal(bool isGlobal) {
    if (isGlobal) { Global* n = make<Global>(); pos++;
        while (true) { n->names.push_back(expectName().text); if (!checkOp(",")) break; pos++; }
        return n;
    } else { Nonlocal* n = make<Nonlocal>(); pos++;
        while (true) { n->names.push_back(expectName().text); if (!checkOp(",")) break; pos++; }
        return n;
    }
}

AST* Parser::parseIf() {
    If* n = make<If>();
    pos++;   // if
    n->test = parseTest();
    n->body = parseBlock();
    if (checkName("elif")) n->orelse = {parseIf()};
    else if (checkName("else")) { pos++; n->orelse = parseBlock(); }
    return n;
}

AST* Parser::parseWhile() {
    While* n = make<While>();
    pos++;
    n->test = parseTest();
    n->body = parseBlock();
    return n;
}

AST* Parser::parseFor() {
    For* n = make<For>();
    pos++;
    noCmp = true;
    n->target = parseExprList();
    noCmp = false;
    if (!checkName("in")) err("for 语句缺少 in");
    pos++;
    n->iter = parseTest();
    n->body = parseBlock();
    return n;
}

// ---- 参数解析 ----
AST* Parser::parseArguments(bool allowDefaults, bool /*allowAnnotations*/) {
    expectOp("(");
    arguments* res = make<arguments>();
    bool seenDefault = false;
    while (!checkOp(")")) {
        // *args 可变参数
        bool isVararg = false;
        if (checkOp("*")) { pos++; isVararg = true; }
        Token name = expectName("参数名");
        arg* a = make<arg>();
        a->name = name.text;
        a->vararg = isVararg;
        if (matchOp(":")) a->annotation = parseTest();
        AST* def = nullptr;
        if (allowDefaults && matchOp("=")) {
            def = parseTest();
            seenDefault = true;
        }
        if (seenDefault && !def)
            err(strfmt("参数 '", name.text, "'：有默认值的参数之后不能出现无默认值参数"));
        res->args.push_back(a);
        if (def) res->defaults.push_back(def);
        if (!checkOp(",")) break;
        pos++;
    }
    expectOp(")");
    return res;
}

AST* Parser::parseFunctionDef(std::vector<AST*> decorators) {
    FunctionDef* n = make<FunctionDef>();
    pos++;   // def
    n->name = expectName("函数名").text;
    // 泛型参数 <T, U>
    if (checkOp("<")) {
        pos++;
        while (true) {
            n->type_params.push_back(expectName("泛型参数").text);
            if (matchOp(",")) continue;
            break;
        }
        expectOp(">");
    }
    n->args = parseArguments(true, true);
    if (matchOp("->")) n->returns = parseTest();
    n->body = parseBlock();
    n->decorator_list = std::move(decorators);
    return n;
}

AST* Parser::parseClassDef(std::vector<AST*> decorators) {
    ClassDef* n = make<ClassDef>();
    pos++;   // class
    n->name = expectName("类名").text;
    if (checkOp("<")) {
        pos++;
        while (true) {
            n->type_params.push_back(expectName("泛型参数").text);
            if (matchOp(",")) continue;
            break;
        }
        expectOp(">");
    }
    if (matchOp("(")) {
        while (!checkOp(")")) {
            n->bases.push_back(parseTest());
            if (!checkOp(",")) break;
            pos++;
        }
        expectOp(")");
    }
    n->body = parseBlock();
    n->decorator_list = std::move(decorators);
    return n;
}

AST* Parser::parseInterfaceDef() {
    InterfaceDef* n = make<InterfaceDef>();
    pos++;   // interface
    n->name = expectName("接口名").text;
    n->body = parseBlock();
    return n;
}

AST* Parser::parseEnumDef() {
    EnumDef* n = make<EnumDef>();
    pos++;   // enum
    n->name = expectName("枚举名").text;
    expectOp(":");
    expectType(TokType::NEWLINE, "换行");
    expectType(TokType::INDENT, "缩进块");
    while (!checkType(TokType::DEDENT) && !atEnd()) {
        Token name = expectName("枚举成员名");
        if (matchOp("=")) {
            Assign* a = make<Assign>();
            Name* target = make<Name>();
            target->id = name.text;
            a->targets.push_back(target);
            a->value = parseTest();
            n->body.push_back(a);
        } else {
            Name* nm = make<Name>();
            nm->id = name.text;
            ExprStmt* s = make<ExprStmt>();
            s->value = nm;
            n->body.push_back(s);
        }
        expectNewline();
    }
    expectType(TokType::DEDENT, "块结束");
    if (n->body.empty()) err("枚举不能为空");
    return n;
}

AST* Parser::parseImport() {
    if (checkName("from")) {
        ImportFrom* n = make<ImportFrom>();
        pos++;
        // 模块路径（支持前导点的相对形式，如 from . import x）
        std::string modName;
        while (matchOp(".")) modName += ".";
        if (cur().type == TokType::NAME && !isKeyword(cur().text)) {
            modName += expectName().text;
            while (matchOp(".")) modName += "." + expectName().text;
        }
        n->module = modName;
        if (!checkName("import")) err("期望 'import'");
        pos++;
        while (true) {
            Alias* a = make<Alias>();
            a->name = expectName("导入名").text;
            if (matchName("as")) a->asname = expectName().text;
            n->names.push_back(a);
            if (!checkOp(",")) break;
            pos++;
        }
        return n;
    }
    Import* n = make<Import>();
    pos++;   // import
    while (true) {
        Alias* a = make<Alias>();
        a->name = expectName("模块名").text;
        while (matchOp(".")) a->name += "." + expectName().text;
        if (matchName("as")) a->asname = expectName().text;
        n->names.push_back(a);
        if (!checkOp(",")) break;
        pos++;
    }
    return n;
}

// ---------------------------------------------------------------- match
AST* Parser::parseMatch() {
    Match* n = make<Match>();
    pos++;   // match
    n->subject = parseExprList();
    expectOp(":");
    expectType(TokType::NEWLINE, "换行");
    expectType(TokType::INDENT, "缩进块");
    while (checkName("case")) {
        pos++;
        MatchCase* c = make<MatchCase>();
        c->pattern = parsePattern();
        if (matchName("if")) c->guard = parseTest();
        c->body = parseBlock();
        n->cases.push_back(c);
    }
    expectType(TokType::DEDENT, "块结束");
    if (n->cases.empty()) err("match 语句至少需要一个 case");
    return n;
}

AST* Parser::parsePattern() { return parseOrPattern(); }

AST* Parser::parseOrPattern() {
    AST* first = parseClosedPattern();
    if (!checkOp("|")) return first;
    MatchOr* n = make<MatchOr>();
    n->patterns.push_back(first);
    while (matchOp("|")) n->patterns.push_back(parseClosedPattern());
    return n;
}

AST* Parser::parseClosedPattern() {
    // 字面量
    if (checkType(TokType::NUMBER)) {
        MatchValue* n = make<MatchValue>();
        const Token& t = cur();
        Constant* c = make<Constant>();
        if (t.isFloat) c->value = t.floatVal; else c->value = t.intVal;
        n->value = c;
        pos++;
        return n;
    }
    if (checkType(TokType::STRING)) {
        MatchValue* n = make<MatchValue>();
        Constant* c = make<Constant>();
        c->value = cur().strVal;
        n->value = c;
        pos++;
        return n;
    }
    if (checkName("True") || checkName("False") || checkName("None")) {
        MatchSingleton* n = make<MatchSingleton>();
        n->value = cur().text;
        pos++;
        return n;
    }
    // 序列模式 [a, b] / (a, b)
    if (checkOp("[") || checkOp("(")) {
        char close = checkOp("[") ? ']' : ')';
        pos++;
        MatchSequence* n = make<MatchSequence>();
        while (true) {
            if (checkOp(std::string(1, close).c_str())) break;
            n->patterns.push_back(parsePattern());
            if (!checkOp(",")) break;
            pos++;
            if (checkOp(std::string(1, close).c_str())) break;   // 尾随逗号
        }
        expectOp(std::string(1, close).c_str());
        return n;
    }
    // 字典模式 {"k": p}
    if (checkOp("{")) {
        pos++;
        MatchMapping* n = make<MatchMapping>();
        while (!checkOp("}")) {
            if (checkType(TokType::STRING)) {
                Constant* k = make<Constant>();
                k->value = cur().strVal;
                n->keys.push_back(k);
                pos++;
            } else if (checkType(TokType::NAME)) {
                Constant* k = make<Constant>();
                k->value = cur().text;
                n->keys.push_back(k);
                pos++;
            } else {
                err("字典模式的键必须是字符串");
            }
            expectOp(":");
            n->patterns.push_back(parsePattern());
            if (!checkOp(",")) break;
            pos++;
        }
        expectOp("}");
        return n;
    }
    // 通配符 / 绑定 / 消费模式
    if (checkType(TokType::NAME)) {
        std::string name = cur().text;
        pos++;
        if (name == "_") {
            MatchAs* n = make<MatchAs>();
            n->name = "_";
            return n;
        }
        // 类模式 Name(pattern, ...)：按匹配类+位置参数处理（简化为序列解构）
        if (checkOp("(")) {
            pos++;
            MatchSequence* n = make<MatchSequence>();
            while (!checkOp(")")) {
                n->patterns.push_back(parsePattern());
                if (!checkOp(",")) break;
                pos++;
            }
            expectOp(")");
            // 记录类名绑定：包装为 MatchAs 携带类名信息
            MatchAs* wrap = make<MatchAs>();
            wrap->name = name;   // 绑定变量名 = 类名（简化）
            wrap->pattern = n;
            return wrap;
        }
        MatchAs* n = make<MatchAs>();
        n->name = name;
        return n;
    }
    // 负数字面量
    if (checkOp("-") && peek().type == TokType::NUMBER) {
        pos++;
        MatchValue* n = make<MatchValue>();
        UnaryOp* u = make<UnaryOp>();
        u->op = USub;
        Constant* c = make<Constant>();
        if (cur().isFloat) c->value = cur().floatVal; else c->value = cur().intVal;
        u->operand = c;
        n->value = u;
        pos++;
        return n;
    }
    err("无法识别的模式");
}

// ---------------------------------------------------------------- 表达式
AST* Parser::parseExprList() {
    AST* first = parseTest();
    if (!checkOp(",")) return first;
    Tuple* t = make<Tuple>();
    t->elts.push_back(first);
    while (matchOp(",")) {
        if (checkOp("=") || checkOp(")") || checkOp("]") || checkOp("}") ||
            checkOp(":") || checkType(TokType::NEWLINE) || atEnd())
            break;
        t->elts.push_back(parseTest());
    }
    return t;
}

AST* Parser::parseTest() {
    if (checkName("yield")) return parseYield();
    if (checkName("lambda")) return parseLambda();
    return parseOr();
}

AST* Parser::parseYield() {
    Yield* n = make<Yield>();
    pos++;   // yield
    if (!checkType(TokType::NEWLINE) && !checkOp(")") && !checkOp(",") &&
        !checkOp("]") && !checkOp("}") && !checkOp(":") && !checkOp(";") && !atEnd() &&
        !checkType(TokType::DEDENT)) {
        n->value = parseTest();
    }
    return n;
}

AST* Parser::parseLambda() {
    Lambda* n = make<Lambda>();
    pos++;   // lambda
    arguments* args = make<arguments>();
    if (checkOp("(")) {
        pos++;
        bool seenDefault = false;
        while (!checkOp(")")) {
            Token name = expectName("lambda 参数");
            arg* a = make<arg>();
            a->name = name.text;
            AST* def = nullptr;
            if (matchOp("=")) { def = parseTest(); seenDefault = true; }
            if (seenDefault && !def)
                err(strfmt("lambda 参数 '", name.text, "'：默认值参数后不能有无默认值参数"));
            args->args.push_back(a);
            if (def) args->defaults.push_back(def);
            if (!checkOp(",")) break;
            pos++;
        }
        expectOp(")");
    } else if (cur().type == TokType::NAME && peek().type == TokType::OP &&
               (peek().text == ":" || peek().text == "=" || peek().text == ",")) {
        // 无括号参数：lambda x: ... / lambda x, y=1: ...
        bool seenDefault = false;
        while (cur().type == TokType::NAME) {
            Token name = cur();
            pos++;
            arg* a = make<arg>();
            a->name = name.text;
            AST* def = nullptr;
            if (matchOp("=")) { def = parseTest(); seenDefault = true; }
            if (seenDefault && !def)
                err(strfmt("lambda 参数 '", name.text, "'：默认值参数后不能有无默认值参数"));
            args->args.push_back(a);
            if (def) args->defaults.push_back(def);
            if (!checkOp(",")) break;
            pos++;
        }
    }
    n->args = args;
    expectOp(":");
    n->body = parseTest();
    return n;
}

AST* Parser::parseOr() {
    AST* first = parseAnd();
    if (!checkName("or")) return first;
    BoolOp* n = make<BoolOp>();
    n->op = Or;
    n->values.push_back(first);
    while (matchName("or")) n->values.push_back(parseAnd());
    return n;
}

AST* Parser::parseAnd() {
    AST* first = parseNot();
    if (!checkName("and")) return first;
    BoolOp* n = make<BoolOp>();
    n->op = And;
    n->values.push_back(first);
    while (matchName("and")) n->values.push_back(parseNot());
    return n;
}

AST* Parser::parseNot() {
    if (checkName("not")) {
        UnaryOp* n = make<UnaryOp>();
        n->op = Not;
        pos++;
        n->operand = parseNot();
        return n;
    }
    return parseComparison();
}

AST* Parser::parseComparison() {
    if (noCmp) return parseBitOr();
    AST* left = parseBitOr();
    auto isCmpStart = [&]() -> bool {
        if (checkOp("==") || checkOp("!=") || checkOp("<") || checkOp(">") ||
            checkOp("<=") || checkOp(">="))
            return true;
        if (checkName("in") || checkName("is")) return true;
        if (checkName("not") && peek().type == TokType::NAME && peek().text == "in")
            return true;
        return false;
    };
    if (!isCmpStart()) return left;
    Compare* n = make<Compare>();
    n->left = left;
    while (isCmpStart()) {
        int64_t op;
        if (checkOp("==")) { op = Eq; pos++; }
        else if (checkOp("!=")) { op = NotEq; pos++; }
        else if (checkOp("<")) { op = Lt; pos++; }
        else if (checkOp(">")) { op = Gt; pos++; }
        else if (checkOp("<=")) { op = LtE; pos++; }
        else if (checkOp(">=")) { op = GtE; pos++; }
        else if (checkName("in")) { op = In; pos++; }
        else if (checkName("is")) { pos++; op = matchName("not") ? IsNot : Is; }
        else if (checkName("not")) {
            pos++;
            if (!checkName("in")) err("期望 'in'");
            pos++;
            op = NotIn;
        }
        else err("无效的比较运算符");
        n->ops.push_back(op);
        n->comparators.push_back(parseBitOr());
    }
    return n;
}

AST* Parser::parseBitOr() {
    AST* left = parseBitXor();
    while (checkOp("|")) {
        pos++;
        BinOp* n = make<BinOp>();
        n->left = left; n->op = BitOr; n->right = parseBitXor();
        left = n;
    }
    return left;
}
AST* Parser::parseBitXor() {
    AST* left = parseBitAnd();
    while (checkOp("^")) {
        pos++;
        BinOp* n = make<BinOp>();
        n->left = left; n->op = BitXor; n->right = parseBitAnd();
        left = n;
    }
    return left;
}
AST* Parser::parseBitAnd() {
    AST* left = parseShift();
    while (checkOp("&")) {
        pos++;
        BinOp* n = make<BinOp>();
        n->left = left; n->op = BitAnd; n->right = parseShift();
        left = n;
    }
    return left;
}
AST* Parser::parseShift() {
    AST* left = parseArith();
    while (checkOp("<<") || checkOp(">>")) {
        int64_t op = checkOp("<<") ? LShift : RShift;
        pos++;
        BinOp* n = make<BinOp>();
        n->left = left; n->op = op; n->right = parseArith();
        left = n;
    }
    return left;
}
AST* Parser::parseArith() {
    AST* left = parseTerm();
    while (checkOp("+") || checkOp("-")) {
        int64_t op = checkOp("+") ? Add : Sub;
        pos++;
        BinOp* n = make<BinOp>();
        n->left = left; n->op = op; n->right = parseTerm();
        left = n;
    }
    return left;
}
AST* Parser::parseTerm() {
    AST* left = parseFactor();
    while (checkOp("*") || checkOp("/") || checkOp("//") || checkOp("%")) {
        int64_t op;
        if (checkOp("*")) op = Mult;
        else if (checkOp("/")) op = Div;
        else if (checkOp("//")) op = FloorDiv;
        else op = Mod;
        pos++;
        BinOp* n = make<BinOp>();
        n->left = left; n->op = op; n->right = parseFactor();
        left = n;
    }
    return left;
}
AST* Parser::parseFactor() {
    if (checkOp("-")) {
        UnaryOp* n = make<UnaryOp>(); n->op = USub; pos++;
        n->operand = parseFactor(); return n;
    }
    if (checkOp("+")) {
        UnaryOp* n = make<UnaryOp>(); n->op = UAdd; pos++;
        n->operand = parseFactor(); return n;
    }
    if (checkOp("~")) {
        UnaryOp* n = make<UnaryOp>(); n->op = Invert; pos++;
        n->operand = parseFactor(); return n;
    }
    return parsePower();
}
AST* Parser::parsePower() {
    AST* base = parsePostfix();
    if (checkOp("**")) {
        pos++;
        BinOp* n = make<BinOp>();
        n->left = base; n->op = Pow; n->right = parseFactor();
        return n;
    }
    return base;
}

AST* Parser::parsePostfix() {
    AST* e = parseAtom();
    while (true) {
        if (checkOp(".")) {
            pos++;
            // 属性名允许关键字（如 re.match、obj.in）
            if (cur().type != TokType::NAME) err("期望属性名");
            Token name = cur();
            pos++;
            Attribute* n = make<Attribute>();
            n->value = e; n->attr = name.text;
            e = n;
        } else if (checkOp("(")) {
            pos++;
            Call* n = make<Call>();
            n->func = e;
            while (!checkOp(")")) {
                // *展开（必须是最后一个位置参数）
                if (checkOp("*")) {
                    pos++;
                    n->args.push_back(parseTest());
                    n->expandLast = true;
                    if (!checkOp(",")) break;
                    pos++;
                    continue;
                }
                // 关键字参数 name=value
                if (cur().type == TokType::NAME &&
                    peek().type == TokType::OP && peek().text == "=") {
                    Token name = cur();
                    pos++; pos++;
                    n->kw_names.push_back(name.text);
                    n->kw_values.push_back(parseTest());
                } else {
                    n->args.push_back(parseTest());
                }
                if (!checkOp(",")) break;
                pos++;
            }
            expectOp(")");
            e = n;
        } else if (checkOp("[")) {
            pos++;
            Subscript* n = make<Subscript>();
            n->value = e;
            // 切片或索引
            AST* lower = nullptr;
            if (!checkOp(":")) lower = parseTest();
            if (checkOp(":")) {
                Slice* sl = make<Slice>();
                sl->lower = lower;
                pos++;
                if (!checkOp(":") && !checkOp("]")) sl->upper = parseTest();
                if (checkOp(":")) {
                    pos++;
                    if (!checkOp("]")) sl->step = parseTest();
                }
                expectOp("]");
                n->index = sl;
            } else {
                if (lower && checkOp(",")) {
                    Tuple* t = make<Tuple>();
                    t->elts.push_back(lower);
                    while (matchOp(",")) {
                        if (checkOp("]")) break;
                        t->elts.push_back(parseTest());
                    }
                    n->index = t;
                } else {
                    n->index = lower;
                }
                expectOp("]");
            }
            e = n;
        } else break;
    }
    return e;
}

AST* Parser::parseSubexpr(const std::string& src, int line, int col) {
    try {
        Lexer lx(src, filename);
        auto ts = lx.tokenize();
        Parser sub(std::move(ts), filename);
        AST* e = sub.parseTest();
        if (!sub.atEnd() && !sub.checkType(TokType::NEWLINE))
            throw XError(strfmt(filename, ":", line, ":", col, ": f-string 表达式后有多余内容: ", src),
                         filename, line, col);
        auto subArena = sub.takeArena();
        for (auto& p : subArena) arena.push_back(std::move(p));
        return e;
    } catch (XError& e) {
        throw;
    }
}

AST* Parser::parseFString(const Token& tok) {
    AST* result = nullptr;
    for (const auto& seg : tok.fsegs) {
        AST* piece = nullptr;
        if (seg.isExpr) {
            AST* e = parseSubexpr(seg.text, seg.line, seg.col);
            Call* c = make<Call>();
            Name* fn = make<Name>();
            fn->id = "str";
            c->func = fn;
            c->args.push_back(e);
            piece = c;
        } else {
            Constant* cst = make<Constant>();
            cst->value = seg.text;
            piece = cst;
        }
        if (!result) { result = piece; continue; }
        BinOp* b = make<BinOp>();
        b->left = result; b->op = Add; b->right = piece;
        result = b;
    }
    if (!result) {
        Constant* c = make<Constant>();
        c->value = std::string("");
        result = c;
    }
    return result;
}

AST* Parser::parseAtom() {
    const Token& t = cur();

    // 字面量
    if (t.type == TokType::NUMBER) {
        Constant* n = make<Constant>();
        if (t.isFloat) n->value = t.floatVal; else n->value = t.intVal;
        pos++;
        return n;
    }
    if (t.type == TokType::STRING) {
        pos++;
        if (t.fstring) return parseFString(t);
        Constant* n = make<Constant>();
        n->value = t.strVal;
        return n;
    }
    // 关键字常量
    if (checkName("True") || checkName("False") || checkName("None")) {
        Constant* n = make<Constant>();
        if (t.text == "True") n->value = true;
        else if (t.text == "False") n->value = false;
        else n->value = nullptr;
        pos++;
        return n;
    }
    // 对象字面量 Object { k: v }
    if (checkName("Object") && peek().type == TokType::OP && peek().text == "{") {
        pos++; pos++;
        ObjectLit* n = make<ObjectLit>();
        while (!checkOp("}")) {
            Token name = expectName("对象字段名");
            expectOp(":");
            n->names.push_back(name.text);
            n->values.push_back(parseTest());
            if (!checkOp(",")) break;
            pos++;
        }
        expectOp("}");
        return n;
    }
    // 名称
    if (t.type == TokType::NAME) {
        Name* n = make<Name>();
        n->id = t.text;
        pos++;
        return n;
    }
    // 分组 / 元组
    if (checkOp("(")) {
        pos++;
        if (checkOp(")")) { pos++; Tuple* n = make<Tuple>(); return n; }
        AST* e = parseTest();
        if (checkOp(",")) {
            Tuple* n = make<Tuple>();
            n->elts.push_back(e);
            while (matchOp(",")) {
                if (checkOp(")")) break;
                n->elts.push_back(parseTest());
            }
            expectOp(")");
            return n;
        }
        expectOp(")");
        return e;
    }
    // 列表
    if (checkOp("[")) {
        pos++;
        List* n = make<List>();
        while (!checkOp("]")) {
            n->elts.push_back(parseTest());
            if (!checkOp(",")) break;
            pos++;
        }
        expectOp("]");
        return n;
    }
    // 字典 / 集合
    if (checkOp("{")) {
        pos++;
        if (checkOp("}")) { pos++; Dict* n = make<Dict>(); return n; }
        AST* first = parseTest();
        if (checkOp(":")) {
            Dict* n = make<Dict>();
            pos++;
            n->keys.push_back(first);
            n->values.push_back(parseTest());
            while (checkOp(",")) {
                pos++;
                if (checkOp("}")) break;
                n->keys.push_back(parseTest());
                expectOp(":");
                n->values.push_back(parseTest());
            }
            expectOp("}");
            return n;
        }
        Set* n = make<Set>();
        n->elts.push_back(first);
        while (matchOp(",")) {
            if (checkOp("}")) break;
            n->elts.push_back(parseTest());
        }
        expectOp("}");
        return n;
    }

    err(strfmt("意外的符号 '", t.text, "'"));
}

} // namespace lax
