// 解构模式树：let [a, [b, c]] = ... / let {"k": v, w} = ...
struct DestrPat
{
    int kind = 0;                                        // 0 名字 / 1 数组 / 2 字典
    std::string name;                                    // kind 0
    std::vector<DestrPat> items;                         // kind 1：按位置
    std::vector<std::pair<std::string, DestrPat>> pairs; // kind 2：key → 子模式
};

// 把解构模式里的叶子名字按顺序收出来（func f([a, b]) 展开成两个普通形参）
static void collectDestrNames(const DestrPat &p, std::vector<std::string> &out)
{
    if (p.kind == 0)
    {
        if (!p.name.empty()) out.push_back(p.name);
        return;
    }
    for (size_t i = 0; i < p.items.size(); i++) collectDestrNames(p.items[i], out);
    for (size_t i = 0; i < p.pairs.size(); i++) collectDestrNames(p.pairs[i].second, out);
}

// ---------- label / goto：块内跳转 ----------
// 每进入一个「token 块」（顶层程序、函数体、if/while/for 体、defer 块…）压一层，
// goto 从内往外找第一个有该标签的块，找到就把那个块的执行位置拨回标签处。
// 块里的标签位置记两种：回放块记 replayIdx（token 下标），顶层记源文件 pos（顶层是流式解析）。
struct GotoBlock
{
    unsigned long long id = 0;
    bool replay = true;             // true：按 token 下标跳；false：按源文件 pos 跳
    int funcDepth = 0;              // 属于第几层函数：goto 不许跨出函数
    Lexer *lex = nullptr;           // 顶层块要改它的 pos
    std::map<std::string, size_t> labels;   // 标签名 → 冒号之后第一个位置
};
thread_local std::vector<GotoBlock> g_gotoBlocks;
thread_local unsigned long long g_gotoSeq = 0;
thread_local unsigned long long g_gotoTargetBlock = 0;
thread_local size_t g_gotoTargetPos = 0;

// 扫一段回放 token，记下 `label 名字 :` 的位置（冒号后面那个 token 的下标）。
// 只认「语句起始」的 label：前一个 token 必须是换行 / 分号 / '{' / INDENT（或块首）。
static void scanBlockLabels(const std::vector<Token> &toks, std::map<std::string, size_t> &out)
{
    for (size_t i = 0; i + 2 < toks.size(); i++)
    {
        if (toks[i].type != TOK_IDENT || toks[i].strVal != "label") continue;
        if (toks[i + 1].type != TOK_IDENT) continue;
        if (toks[i + 2].type != TOK_COLON) continue;
        bool stmtStart = (i == 0);
        if (!stmtStart)
        {
            TokenType pv = toks[i - 1].type;
            stmtStart = (pv == TOK_NEWLINE || pv == TOK_SEMI || pv == TOK_LBRACE || pv == TOK_INDENT);
        }
        if (!stmtStart) continue;
        out[toks[i + 1].strVal] = i + 3;
    }
}

class Parser;

// 扩展方法表：类型名 → 方法名 → 实现它的普通函数名
// func (array<int> xs) total() -> int { ... } 注册成 array → total → "total"
std::map<std::string, std::map<std::string, std::string>> g_extMethods;

// impl 块的当前类型：非空时 parseFunc 把块里的 func 当成扩展方法注册
// （impl T { func m() ... } 等价于 func (T self) m() ...）
std::string g_implSelf;

// 顶层（流式解析）没有整块 token，只能拿词法位置来跳：从头扫一遍源码记 label 的位置再回到原处。
static void scanSourceLabels(Parser &p, std::map<std::string, size_t> &out);

class Parser {
public:
    Lexer &lex;
    Token current;

    Parser(Lexer &l) : lex(l) { prevLex = g_curLex; g_curLex = &lex; advance(); }
    ~Parser() { g_curLex = prevLex; }
    Lexer *prevLex = nullptr;
    bool stopAtBar = false;   // match 模式里：`|` 是「或」分隔符，不当位或运算

    // 注意：录制在「换掉当前 token」时做，这样录到的正好是真正被消费掉的 token，
    // 不会把最后一个前视 token（语句后紧跟的下一句开头）录进去
    void advance()
    {
        g_errLine = current.line;
        g_errCol = current.col;
        Token old = current;
        if (old.type == TOK_IDENT) { g_lastIdentLine = old.line; g_lastIdentCol = old.col; }
        g_errSrcId = old.srcId;
        current = lex.nextToken();
        if (lex.recording && old.type != TOK_EOF && old.type != TOK_ERROR)
            for (auto f : lex.recFrames) f->push_back(old);
    }

    Variant parseTernary();
    Variant parseCoalesce();
    Variant parseExpr(bool allowRange = true);
    Variant parsePrimary();   // 单元 + 下标
    Variant parseAtom();      // 最基础的单元
    Variant parsePower();
    Variant parseMul();
    Variant parseAdd();
    Variant parseShift();
    Variant parseCompare();
    Variant parseBitXor();
    Variant parseBitAnd();
    Variant parseBitOr();
    Variant parseLogicAnd();
    Variant parseLogicOr();

    bool isDictAhead();
    bool isLoopLabelAhead();
    bool parseLoopElse(std::vector<Token> &elseToks);   // while/for 后面的可选 else，录下来
    bool tryStructInit(Variant &out);                   // Point(1, 2)
    bool tryStaticCall(Variant &out);                   // Counter.make(3)：类名上的 static func
    std::string scanClassPath();                        // geo.Vec / a.b.C：贪心吃 ident(.ident)*，取最长的类名前缀
    bool peekIsIf();                                    // 看下一个 token 是不是 if（不消耗、不污染录制）
    void parseStruct(bool isClass = false);             // struct Point { ... } / class Dog : Animal { ... }
    void parseStructEx(bool isClass, bool isAbstract, bool isInterface, std::string namePrefix = "");   // abstract class / interface / 嵌套类
    void parseImplBlock();                              // impl int { func twice() ... }：给已有类型挂方法
    void parseMethodDef(StructDef &sd, bool isPrivate = false, bool isStatic = false,
                        const std::string &forcedName = "", bool alreadyAdvanced = false);  // class 里的 func
    bool trySuperCall(Variant &out);                    // super.m(...)
    Variant sliceValue(const Variant &c, Variant st, bool hasSt, Variant en, bool hasEn, Variant sp, bool hasSp, std::string &err);
    // 实参：普通表达式，或 ...xs（把数组摊成多个实参）
    void pushArg(std::vector<Variant> &args, std::vector<Variant *> *slots = nullptr);
    // 解构模式：解析一棵模式树，再按值绑定到局部变量
    bool parseDestrPat(DestrPat &p);
    void bindDestrPat(const DestrPat &p, const Variant &src);
    void bindDestrPatAt(const DestrPat &p, const Variant &src);   // 赋值侧：写到已有变量
    void recoverToEOL();                                // 出错后把这一行剩下的 token 吃掉，避免连环报错
    void parseTry();
    void parseImport();
    void parseNamespace();
    void skipTypeArgs();   // 跳过 <T> / <K, V>（泛型标注，纯文档）
    void parseRetFuncSig(std::vector<std::string> &params, std::string &retName);   // -> func(int) -> bool
    std::vector<std::string> collectTypeParams(std::map<std::string, std::vector<std::string>> *cons = nullptr);   // func f<T, U: int|float>：把名字和约束收集起来
    bool scanExplicitTypeArgs(std::vector<std::string> &out);   // f<int>(...) 的显式类型实参
    std::string eatTypeArgsSuffix();                // 类型位置上的 <int> / <str, T>：读成串并吃掉
    std::string parseTypeDesc();                    // 把当前类型写法读成字符串：T / array<T> / int
    bool funcStartsDef();                           // 当前 TOK_FUNC 是定义（func f()）还是类型声明（funcref cb）
    // func (array<int> xs) total(...) / func (Point p) len()：给已有类型挂方法
    bool extMethodAhead(std::string &typeName, std::string &selfName);
    bool callExtMethod(const std::string &tname, const std::string &meth, Variant *self,
                       std::vector<Variant> &args, Variant &out);
    std::string extDeclType;    // 前缀里写的类型（原样，如 array<int>）
    std::string extSelfName;    // 前缀里的 this 名
    bool extSelfPending = false;
    Variant parseLambda();
    Variant parseLimit();
    void parseDefFunc();
    bool tryAssign();
    bool tryMultiAssign();      // a, b = 1, 2
    bool tryDerefAssign();
    void parseStmt();
    void parseOperatorDef();   // operator+ (int a, int b) -> int { ... }：顶层运算符重载
    void parseProgram();
    void prescanFuncs();               // 先扫一遍登记所有 func 签名，支持前向引用 / 互相递归
    bool prescanned = false;

    void parseIf(bool alreadyTaken = false);
    void parseWhile();
    Variant parseTryExpr();   // try { expr } catch e { expr } 当表达式用
    void parseRepeat();   // repeat n { ... }
    void parseLoop();     // loop { ... }（靠 break 退出）
    void parseDo();
    void parseFor();    void parseSwitch();
    Variant parseSwitchExpr();
    Variant parseIfExpr();                     // if cond {a} else {b} 当表达式
    Variant parseIfExprBody(bool take);        // if 表达式的块体，值是块里最后一个表达式
    Variant doThrowVal(Variant v);
    Variant parseMatch(bool stmtMode = false);   // match x { 1: ...; default: ... } 当表达式用；stmtMode 时臂体是语句
    bool peekMatchStmt();               // 语句起始的 match 后面是不是真的跟着 '{' 体
    void parseYield();                  // yield 值
    void parseFunc(std::string namePrefix = "");
    bool tryBuiltin(Variant &out);          // len / substr / upper ... 这些内建
    Variant parseArrowFunc();               // (x) => x * 2
    bool tryCallFunc(Variant &out);         // 调用用户定义的 func
    Variant invokeFuncValue(const Variant &fv, bool &ok);   // 函数值调用：g(1)（g 是 lambda / 函数名）
    Variant invokeFuncValueArgs(const Variant &fv, std::vector<Variant> &args, bool &ok);   // 同上，实参已备好（管道 |> 用）
    Variant parsePostfix(Variant v, Variant *root = nullptr, bool safeInit = false);   // 值后面接 [i] / .method(...)
    Variant parseMethodCall(Variant *slot, Variant *root = nullptr); // 已吃掉 '.' 后面那串，按左值调用方法
    Variant *peekArgSlot();           // 当前实参若是单个变量（后面紧跟 , 或 )），返回它的槽
    bool namedAhead(std::string &pn); // 当前位置是「形参名 = 」的命名实参开头吗
    void parseSuite(bool exec);       // ':' 后面的语句块
    void parseBraceSuite(bool exec);  // '{ ... }' 语句块
    void parseBraceBody(bool exec, bool newScope = true);   // 已吃掉 '{' 之后的块体，负责吃掉 '}'
    void execTokenBlock(const std::vector<Token> &toks);   // 把录好的 token 重放执行一遍
    void execTokenBlockWith(Lexer &sub);                   // 同上，但复用外面准备好的回放 Lexer（热循环用）
    void skipSeparators();            // 吃掉 NEWLINE / ';'
    void skipNewlines();              // 只吃掉 NEWLINE（字面量跨行用）

    // 配合 lex.pos 回滚：把录制缓冲截回标记点，避免重读的 token 被记两遍
    std::vector<size_t> recSizes;
    std::vector<std::vector<size_t>> recStack;   // 嵌套的 markRecord 各占一层：内层探测不能把外层的标记冲掉
    void markRecord()
    {
        recSizes.clear();
        for (auto f : lex.recFrames) recSizes.push_back(f->size());
        recStack.push_back(recSizes);
    }
    void rollbackRecord()
    {
        if (!recStack.empty())
        {
            recSizes = recStack.back();
            recStack.pop_back();
        }
        if (lex.recFrames.size() != recSizes.size()) return;
        for (size_t i = 0; i < recSizes.size(); i++) lex.recFrames[i]->resize(recSizes[i]);
    }
};

// 顶层（流式解析）没有整块 token，只能拿词法位置来跳：从头扫一遍源码记 label 的位置再回到原处。
static void scanSourceLabels(Parser &p, std::map<std::string, size_t> &out)
{
    Lexer &lex = p.lex;
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = p.current;
    std::vector<size_t> saves;
    for (size_t i = 0; i < lex.recFrames.size(); i++) saves.push_back(lex.recFrames[i]->size());

    bool have1 = false, have2 = false;
    Token prev1, prev2;
    while (p.current.type != TOK_EOF && p.current.type != TOK_ERROR)
    {
        // 已经读到冒号：前面两个正好是 label + 名字
        if (p.current.type == TOK_COLON && have2 &&
            prev1.type == TOK_IDENT && prev2.type == TOK_IDENT && prev2.strVal == "label")
            out[prev1.strVal] = (size_t)lex.getPos();
        prev2 = prev1;
        have2 = have1;
        prev1 = p.current;
        have1 = true;
        p.advance();
    }

    for (size_t i = 0; i < lex.recFrames.size() && i < saves.size(); i++) lex.recFrames[i]->resize(saves[i]);
    lex.restore(snap);
    p.current = saveTok;
}

// 判断当前是不是「键 后面跟 :」——是就当字典字面量解析
bool Parser::isDictAhead()
{
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();   // 吃掉 '{'
    // 只要顶层出现过键值用的 ':' 就是字典字面量。三元里的 ':'（a ? b : c）不算，
    // 所以扫的时候给每个 '?' 记一笔，遇到 ':' 先拿去抵账。
    int depth = 0, ternary = 0;
    bool colon = false;
    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) depth++;
        else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
        {
            if (depth == 0) break;   // 顶层收尾（} 或 ]）就是字面量结束，别再往外扫
            depth--;
        }
        else if (depth == 0)
        {
            if (current.type == TOK_QUESTION) ternary++;
            else if (current.type == TOK_COLON)
            {
                if (ternary > 0) ternary--;
                else { colon = true; break; }
            }
        }
        advance();
    }
    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
    return colon;
}

// 匿名函数：func(x) -> int { ... }，返回一个「函数值」
Variant Parser::parseLambda()
{
    advance();   // 吃掉 func
    FuncDef fd;
    static int lamSeq = 0;
    char nm[64];
    snprintf(nm, sizeof(nm), "__lambda%d", lamSeq++);
    fd.name = nm;

    if (current.type == TOK_LPAREN)
    {
        advance();
        while (current.type != TOK_RPAREN && current.type != TOK_EOF)
        {
            TokenType t = TOK_IDENT;
            if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
                current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
                current.type == TOK_FUNC)   // func f：参数是函数值
            {
                t = current.type;
                advance();
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a param name in lambda\n");
                break;
            }
            std::string pname = current.strVal;
            advance();
            // int v = 5：默认值（token 录下来，调用时在帧里求值，能引用前面的形参）
            bool hasDef = false;
            std::vector<Token> dtoks;
            if (current.type == TOK_EQ)
            {
                advance();
                bool savedG = g_exec;
                bool savedRec = lex.recording;
                g_exec = false;
                lex.recFrames.push_back(&dtoks);
                lex.recording = true;
                parseExpr();
                lex.recording = savedRec;
                lex.recFrames.pop_back();
                g_exec = savedG;
                hasDef = true;
            }
            fd.params.push_back({t, pname});
            fd.paramTypeName.push_back("");
            fd.byRef.push_back(false);
            fd.hasDefault.push_back(hasDef);
            fd.defaults.push_back(Variant(0LL));
            fd.defaultToks.push_back(dtoks);
            fd.paramNames.push_back(pname);
            if (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; continue; }
            break;
        }
        if (current.type == TOK_RPAREN) advance();
        else perr("lambda params missing )\n");
    }

    if (current.type == TOK_ARROW)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_VOID || current.type == TOK_FUNC)
        {
            fd.retType = current.type;
            if (current.type == TOK_INT && current.strVal == "bool") fd.retTypeName = "bool";   // -> bool：返回 true/false
            advance();
            skipTypeArgs();
            if (current.type == TOK_QUESTION) { fd.retNullable = true; advance(); }   // -> int?
            if (fd.retType == TOK_FUNC && current.type == TOK_LPAREN)   // -> func(int) -> bool
            {
                fd.hasRetFuncSig = true;
                parseRetFuncSig(fd.retFuncParams, fd.retFuncRet);
            }
        }
        else perr("need a type after -> in lambda\n");
    }

    if (current.type != TOK_LBRACE)
    {
        // 表达式体：func(v) -> int v * 2 —— 录一段 return <表达式> 代替花括号体
        bool savedExec = g_exec;
        bool savedRec = lex.recording;
        g_exec = false;
        lex.recFrames.push_back(&fd.body);
        lex.recording = true;
        Token rt;
        rt.type = TOK_RETURN;
        rt.strVal = "return";
        fd.body.push_back(rt);
        parseExpr();
        Token nl;
        nl.type = TOK_NEWLINE;
        nl.strVal = "\n";
        fd.body.push_back(nl);
        lex.recFrames.pop_back();
        lex.recording = savedRec;
        g_exec = savedExec;
        if (g_exec)
        {
            auto capOne = [&](Var &x) {
                if (fd.capBox.find(x.name) != fd.capBox.end()) return;
                if (!x.box) x.box = std::make_shared<Variant>(x.val);
                fd.capBox[x.name] = x.box;
            };
            for (int f = (int)frames.size() - 1; f >= 0; f--)
                for (auto &x : frames[f]) capOne(x);
            for (auto &x : scope) capOne(x);
        }
        funcs.push_back(fd);
        return Variant::makeFunc(fd.name);
    }
    advance();

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    g_curDefers = &fd.defers; g_curStatics = &fd.statics;
    g_exec = false;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_funcDepth++;
    g_loopDepth++;
    g_switchDepth++;
    parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_exec = savedExec;

    // 闭包：把定义时看得见的局部变量搬到共享盒子里（引用捕获，内层优先；
    // 全局变量不捕获，随时读到的都是最新的）
    if (g_exec)
    {
        auto capOne = [&](Var &x) {
            if (fd.capBox.find(x.name) != fd.capBox.end()) return;
            if (!x.box) x.box = std::make_shared<Variant>(x.val);
            fd.capBox[x.name] = x.box;
        };
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f]) capOne(x);
        // 顶层循环体里声明的变量也捕获：循环每轮会给它们换新盒子，
        // 这样循环里创建的闭包各自记住当轮的值
        for (auto &x : scope) capOne(x);
    }

    funcs.push_back(fd);
    return Variant::makeFunc(fd.name);
}

// 箭头函数：(x) => x * 2 / (a, b) => { ... } / x => x + 1
Variant Parser::parseArrowFunc()
{
    FuncDef fd;
    static int arrowSeq = 0;
    char nm[64];
    snprintf(nm, sizeof(nm), "__arrow%d", arrowSeq++);
    fd.name = nm;

    // 跳过可选的参数类型注解：int x / str s / Vec v（两个标识符连写）
    auto skipTypeAnno = [&]()
    {
        if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
            current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
            current.type == TOK_PTR || current.type == TOK_VOID)
        {
            advance();
            return;
        }
        if (current.type == TOK_IDENT)
        {
            Lexer::Snap s0 = lex.snapshot();
            Token t0 = current;
            markRecord();
            advance();
            bool twoIdents = (current.type == TOK_IDENT);
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (twoIdents) advance();       // 前一个标识符是类型名
        }
    };

    if (current.type == TOK_LPAREN)
    {
        advance();
        while (current.type != TOK_RPAREN && current.type != TOK_EOF && current.type != TOK_FATARROW)
        {
            skipTypeAnno();
            // ([a, b]) => ...：参数解构，展开成几个普通形参
            if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
            {
                DestrPat dp;
                if (!parseDestrPat(dp)) break;
                std::vector<std::string> names;
                collectDestrNames(dp, names);
                for (size_t ni = 0; ni < names.size(); ni++)
                {
                    fd.params.push_back({TOK_IDENT, names[ni]});
                    fd.byRef.push_back(false);
                }
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a param name in arrow func\n");
                break;
            }
            fd.params.push_back({TOK_IDENT, current.strVal});
            fd.byRef.push_back(false);
            advance();
            if (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; continue; }
            break;
        }
        if (current.type == TOK_RPAREN) advance();
        else if (g_exec) perr("arrow params missing )\n");
    }
    else if (current.type == TOK_IDENT)
    {
        fd.params.push_back({TOK_IDENT, current.strVal});
        fd.byRef.push_back(false);
        advance();
    }
    else
    {
        perr("need a param name before =>\n");
        return Variant(0LL);
    }

    if (current.type != TOK_FATARROW)
    {
        if (g_exec) perr("need => in arrow func\n");
        return Variant(0LL);
    }
    advance();

    bool savedExec = g_exec;
    bool savedRec = lex.recording;

    if (current.type == TOK_LBRACE)
    {
        advance();
        g_exec = false;
        g_curDefers = &fd.defers; g_curStatics = &fd.statics;
        lex.recFrames.push_back(&fd.body);
        lex.recording = true;
        g_funcDepth++;
        g_loopDepth++;
        g_switchDepth++;
        parseBraceBody(false, false);
        g_switchDepth--;
        g_loopDepth--;
        g_funcDepth--;
        lex.recFrames.pop_back();
        lex.recording = savedRec;
        g_curDefers = nullptr; g_curStatics = nullptr;
        g_exec = savedExec;
    }
    else if (current.type == TOK_PRINT || current.type == TOK_INPUT)
    {
        // 语句型表达式体：print(x) / input(提示) —— 直接当 body 的一条语句
        g_exec = false;
        lex.recFrames.push_back(&fd.body);
        lex.recording = true;
        g_funcDepth++;
        g_loopDepth++;
        g_switchDepth++;
        parseStmt();
        g_switchDepth--;
        g_loopDepth--;
        g_funcDepth--;
        lex.recFrames.pop_back();
        lex.recording = savedRec;
        g_exec = savedExec;
    }
    else
    {
        // 表达式体：自动包一层 return
        std::vector<Token> exprToks;
        g_exec = false;
        lex.recFrames.push_back(&exprToks);
        lex.recording = true;
        parseExpr();
        lex.recording = savedRec;
        lex.recFrames.pop_back();
        g_exec = savedExec;
        fd.body.push_back(Token(TOK_RETURN));
        for (auto &t : exprToks) fd.body.push_back(t);
        fd.body.push_back(Token(TOK_NEWLINE));
    }

    if (g_exec)
    {
        auto capOne = [&](Var &x) {
            if (fd.capBox.find(x.name) != fd.capBox.end()) return;
            if (!x.box) x.box = std::make_shared<Variant>(x.val);
            fd.capBox[x.name] = x.box;
        };
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f]) capOne(x);
        for (auto &x : scope) capOne(x);
    }

    funcs.push_back(fd);
    return Variant::makeFunc(fd.name);
}

// 判断当前是不是「标签名 : 循环」的写法
bool Parser::isLoopLabelAhead()
{
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    bool ok = false;
    if (current.type == TOK_COLON)
    {
        advance();
        ok = (current.type == TOK_WHILE || current.type == TOK_UNTIL || current.type == TOK_FOR ||
              current.type == TOK_FOREACH || current.type == TOK_DO);
    }
    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
    return ok;
}

// 把剩下的 token 一路吃到与当前 '{' 配对的 '}' 之后（try 里出错后用）
void skipToBraceEnd(Parser &p)
{
    int depth = 1;
    while (p.current.type != TOK_EOF)
    {
        if (p.current.type == TOK_LBRACE) depth++;
        else if (p.current.type == TOK_RBRACE)
        {
            depth--;
            if (depth == 0) { p.advance(); return; }
        }
        p.advance();
    }
}

// try { ... } catch e { ... }  /  try { ... } catch (e) { ... }
// try { expr } catch [ (类型) 名字 ] { expr }：块里只写一个表达式，命中哪一边就取哪边的值
Variant Parser::parseTryExpr()
{
    bool outer = g_exec;
    advance();   // try
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after try\n");
        return Variant(0LL);
    }
    advance();

    Lexer::Snap bodySnap = lex.snapshot();
    Token bodyTok = current;
    // 同 parseTry：异常会跳过 rollback，先记一份干净的录制状态
    size_t recStackBeforeE = recStack.size();
    std::vector<size_t> recSizeSnapE;
    for (auto f : lex.recFrames) recSizeSnapE.push_back(f->size());

    size_t frameDepthBefore = frames.size();
    size_t stackDepthBefore = g_callStack.size();
    FlowState savedFlow = g_flow;
    bool savedThrow = g_throwErrors;
    bool savedExecIn = g_exec;

    Variant res(0LL);
    bool raised = false;
    Variant errVal(0LL);
    bool wasExit = false;
    int exitCode = 0;

    if (outer)
    {
        g_throwErrors = true;
        g_tryDepth++;
    }
    try
    {
        frames.push_back({});
        frameLevel.push_back(true);
        g_exec = outer;
        res = parseExpr();
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type != TOK_RBRACE) perr("need '}' after try expression\n");
        else advance();
    }
    catch (const EvalError &e)
    {
        raised = true;
        wasExit = e.fromExit;
        exitCode = e.exitCode;
        if (e.fromThrow && g_throwHasVal) errVal = g_throwVal;
        else if (e.fromExit) errVal = Variant((long long)e.exitCode);
        else errVal = Variant(e.msg);
        g_lastErrMsg = e.msg;
        g_lastErrStack = e.stack.empty() ? stackText() : e.stack;
        g_lastErrLine = e.line ? e.line : g_errLine;
        g_lastErrType = e.fromExit ? "int" : variantTypeName(errVal);
        // 出错点可能停在表达式中间：回到块开头，静默重扫到 }
        lex.restore(bodySnap);
        current = bodyTok;
        recStack.resize(recStackBeforeE);
        for (size_t i = 0; i < lex.recFrames.size() && i < recSizeSnapE.size(); i++)
            if (lex.recFrames[i]->size() > recSizeSnapE[i]) lex.recFrames[i]->resize(recSizeSnapE[i]);
        bool se2 = g_exec;
        bool sThrow = g_throwErrors;
        int sDepth = g_tryDepth;
        bool sSup = g_suppressErr;
        g_exec = false;
        g_throwErrors = false;
        g_tryDepth = 0;
        g_suppressErr = true;
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_RBRACE) { advance(); break; }
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            parseStmt();
        }
        g_suppressErr = sSup;
        g_throwErrors = sThrow;
        g_tryDepth = sDepth;
        g_exec = se2;
        g_flow = savedFlow;
    }

    if (outer)
    {
        g_tryDepth--;
        g_throwErrors = savedThrow;
    }
    while (frames.size() > frameDepthBefore)
    {
        frames.pop_back();
        frameLevel.pop_back();
    }
    if (g_callStack.size() > stackDepthBefore) g_callStack.resize(stackDepthBefore);
    g_exec = savedExecIn;
    g_flow = savedFlow;

    // ---- catch 子句 ----
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_CATCH)
    {
        perr("need catch after try expression\n");
        return res;
    }
    advance();

    std::string varName;
    if (current.type == TOK_LPAREN)
    {
        advance();
        if (isTypeLikeTok(current.type)) advance();
        if (current.type == TOK_IDENT) { varName = current.strVal; advance(); }
        while (current.type != TOK_RPAREN && current.type != TOK_EOF) advance();
        if (current.type == TOK_RPAREN) advance();
    }
    else if (current.type == TOK_IDENT)
    {
        varName = current.strVal;
        advance();
    }

    // catch e when 条件：条件为真才算接住（不接就继续往外抛）
    bool takeWhen = true;
    if (current.type == TOK_IDENT && current.strVal == "when" && !varName.empty())
    {
        advance();
        Variant cw;
        bool we = g_exec;
        if (raised && outer)
        {
            g_exec = true;
            // 条件里能读 e：先把错误值绑进一个临时作用域
            frames.push_back({});
            frameLevel.push_back(true);
            declareLocal(varName, errVal);
            cw = parseExpr();
            frames.pop_back();
            frameLevel.pop_back();
        }
        else
        {
            g_exec = false;
            cw = parseExpr();
        }
        g_exec = we;
        takeWhen = isTruthy(cw);
    }

    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after catch\n");
        return res;
    }
    advance();

    Variant catchVal(0LL);
    frames.push_back({});
    frameLevel.push_back(true);
    if (!varName.empty()) declareLocal(varName, errVal);
    g_exec = outer && raised && takeWhen;
    catchVal = parseExpr();
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_RBRACE) perr("need '}' after catch expression\n");
    else advance();
    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExecIn;

    if (!outer) return Variant(0LL);
    if (raised && !takeWhen)
    {
        // when 不成立：这条错误不归它管，原样往外抛
        EvalError ex;
        ex.fromExit = wasExit;
        ex.fromThrow = g_throwHasVal;
        ex.exitCode = exitCode;
        ex.msg = g_lastErrMsg.empty() ? toStr(errVal) : g_lastErrMsg;
        ex.stack = g_lastErrStack;
        ex.line = g_lastErrLine;
        if (wasExit) throw ExitSignal{exitCode};
        throw ex;
    }
    return raised ? catchVal : res;
}

void Parser::parseTry()
{
    bool outer = g_exec;
    advance();   // 吃掉 try

    // 关键字和后面的 { 之间允许换行：try\n{ ... } 与 try { ... } 等价
    auto skipBlockGap = [&]() {
        for (int g = 0; g < 64; g++)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_DEDENT || current.type == TOK_SEMI) advance();
            else break;
        }
    };
    skipBlockGap();

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after try\n");
        return;
    }
    advance();

    // 记下块开头：出异常时从这里重扫，保证能准确停在 try 块尾
    Lexer::Snap trySnap = lex.snapshot();
    Token tryTok = current;
    // 异常会跳过 markRecord 的 rollback，recStack / 录制缓冲会留脏；进 try 前记一份干净的
    size_t recStackBefore = recStack.size();
    std::vector<size_t> recSizeSnap;
    for (auto f : lex.recFrames) recSizeSnap.push_back(f->size());

    bool ok = true;
    bool wasExit = false;          // 这次异常是 exit 变的（catch 没接住就继续退出）
    int exitCode = 0;
    Variant errVal(0LL);
    size_t frameDepthBefore = frames.size();
    size_t stackDepthBefore = g_callStack.size();   // 异常把函数帧掀了，调用栈也要一起回滚
    FlowState savedFlow = g_flow;
    bool savedThrow = g_throwErrors;
    bool savedExecIn = g_exec;

    if (outer)
    {
        g_throwErrors = true;
        g_tryDepth++;
    }

    try
    {
        frames.push_back({});
        frameLevel.push_back(true);
        g_exec = outer;
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            g_exec = outer && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_RBRACE) advance();
    }
    catch (const EvalError &e)
    {
        ok = false;
        // throw 过来的：拿到原值（可以是 dict / 对象）；运行期错误：拿到错误文本
        if (e.fromThrow && g_throwHasVal) errVal = g_throwVal;
        else if (e.fromExit) errVal = Variant((long long)e.exitCode);
        else errVal = Variant(e.msg);
        wasExit = e.fromExit;
        exitCode = e.exitCode;
        g_lastErrMsg = e.msg;
        g_lastErrStack = e.stack.empty() ? stackText() : e.stack;
        g_lastErrLine = e.line ? e.line : g_errLine;
        g_lastErrType = e.fromExit ? "int" : variantTypeName(errVal);
        // 出错点可能停在嵌套块里：回到 try 块开头，不执行地重扫到块尾
        // 重扫期间静默：语法还是错的（比如 x = 后面空着），不该再抛一次把 catch 冲掉
        lex.restore(trySnap);
        current = tryTok;
        // 异常是跨栈帧抛上来的，中间那些 markRecord 没来得及 rollback：先清干净再截录制缓冲
        recStack.resize(recStackBefore);
        for (size_t i = 0; i < lex.recFrames.size() && i < recSizeSnap.size(); i++)
            if (lex.recFrames[i]->size() > recSizeSnap[i]) lex.recFrames[i]->resize(recSizeSnap[i]);
        bool se2 = g_exec;
        bool sThrow = g_throwErrors;
        int  sDepth = g_tryDepth;
        bool sSup = g_suppressErr;
        g_exec = false;
        g_throwErrors = false;
        g_tryDepth = 0;
        g_suppressErr = true;
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_RBRACE) { advance(); break; }
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            parseStmt();
        }
        g_suppressErr = sSup;
        g_throwErrors = sThrow;
        g_tryDepth = sDepth;
        g_exec = se2;
        g_flow = savedFlow;
    }

    if (outer)
    {
        g_tryDepth--;
        g_throwErrors = savedThrow;
    }
    while (frames.size() > frameDepthBefore)
    {
        frames.pop_back();
        frameLevel.pop_back();
    }
    if (g_callStack.size() > stackDepthBefore) g_callStack.resize(stackDepthBefore);
    g_exec = savedExecIn;

    // 块结束后允许换行再写 catch / finally：} catch e { 与 }\n catch e { 等价
    skipBlockGap();

    // ---------- catch（可以写多个，按异常类型从上往下匹配）----------
    bool hasCatch = (current.type == TOK_CATCH);
    if (!hasCatch)
    {
        if (current.type != TOK_FINALLY)
        {
            perr("need 'catch' or 'finally' after try block\n");
            return;
        }
    }

    bool caught = false;
    while (current.type == TOK_CATCH)
    {
        advance();
        std::string ev;
        std::vector<TokenType> etypes;   // 期望类型集合：catch (int|str e)
        std::vector<std::string> eclss;
        if (current.type == TOK_LPAREN)
        {
            advance();
            // catch (e) / catch (str e) / catch (MyError e) / catch (int|str e)
            for (;;)
            {
                if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_STR ||
                    current.type == TOK_CHR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                    current.type == TOK_PTR)
                {
                    etypes.push_back(current.type);
                    advance();
                }
                else if (current.type == TOK_IDENT)
                {
                    // 类型名可以是 geo.Vec / a.b.C 这种全名
                    std::string cls = scanClassPath();
                    if (!cls.empty())
                    {
                        eclss.push_back(cls);
                        if (current.type == TOK_IDENT) { ev = current.strVal; advance(); }   // catch (Point p)
                    }
                    else
                    {
                        // 两个标识符连写 = 类名 + 变量名
                        Lexer::Snap s0 = lex.snapshot();
                        Token t0 = current;
                        markRecord();
                        std::string first = current.strVal;
                        advance();
                        bool two = (current.type == TOK_IDENT);
                        lex.restore(s0);
                        current = t0;
                        rollbackRecord();
                        if (two) { eclss.push_back(first); advance(); }
                    }
                }
                if (current.type == TOK_BITOR) { advance(); continue; }   // 联合类型
                break;
            }
            if (current.type == TOK_IDENT && ev.empty()) { ev = current.strVal; advance(); }
            if (current.type == TOK_RPAREN) advance();
            else perr("catch missing )\n");
        }
        else if (current.type == TOK_IDENT)
        {
            ev = current.strVal;
            advance();
        }
        // catch e when 条件：条件为真才进这个分支（条件里能用 e）
        bool hasWhen = false;
        Variant whenVal(0LL);
        bool whereExec = g_exec;
        if (current.type == TOK_IDENT && current.strVal == "when" && !ev.empty())
        {
            hasWhen = true;
            advance();
            if (!ok && outer)
            {
                g_exec = true;
                if (!ev.empty()) setVar(ev, errVal);            // 先绑定，条件里能读 e
            }
            else g_exec = false;                                // try 成功了：只录不跑
            whenVal = parseExpr();
            g_exec = whereExec;
        }

        skipBlockGap();
        if (current.type != TOK_LBRACE)
        {
            perr("need '{' after catch\n");
            return;
        }
        advance();

        bool match = false;
        if (!ok)
        {
            if (etypes.empty() && eclss.empty()) match = true;       // catch (e)：兜底
            for (size_t q = 0; q < etypes.size() && !match; q++)
            {
                switch (etypes[q])
                {
                    case TOK_INT:   match = (errVal.tag == Variant::TAG_INT || errVal.tag == Variant::TAG_BIG); break;
                    case TOK_FLOAT: match = (errVal.tag == Variant::TAG_FLOAT); break;
                    case TOK_STR:   match = (errVal.tag == Variant::TAG_STR); break;
                    case TOK_CHR:   match = (errVal.tag == Variant::TAG_CHR); break;
                    case TOK_ARRAY: match = (errVal.tag == Variant::TAG_ARRAY); break;
                    case TOK_DICT:  match = (errVal.tag == Variant::TAG_DICT); break;
                    case TOK_PTR:   match = (errVal.tag == Variant::TAG_PTR); break;
                    default:        match = true; break;
                }
            }
            for (size_t q = 0; q < eclss.size() && !match; q++)
                match = (errVal.tag == Variant::TAG_OBJ &&
                         isA(objRef(errVal).type, eclss[q]));
        }

        bool take = (!ok && !caught && match && (!hasWhen || isTruthy(whenVal)));
        if (take)
        {
            caught = true;
            g_lastErrType = eclss.empty() ? variantTypeName(errVal) : eclss[0];
            if (outer && !ev.empty()) setVar(ev, errVal);
        }
        parseBraceBody(outer && take, true);

        if (ok) g_exec = outer;
        skipBlockGap();
    }

    // ---------- finally ----------
    if (current.type == TOK_FINALLY)
    {
        advance();
        skipBlockGap();
        if (current.type != TOK_LBRACE)
        {
            perr("need '{' after finally\n");
            return;
        }
        advance();
        bool savedExecF = g_exec;
        FlowState flowBefore = g_flow;
        if (outer) g_exec = true;       // finally 一定跑，不管上面成没成
        g_flow = FLOW_NORMAL;           // try 里的 return/break 先存着
        parseBraceBody(outer, true);
        if (g_flow == FLOW_NORMAL) g_flow = flowBefore;   // finally 自己没 return/break 就还原
        g_exec = savedExecF;
    }

    // 没有 catch 接住：finally 跑完了继续往外抛
    if (!ok && !caught && g_exec)
    {
        if (wasExit) throw ExitSignal{exitCode};   // exit 没被接住：照原样退出
        EvalError ex;
        ex.fromExit = false;
        if (g_throwHasVal)
        {
            ex.fromThrow = true;
            int ln = g_lastErrLine ? g_lastErrLine : g_errLine;
            ex.msg = "line " + std::to_string(ln) + ": thrown: " + throwText(errVal);
        }
        else ex.msg = g_lastErrMsg.empty() ? toStr(errVal) : g_lastErrMsg;
        ex.stack = g_lastErrStack;
        ex.line = g_lastErrLine;
        throw ex;
    }
}

// import "other.esc"：读进来，在当前作用域里执行
bool loadSourceFile(const std::string &path, std::string &out);
int g_importDepth = 0;
// 当前正在执行的那个脚本所在目录，import 的相对路径按它找
std::string g_scriptDir;

std::string dirOfPath(const std::string &p)
{
    size_t s = p.find_last_of("\\/");
    return (s == std::string::npos) ? std::string("") : p.substr(0, s + 1);
}

bool isAbsPath(const std::string &p)
{
    if (p.size() > 1 && p[1] == ':') return true;
    return !p.empty() && (p[0] == '/' || p[0] == '\\');
}

// -> func(int, str) -> bool：读参数类型列表和可选返回类型。进来时 current 停在 '(' 上。
// 签名只用来做返回值检查（arity + 是不是函数值），不做运行期类型强转。
void Parser::parseRetFuncSig(std::vector<std::string> &params, std::string &retName)
{
    if (current.type != TOK_LPAREN) return;
    advance();   // '('
    if (current.type != TOK_RPAREN)
    {
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_ELLIPSIS) { params.push_back("..."); advance(); }
            else if (isTypeLikeTok(current.type))
            {
                params.push_back(current.strVal);
                advance();
                skipTypeArgs();   // func(array<int>) 这种
            }
            else { perr("bad type in -> func(...)\n"); return; }
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else { perr("-> func(...) missing )\n"); return; }
    if (current.type == TOK_ARROW)
    {
        advance();
        if (isTypeLikeTok(current.type))
        {
            retName = current.strVal;
            advance();
            skipTypeArgs();
        }
        else perr("need a type after '->' in -> func(...)\n");
    }
}

// 跳过 <T> / <K, V>：泛型标注只是文档，值都是 Variant，不做类型约束
void Parser::skipTypeArgs()
{
    if (current.type != TOK_LT) return;
    int depth = 0;
    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_LT) depth++;
        else if (current.type == TOK_GT)
        {
            depth--;
            if (depth <= 0) { advance(); return; }
        }
        else if (current.type == TOK_GE)     // >= 当成 > 收尾（少见但别卡死）
        {
            depth -= 2;
            if (depth <= 0) { advance(); return; }
        }
        else if (current.type == TOK_SHR)    // array<array<int>>：`>>` 被词法当成右移
        {
            depth -= 2;
            if (depth <= 0) { advance(); return; }
        }
        advance();
    }
}

// func f<T, U>：把尖括号里的类型参数名收集出来（不收集的话 <T> 只是被跳过）
std::vector<std::string> Parser::collectTypeParams(std::map<std::string, std::vector<std::string>> *cons)
{
    std::vector<std::string> out;
    if (current.type != TOK_LT) return out;
    advance();
    int depth = 1;
    std::string cur;                 // 正在读的类型参数名
    while (current.type != TOK_EOF && depth > 0)
    {
        if (current.type == TOK_LT) depth++;
        else if (current.type == TOK_GT)
        {
            depth--;
            if (depth == 0) { advance(); break; }
        }
        else if (current.type == TOK_GE)
        {
            depth -= 2;
            if (depth <= 0) { advance(); break; }
        }
        else if (depth == 1 && current.type == TOK_IDENT && cur.empty())
        {
            cur = current.strVal;
            out.push_back(cur);
            g_typeParamNames.insert(cur);   // 记下来：方法体里 T v = ... 也算声明
            advance();
            continue;
        }
        else if (depth == 1 && current.type == TOK_COLON && !cur.empty())
        {
            // 约束：T: int|float|str —— 收集白名单，类型名可以是关键字也可以是自定义类名
            advance();
            std::vector<std::string> allow;
            while (true)
            {
                if (current.type == TOK_IDENT) allow.push_back(current.strVal);
                else if (current.type == TOK_INT) allow.push_back("int");
                else if (current.type == TOK_FLOAT) allow.push_back("float");
                else if (current.type == TOK_CHR) allow.push_back("chr");
                else if (current.type == TOK_STR) allow.push_back("str");
                else if (current.type == TOK_ARRAY) allow.push_back("array");
                else if (current.type == TOK_DICT) allow.push_back("dict");
                else break;
                advance();
                if (current.type == TOK_BITOR) { advance(); continue; }   // 多个白名单用 | 连
                break;
            }
            // T: any = 不设约束
            if (cons && !allow.empty() && !(allow.size() == 1 && allow[0] == "any")) (*cons)[cur] = allow;
            cur.clear();
            continue;
        }
        else if (depth == 1 && current.type == TOK_COMMA) cur.clear();
        advance();
    }
    return out;
}

// 把当前写着的类型读成一个描述串：int / str / T / array<T> / dict<str, T> / Point
std::string Parser::parseTypeDesc()
{
    std::string base;
    if (current.type == TOK_INT) base = "int";
    else if (current.type == TOK_FLOAT) base = "float";
    else if (current.type == TOK_CHR) base = "chr";
    else if (current.type == TOK_STR) base = "str";
    else if (current.type == TOK_ARRAY) base = "array";
    else if (current.type == TOK_DICT) base = "dict";
    else if (current.type == TOK_PTR) base = "ptr";
    else if (current.type == TOK_LET || current.type == TOK_VAR) base = "";
    else if (current.type == TOK_VOID) base = "void";
    else if (current.type == TOK_IDENT) base = current.strVal;   // 类名 / 泛型参数名
    else { base = ""; }

    if (!base.empty()) advance();
    else if (current.type != TOK_EOF) advance();

    if (current.type != TOK_LT) return base;

    std::vector<std::string> inner;
    std::string cur;
    advance();
    int depth = 1;
    while (current.type != TOK_EOF && depth > 0)
    {
        if (current.type == TOK_LT) { depth++; cur += "<"; }
        else if (current.type == TOK_GT)
        {
            depth--;
            if (depth == 0) { advance(); break; }
            cur += ">";
        }
        else if (current.type == TOK_GE)
        {
            if (depth == 2) { cur += ">"; depth = 0; advance(); break; }
            depth -= 2;
            if (depth <= 0) { advance(); break; }
            cur += ">";
        }
        else if (current.type == TOK_SHR)   // array<array<T>>：最后的 `>>` 被词法当成右移
        {
            if (depth == 2) { cur += ">"; depth = 0; advance(); break; }   // 前一个 `>` 闭合内层
            if (depth < 2) { depth = 0; advance(); break; }
            depth -= 2;
            cur += ">>";
        }
        else if (current.type == TOK_COMMA) { inner.push_back(cur); cur.clear(); }
        else if (current.type == TOK_IDENT) cur += current.strVal;
        else if (current.type == TOK_INT) cur += "int";
        else if (current.type == TOK_FLOAT) cur += "float";
        else if (current.type == TOK_CHR) cur += "chr";
        else if (current.type == TOK_STR) cur += "str";
        else if (current.type == TOK_ARRAY) cur += "array";
        else if (current.type == TOK_DICT) cur += "dict";
        advance();
    }
    if (!cur.empty()) inner.push_back(cur);

    std::string out = base + "<";
    for (size_t i = 0; i < inner.size(); i++)
    {
        if (i) out += ",";
        out += inner[i];
    }
    out += ">";
    return out;
}

void Parser::parseImport()
{

    advance();   // 吃掉 import
    std::string path;
    if (current.type == TOK_STRING || current.type == TOK_RSTRING)
    {
        path = current.strVal;
        advance();
    }
    else
    {
        // import math.esc / import lib/json.esc / import ../a.esc：允许不带引号
        std::string acc;
        while (current.type != TOK_NEWLINE && current.type != TOK_SEMI &&
               current.type != TOK_EOF && current.type != TOK_RBRACE)
        {
            if (current.type == TOK_IDENT && current.strVal == "as") break;
            if (current.type == TOK_DOT) acc += ".";
            else if (current.type == TOK_DOTDOT) acc += "..";
            else if (current.type == TOK_SLASH) acc += "/";
            else if (current.type == TOK_BACKSLASH) acc += "\\";   // Windows 习惯写法也认
            else if (current.type == TOK_COLON) acc += ":";        // import pkg:xxx 裸写法
            else if (current.type == TOK_USEROP) acc += current.strVal;   // import pkg:xxx@v1 的 @
            else if (current.type == TOK_IDENT) acc += current.strVal;
            else if (!current.strVal.empty()) acc += current.strVal;   // 关键字也当路径片段：lib/str.esc 里的 str
            else if (current.type == TOK_NUMBER)
            {
                char buf[64];
                if (current.isFloatLit) snprintf(buf, sizeof(buf), "%g", current.numberVal);
                else snprintf(buf, sizeof(buf), "%lld", (long long)(current.hasInt ? current.intVal : (long long)current.numberVal));
                acc += buf;
            }
            else break;
            advance();
        }
        path = acc;
        if (path.empty())
        {
            perr("need a file path after import\n");
            return;
        }
    }

    // import "x.esc" as ns：模块命名空间
    std::string alias;
    if (current.type == TOK_IDENT && current.strVal == "as")
    {
        advance();
        // 别名允许用类型关键字（as str / as array）：词法层已经把 "str." 当成员访问处理，
        // 所以 import "str.esc" as str 之后 str.upper(...) 能直接用
        if (current.type != TOK_IDENT && !isTypeKwToken(current.type))
        {
            perr("need a namespace name after 'as'\n");
            return;
        }
        alias = current.strVal;
        advance();
    }

    if (!g_exec)
    {
        // --check 下也要顺着 import 把模块解析一遍（只吃语法，不执行）
        if (g_checkMode && !path.empty()) runFileInCurrentScope(path);
        return;   // 没命中的分支里不执行
    }
    // 不带 as：按文件名自动挂一个命名空间，同时把成员并进当前作用域（老行为）
    // 于是 import time 之后，既可以直接 sleep()，也能写 time.sleep()
    if (!alias.empty())
    {
        importAsNamespace(path, alias);
        return;
    }
    std::string autoNs;
    if (path.compare(0, 4, "pkg:") == 0)
    {
        // import "pkg:demo" → 命名空间用 demo（去掉 pkg: 前缀、@版本、子路径）
        std::string r = path.substr(4);
        size_t sl = r.find_last_of('/');
        if (sl != std::string::npos) r = r.substr(sl + 1);   // pkg:a/sub/util.esc → 用 util
        size_t atv = r.find('@');
        if (atv != std::string::npos) r = r.substr(0, atv);  // pkg:a@v1 → a
        autoNs = moduleBaseName(r);
    }
    else autoNs = moduleBaseName(path);
    // 模块名是关键字时一般不能当命名空间；但类型关键字（str/int/array/dict...）放宽，
    // 词法层已经允许 "str." 当成员访问，所以 import lib/str.esc 之后 str.upper(...) 能用
    TokenType at = autoNs.empty() ? TOK_IDENT : checkKeyword(autoNs);
    if (autoNs.empty() || (at != TOK_IDENT && !isTypeKwToken(at))) runFileInCurrentScope(path);
    else importAsNamespace(path, autoNs, true);
}

// 找到 import 的真实路径：先按当前工作目录，再按脚本所在目录
// 库搜索路径：import "math.esc" 这种只给文件名的写法，依次搜
//   1) 当前脚本目录  2) 脚本目录/lib  3) exe 目录/lib  4) $ESC_LIB
// 解释器自身的完整路径（--pack 要复制自己）
static std::string selfExePath()
{
    char buf[4096];
#ifdef _WIN32
    unsigned long n = GetModuleFileNameA(nullptr, buf, sizeof(buf) - 1);
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)sizeof(buf) - 1;
    long n = (_NSGetExecutablePath(buf, &sz) == 0) ? (long)strlen(buf) : -1;
#else
    long n = (long)readlink("/proc/self/exe", buf, sizeof(buf) - 1);
#endif
    if (n <= 0) return std::string();
    buf[n] = 0;
    return ansiToUtf8(std::string(buf));
}

static std::string exeDirPath()
{
    char buf[4096];
#ifdef _WIN32
    unsigned long n = GetModuleFileNameA(nullptr, buf, sizeof(buf) - 1);
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)sizeof(buf) - 1;
    long n = (_NSGetExecutablePath(buf, &sz) == 0) ? (long)strlen(buf) : -1;
#else
    long n = (long)readlink("/proc/self/exe", buf, sizeof(buf) - 1);
#endif
    if (n <= 0) return std::string(".");
    buf[n] = 0;
    std::string p = ansiToUtf8(std::string(buf));   // GetModuleFileNameA 给的是 ANSI，内部统一 UTF-8
    size_t s = p.find_last_of("/\\");
    return (s == std::string::npos) ? std::string(".") : p.substr(0, s + 1);
}

// import 的搜索根目录：脚本所在目录及往上几级、exe 目录及上一级、环境变量 ESC_LIB、~/.esc/
static std::string homeDirPath();

static std::vector<std::string> importSearchRoots()
{
    std::vector<std::string> roots;
    auto pushRoot = [&roots](const std::string &d)
    {
        if (d.empty()) return;
        std::string x = d;
        if (x.back() != '/' && x.back() != '\\') x += "/";
        for (size_t i = 0; i < roots.size(); i++)
            if (roots[i] == x) return;
        roots.push_back(x);
    };
    if (!g_scriptDir.empty())
    {
        std::string d = g_scriptDir;
        for (int lv = 0; lv < 4 && !d.empty(); lv++)
        {
            pushRoot(d);
            std::string t = d;
            if (!t.empty() && (t.back() == '/' || t.back() == '\\')) t.pop_back();
            size_t s = t.find_last_of("/\\");
            if (s == std::string::npos) break;
            d = t.substr(0, s + 1);
            if (d.size() <= 3) { pushRoot(d); break; }   // 到盘根（E:/）就停
        }
    }
    std::string ed = exeDirPath();
    pushRoot(ed);
    {
        std::string up = ed;
        while (!up.empty() && (up.back() == '/' || up.back() == '\\')) up.pop_back();
        size_t s = up.find_last_of("/\\");
        if (s != std::string::npos) pushRoot(up.substr(0, s + 1));
    }
    const char *el = getenv("ESC_LIB");
    if (el && el[0]) pushRoot(ansiToUtf8(el));
    // 用户级库目录：~/.esc/lib/*.esc —— 放进去之后任何位置的脚本 import 名字就能用
    std::string hm = homeDirPath();
    if (!hm.empty()) pushRoot(hm + "/.esc/");
    return roots;
}

// 路径最后一段有没有扩展名："rand" 没有，"rand.esc" 有
static bool pathHasExt(const std::string &p)
{
    size_t s = p.find_last_of("/\\");
    std::string base = (s == std::string::npos) ? p : p.substr(s + 1);
    size_t dot = base.find_last_of('.');
    return dot != std::string::npos && dot > 0;
}

// 找到 import 的真实路径。
//   相对路径依次按「原样（当前工作目录）→ 脚本目录及往上几级 → exe 目录及上一级 → ESC_LIB」找；
//   没写扩展名自动补 .esc；
//   只给名字（不带目录）时还会去各根目录下的 lib/ 找，所以 import rand 和 import "rand.esc" 都能命中 lib/rand.esc。
// ---------------------------------------------------------------
// 包管理：esc --add <owner/repo[@tag]> / esc --pkg list|remove
//   包放在 ~/.esc/pkg/<repo>/<版本>/，版本默认 latest（仓库 HEAD）
//   脚本里 import "pkg:<repo>" 或 import "pkg:<repo>/util.esc"
//   下载解压借系统自带的 curl / tar（Win10 1803+、macOS、Linux 都有）
// ---------------------------------------------------------------
static std::string homeDirPath()
{
    const char *h = getenv("USERPROFILE");
    if (!h || !h[0]) h = getenv("HOME");
    if (!h || !h[0]) return std::string();
    std::string s = ansiToUtf8(std::string(h));
    while (!s.empty() && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

static std::string pkgRootPath()
{
    std::string h = homeDirPath();
    if (h.empty()) h = ".";
    return h + "/.esc/pkg/";
}

static bool isDirPath(const std::string &p)
{
    struct stat st;
    if (stat(ioPath(p).c_str(), &st) != 0) return false;
    return (st.st_mode & S_IFDIR) != 0;
}

static bool fileExistsP(const std::string &p)
{
    std::ifstream f(ioPath(p), std::ios::binary);
    return f.good();
}

// 逐级建目录（"C:/a/b/c" 这种），已存在不算错
static bool makeDirsRec(const std::string &dir)
{
    if (dir.empty()) return false;
    std::string norm;
    for (size_t i = 0; i < dir.size(); i++) norm += (dir[i] == '\\') ? '/' : dir[i];
    std::string cur;
    for (size_t i = 0; i < norm.size(); i++)
    {
        cur += norm[i];
        if (norm[i] != '/') continue;
        if (cur.size() <= 1) continue;
        if (cur.size() == 3 && cur[1] == ':') continue;   // "C:/" 盘根不建
        escMkdir(ioPath(cur).c_str());
    }
    if (!isDirPath(norm)) escMkdir(ioPath(norm).c_str());
    return isDirPath(norm);
}

static void listDirNames(const std::string &dir, std::vector<std::string> &files, std::vector<std::string> &dirs)
{
    DIR *d = opendir(ioPath(dir).c_str());
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != nullptr)
    {
        std::string n = ansiToUtf8(e->d_name);   // 目录项名是 ANSI/GBK，转成 UTF-8 才能拼回 ioPath 用
        if (n == "." || n == "..") continue;
        if (isDirPath(dir + "/" + n)) dirs.push_back(n);
        else files.push_back(n);
    }
    closedir(d);
    std::sort(files.begin(), files.end());
    std::sort(dirs.begin(), dirs.end());
}

static bool removeDirRec(const std::string &dir)
{
    if (dir.empty()) return false;
    if (!isDirPath(dir)) { std::remove(ioPath(dir).c_str()); return true; }
    std::vector<std::string> fs, ds;
    listDirNames(dir, fs, ds);
    for (size_t i = 0; i < fs.size(); i++) std::remove(ioPath(dir + "/" + fs[i]).c_str());
    for (size_t i = 0; i < ds.size(); i++) removeDirRec(dir + "/" + ds[i]);
    escRmdir(ioPath(dir).c_str());
    return true;
}

static bool copyDirRec(const std::string &from, const std::string &to)
{
    if (!makeDirsRec(to)) return false;
    std::vector<std::string> fs, ds;
    listDirNames(from, fs, ds);
    for (size_t i = 0; i < fs.size(); i++)
    {
        std::ifstream in(ioPath(from + "/" + fs[i]), std::ios::binary);
        std::ofstream out(ioPath(to + "/" + fs[i]), std::ios::binary);
        if (!in.is_open() || !out.is_open()) return false;
        out << in.rdbuf();
    }
    for (size_t i = 0; i < ds.size(); i++)
        if (!copyDirRec(from + "/" + ds[i], to + "/" + ds[i])) return false;
    return true;
}

static bool pkgTokenOk(const std::string &s)
{
    if (s.empty() || s.size() > 100) return false;
    for (size_t i = 0; i < s.size(); i++)
    {
        char c = s[i];
        if (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-') continue;
        return false;
    }
    return true;
}

// 版本范围里允许的字符（^1.2 / ~1.2.3 / ">=1.0 <2.0" / 1.x）
static bool pkgRangeOk(const std::string &s)
{
    if (s.empty() || s.size() > 60) return false;
    for (size_t i = 0; i < s.size(); i++)
    {
        char c = s[i];
        if (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' ||
            c == '^' || c == '~' || c == '>' || c == '<' || c == '=' || c == '*' || c == ' ')
            continue;
        return false;
    }
    return true;
}

// ---- 语义化版本：解析 / 比较 / 约束匹配 ----
static bool svParse(const std::string &in, int v[3], std::string &pre)
{
    std::string s = in;
    while (!s.empty() && (s[0] == ' ' || s[0] == '\t')) s.erase(s.begin());
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s = s.substr(1);
    v[0] = v[1] = v[2] = 0;
    pre.clear();
    size_t i = 0;
    int part = 0;
    bool any = false;
    while (i < s.size() && part < 3)
    {
        if (isdigit((unsigned char)s[i])) { v[part] = v[part] * 10 + (s[i] - '0'); any = true; i++; }
        else if (s[i] == '.') { part++; i++; }
        else break;
    }
    if (!any) return false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) pre = s.substr(i);
    return true;
}

static int svCmp(const std::string &a, const std::string &b)
{
    int va[3], vb[3];
    std::string pa, pb;
    if (!svParse(a, va, pa) || !svParse(b, vb, pb)) return a.compare(b) < 0 ? -1 : (a == b ? 0 : 1);
    for (int i = 0; i < 3; i++)
        if (va[i] != vb[i]) return va[i] < vb[i] ? -1 : 1;
    bool ea = pa.empty(), eb = pb.empty();
    if (ea != eb) return eb ? 1 : -1;   // 正式版 > 预发布版
    if (pa == pb) return 0;
    return pa < pb ? -1 : 1;
}

// 单个条件：^1.2.3 / ~1.2.3 / >=1.0 / <2.0 / =1.2.3 / 1.2.3 / 1.x / *
static bool svOne(const std::string &ver, const std::string &condIn)
{
    std::string c = condIn;
    while (!c.empty() && c[0] == ' ') c.erase(c.begin());
    while (!c.empty() && c.back() == ' ') c.pop_back();
    if (c.empty() || c == "*" || c == "latest" || c == "x") return true;
    if (!c.empty() && (c[0] == 'v' || c[0] == 'V')) c = c.substr(1);
    int cv[3];
    std::string cp;
    if (c[0] == '^' || c[0] == '~')
    {
        char op = c[0];
        std::string base = c.substr(1);
        if (!svParse(base, cv, cp)) return false;
        int vv[3];
        std::string vp;
        if (!svParse(ver, vv, vp)) return false;
        if (svCmp(ver, base) < 0) return false;
        if (op == '~') return vv[0] == cv[0] && vv[1] == cv[1];
        if (cv[0] > 0) return vv[0] == cv[0];
        if (cv[1] > 0) return vv[0] == 0 && vv[1] == cv[1];
        return vv[0] == 0 && vv[1] == 0 && vv[2] == cv[2];
    }
    if (c.compare(0, 2, ">=") == 0) return svCmp(ver, c.substr(2)) >= 0;
    if (c.compare(0, 2, "<=") == 0) return svCmp(ver, c.substr(2)) <= 0;
    if (c[0] == '>') return svCmp(ver, c.substr(1)) > 0;
    if (c[0] == '<') return svCmp(ver, c.substr(1)) < 0;
    if (c[0] == '=') return svCmp(ver, c.substr(1)) == 0;
    return svCmp(ver, c) == 0;
}

// 空格分隔的多个条件取交集（">=1.0 <2.0"）
static bool svSatisfies(const std::string &ver, const std::string &range)
{
    std::string cur;
    for (size_t i = 0; i <= range.size(); i++)
    {
        if (i == range.size() || range[i] == ' ')
        {
            if (!cur.empty() && !svOne(ver, cur)) return false;
            cur.clear();
        }
        else cur += range[i];
    }
    return true;
}

// 从 GitHub tags 里挑满足 range 的最高版本（查不到返回空）
static std::string pkgPickVersion(const std::string &owner, const std::string &repo, const std::string &range)
{
    std::string root = pkgRootPath();
    if (!makeDirsRec(root)) return std::string();
    std::string tmp = root + ".tags-" + repo + ".json";
    std::string url = "https://api.github.com/repos/" + owner + "/" + repo + "/tags?per_page=100";
    std::string cmd = "curl -L -s -S -f --retry 2 --retry-delay 1 --connect-timeout 15 -H \"User-Agent: esc-pkg\" -o \"" +
                      ioPath(tmp) + "\" \"" + url + "\"";
    int rc = system(cmd.c_str());
    std::string txt;
    {
        std::ifstream f(ioPath(tmp).c_str(), std::ios::binary);
        if (f) txt.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    ::remove(ioPath(tmp).c_str());
    if (rc != 0 || txt.empty()) return std::string();
    std::string best;
    size_t p = 0;
    while ((p = txt.find("\"name\"", p)) != std::string::npos)
    {
        size_t colon = txt.find(':', p);
        if (colon == std::string::npos) break;
        size_t q = txt.find('"', colon + 1);
        if (q == std::string::npos) break;
        size_t e = txt.find('"', q + 1);
        if (e == std::string::npos) break;
        std::string nm = txt.substr(q + 1, e - q - 1);
        p = e + 1;
        if (nm.empty()) continue;
        if (!svSatisfies(nm, range)) continue;
        if (best.empty() || svCmp(nm, best) > 0) best = nm;
    }
    return best;
}

struct PkgSpecT
{
    std::string owner, repo, ver;
};

// 认这些写法：owner/repo、owner/repo@v1.2、https://github.com/owner/repo[.git]
static bool parsePkgSpec(const std::string &in, PkgSpecT &out)
{
    std::string s = in;
    if (s.rfind("https://github.com/", 0) == 0) s = s.substr(19);
    else if (s.rfind("http://github.com/", 0) == 0) s = s.substr(18);
    while (!s.empty() && (s.back() == '/' || s.back() == ' ')) s.pop_back();
    out.ver = "latest";
    size_t at = s.find('@');
    if (at != std::string::npos) { out.ver = s.substr(at + 1); s = s.substr(0, at); }
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".git") == 0) s = s.substr(0, s.size() - 4);
    size_t sl = s.find('/');
    if (sl == std::string::npos) return false;
    out.owner = s.substr(0, sl);
    out.repo = s.substr(sl + 1);
    if (out.repo.find('/') != std::string::npos) return false;
    return pkgTokenOk(out.owner) && pkgTokenOk(out.repo) && pkgRangeOk(out.ver);
}

// import "pkg:xxx" 的真身：在 ~/.esc/pkg/<repo>/<ver>/ 里按 根目录 / lib/ / src/ 找
bool resolvePkgImport(const std::string &restIn, std::string &src, std::string &real)
{
    std::string rest = restIn;
    while (!rest.empty() && (rest[0] == ' ' || rest[0] == '\t')) rest.erase(rest.begin());
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == ';')) rest.pop_back();
    if (rest.empty()) return false;

    std::string name = rest, sub;
    size_t sl = rest.find('/');
    if (sl != std::string::npos) { name = rest.substr(0, sl); sub = rest.substr(sl + 1); }
    std::string ver;
    size_t at = name.find('@');
    if (at != std::string::npos) { ver = name.substr(at + 1); name = name.substr(0, at); }
    if (name.empty()) return false;

    std::string base = pkgRootPath() + name + "/";
    std::vector<std::string> vers;
    if (!ver.empty()) vers.push_back(ver);
    else
    {
        std::vector<std::string> fs;
        listDirNames(base, fs, vers);
        for (size_t i = 0; i < vers.size(); i++)       // 没写版本时 latest 优先
            if (vers[i] == "latest")
            {
                std::string v = vers[i];
                vers.erase(vers.begin() + i);
                vers.insert(vers.begin(), v);
                break;
            }
    }

    std::vector<std::string> cands;
    for (size_t i = 0; i < vers.size(); i++)
    {
        std::string r = base + vers[i] + "/";
        std::string rel = sub.empty() ? (name + ".esc") : sub;
        bool hasExt = pathHasExt(rel);
        cands.push_back(r + rel);
        if (!hasExt) cands.push_back(r + rel + ".esc");
        cands.push_back(r + "lib/" + rel);
        if (!hasExt) cands.push_back(r + "lib/" + rel + ".esc");
        if (sub.empty())
        {
            cands.push_back(r + "src/" + name + ".esc");
            cands.push_back(r + "lib.esc");
            cands.push_back(r + "main.esc");
        }
    }
    // 包没装 / --build 出来的 exe：按文件名碰一下磁盘同名文件与内嵌库表
    cands.push_back(name + ".esc");
    cands.push_back("lib/" + name + ".esc");

    for (size_t i = 0; i < cands.size(); i++)
        if (loadSourceFile(cands[i], src)) { real = cands[i]; return true; }
    return false;
}

// 版本目录名：upgrade 中途留下的 xxx.old 不算一个版本
static bool pkgVerNameOk(const std::string &v)
{
    return !(v.size() > 4 && v.compare(v.size() - 4, 4, ".old") == 0);
}

// 读 .pkgmeta 里的一个字段（没有就返回空）
static std::string pkgMetaField(const std::string &pkgDir, const std::string &key)
{
    std::ifstream f(ioPath(pkgDir + "/.pkgmeta").c_str(), std::ios::binary);
    if (!f) return std::string();
    std::string line, want = key + "=";
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, want.size(), want) == 0) return line.substr(want.size());
    }
    return std::string();
}

// 远端 HEAD 提交 sha：判断 latest 包有没有更新（查不到返回空，不当作错误）
static std::string githubHeadSha(const std::string &owner, const std::string &repo)
{
    std::string root = pkgRootPath();
    if (!makeDirsRec(root)) return std::string();
    std::string tmp = root + ".sha-" + repo + ".json";
    std::string url = "https://api.github.com/repos/" + owner + "/" + repo + "/commits/HEAD";
    std::string cmd = "curl -L -s -S -f --retry 2 --retry-delay 1 --connect-timeout 15 -o \"" +
                      ioPath(tmp) + "\" \"" + url + "\"";
    int rc = system(cmd.c_str());
    std::string txt;
    {
        std::ifstream f(ioPath(tmp).c_str(), std::ios::binary);
        if (f) txt.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    ::remove(ioPath(tmp).c_str());
    if (rc != 0) return std::string();
    size_t p = txt.find("\"sha\"");
    if (p == std::string::npos) return std::string();
    p = txt.find('"', p + 5);
    if (p == std::string::npos) return std::string();
    size_t q = txt.find('"', p + 1);
    if (q == std::string::npos || q <= p + 1) return std::string();
    std::string sha = txt.substr(p + 1, q - p - 1);
    return sha.size() >= 7 ? sha : std::string();
}

// force=true：目录已存在也覆盖（先解到临时目录，成功了再把旧的换下来）
static int pkgInstallImpl(const std::string &specIn, bool force)
{
    PkgSpecT sp;
    if (!parsePkgSpec(specIn, sp))
    {
        printf("包名写成 owner/repo（可加 @tag），例如： esc --add janasky/EasyScript-lib@v1\n");
        return 2;
    }
    std::string root = pkgRootPath();
    // 版本约束：^1.2 / ~1.2.3 / ">=1.0 <2.0" / 1.x  ->  去 GitHub tags 里挑最高的
    if (sp.ver != "latest" && (std::string("^~<>=*x").find(sp.ver[0]) != std::string::npos ||
                               sp.ver.find(' ') != std::string::npos ||
                               sp.ver.find(".x") != std::string::npos))
    {
        std::string picked = pkgPickVersion(sp.owner, sp.repo, sp.ver);
        if (picked.empty())
        {
            printf("在 %s/%s 的 tag 里没找到满足 %s 的版本\n", sp.owner.c_str(), sp.repo.c_str(), sp.ver.c_str());
            printf("  （只列最近 100 个 tag；网络不通时也会走到这里）\n");
            return 1;
        }
        printf("版本约束 %s -> %s\n", sp.ver.c_str(), picked.c_str());
        sp.ver = picked;
    }
    std::string dst = root + sp.repo + "/" + sp.ver;
    if (isDirPath(dst) && !force)
    {
        printf("已经装过：%s\n", dst.c_str());
        printf("要重装先删掉： esc --pkg remove %s@%s\n", sp.repo.c_str(), sp.ver.c_str());
        printf("要升到最新： esc --pkg upgrade %s\n", sp.repo.c_str());
        return 1;
    }
    if (!makeDirsRec(root)) { printf("建不了包目录：%s\n", root.c_str()); return 2; }

    std::string tmp = root + ".tmp-" + sp.repo + "-" + sp.ver;
    removeDirRec(tmp);
    if (!makeDirsRec(tmp)) { printf("建不了临时目录：%s\n", tmp.c_str()); return 2; }

    std::string url = "https://codeload.github.com/" + sp.owner + "/" + sp.repo + "/zip/" +
                      (sp.ver == "latest" ? std::string("HEAD") : ("refs/tags/" + sp.ver));
    std::string zip = tmp + "/pkg.zip";
    printf("下载 %s\n", url.c_str());
    std::string cmd = "curl -L -s -S -f --retry 3 --retry-delay 2 --connect-timeout 20 -o \"" +
                      ioPath(zip) + "\" \"" + url + "\"";
    int rc = system(cmd.c_str());
    if (rc != 0 || !fileExistsP(zip))
    {
        printf("下载失败：%s\n", url.c_str());
        printf("  包名/标签是否写对？GitHub 直连不稳时多试两遍\n");
        removeDirRec(tmp);
        return 1;
    }
    printf("解压…\n");
    cmd = "tar -xf \"" + ioPath(zip) + "\" -C \"" + ioPath(tmp) + "\"";
    rc = system(cmd.c_str());
    std::vector<std::string> fs, subs;
    listDirNames(tmp, fs, subs);
    if (rc != 0 || subs.size() != 1)
    {
        printf("解压失败（系统里要有 tar：Win10 1803+ / macOS / Linux 自带）\n");
        removeDirRec(tmp);
        return 1;
    }

    std::string srcDir = tmp + "/" + subs[0];
    makeDirsRec(root + sp.repo + "/");
    std::string oldDir = dst + ".old";
    if (isDirPath(dst))
    {
        removeDirRec(oldDir);
        if (std::rename(ioPath(dst).c_str(), ioPath(oldDir).c_str()) != 0)
        {
            printf("旧版本挪不开：%s\n", dst.c_str());
            removeDirRec(tmp);
            return 1;
        }
    }
    bool ok = (std::rename(ioPath(srcDir).c_str(), ioPath(dst).c_str()) == 0);
    if (!ok) ok = copyDirRec(srcDir, dst);
    if (!ok)
    {
        printf("放到 %s 失败\n", dst.c_str());
        if (isDirPath(oldDir)) std::rename(ioPath(oldDir).c_str(), ioPath(dst).c_str());   // 旧的装回去
        removeDirRec(tmp);
        return 1;
    }
    removeDirRec(oldDir);
    std::string sha = (sp.ver == "latest") ? githubHeadSha(sp.owner, sp.repo) : std::string();
    saveTextFile(dst + "/.pkgmeta",
                 "owner=" + sp.owner + "\nrepo=" + sp.repo + "\nver=" + sp.ver + "\nsha=" + sha +
                     "\nurl=" + url + "\n",
                 false);
    removeDirRec(tmp);
    printf("装好了：%s\n", dst.c_str());
    printf("脚本里这样用： import \"pkg:%s\"\n", sp.repo.c_str());
    return 0;
}

static int pkgInstall(const std::string &specIn) { return pkgInstallImpl(specIn, false); }

// --pkg outdated：逐包对比本地记下的 sha 与远端 HEAD
static int pkgOutdatedCmd()
{
    std::string root = pkgRootPath();
    std::vector<std::string> fs, repos;
    listDirNames(root, fs, repos);
    int checked = 0, stale = 0, fixed = 0, failed = 0;
    std::vector<std::string> upgradeList;
    for (size_t i = 0; i < repos.size(); i++)
    {
        if (repos[i].compare(0, 5, ".tmp-") == 0) continue;
        std::vector<std::string> vf, vers;
        listDirNames(root + repos[i] + "/", vf, vers);
        for (size_t k = 0; k < vers.size(); k++)
        {
            if (!pkgVerNameOk(vers[k])) continue;
            std::string dir = root + repos[i] + "/" + vers[k];
            std::string owner = pkgMetaField(dir, "owner"), repo = pkgMetaField(dir, "repo");
            std::string ver = pkgMetaField(dir, "ver"), local = pkgMetaField(dir, "sha");
            if (owner.empty() || repo.empty()) { owner = "?"; repo = repos[i]; }
            if (ver != "latest")
            {
                fixed++;
                continue;
            }
            checked++;
            std::string remote = githubHeadSha(owner, repo);
            std::string l7 = local.empty() ? std::string("(没记 sha)") : local.substr(0, 7);
            if (remote.empty())
            {
                failed++;
                printf("  %-24s %s  查不到远端（网络或 API 限速）\n", repos[i].c_str(), l7.c_str());
                continue;
            }
            if (local.empty() || remote != local)
            {
                stale++;
                upgradeList.push_back(repo);
                printf("  %-24s %s -> %s  可升级\n", repos[i].c_str(), l7.c_str(), remote.substr(0, 7).c_str());
            }
            else printf("  %-24s %s  已是最新\n", repos[i].c_str(), l7.c_str());
        }
    }
    if (checked == 0 && fixed == 0)
    {
        printf("还没装任何包（目录：%s）\n", root.c_str());
        printf("装一个： esc --add owner/repo[@tag]\n");
        return 0;
    }
    printf("\n检查 %d 个 latest 包：%d 个可升级", checked, stale);
    if (fixed) printf("，%d 个固定版本跳过", fixed);
    if (failed) printf("，%d 个查询失败", failed);
    printf("\n");
    if (stale) printf("升级： esc --pkg upgrade（或 esc --pkg upgrade <名字>）\n");
    return 0;
}

// --pkg upgrade [名字]：把 latest 包重装成远端 HEAD（固定版本的不动）
static int pkgUpgradeCmd(const std::string &only)
{
    std::string root = pkgRootPath();
    std::vector<std::string> fs, repos;
    listDirNames(root, fs, repos);
    std::string want = only;
    size_t sl = want.find('/');
    if (sl != std::string::npos) want = want.substr(sl + 1);
    int done = 0, skipped = 0, fail = 0, matched = 0;
    for (size_t i = 0; i < repos.size(); i++)
    {
        if (repos[i].compare(0, 5, ".tmp-") == 0) continue;
        if (!want.empty() && repos[i] != want) continue;
        matched++;
        std::vector<std::string> vf, vers;
        listDirNames(root + repos[i] + "/", vf, vers);
        for (size_t k = 0; k < vers.size(); k++)
        {
            if (!pkgVerNameOk(vers[k])) continue;
            std::string dir = root + repos[i] + "/" + vers[k];
            std::string owner = pkgMetaField(dir, "owner"), repo = pkgMetaField(dir, "repo");
            std::string ver = pkgMetaField(dir, "ver");
            if (ver != "latest") { skipped++; continue; }
            if (owner.empty()) owner = "?";
            if (repo.empty()) repo = repos[i];
            printf("== %s@latest ==\n", repos[i].c_str());
            if (pkgInstallImpl(owner + "/" + repo + "@latest", true) == 0) done++;
            else fail++;
        }
    }
    if (matched == 0)
    {
        printf("没装过这个包：%s\n", only.c_str());
        return 1;
    }
    printf("\n升级完成：%d 个已更新", done);
    if (skipped) printf("，%d 个固定版本跳过", skipped);
    if (fail) printf("，%d 个失败", fail);
    printf("\n");
    return fail ? 1 : 0;
}

static int pkgListCmd()
{
    std::string root = pkgRootPath();
    std::vector<std::string> fs, repos;
    listDirNames(root, fs, repos);
    if (repos.empty())
    {
        printf("还没有装任何包（目录：%s）\n", root.c_str());
        printf("装一个： esc --add owner/repo[@tag]\n");
        return 0;
    }
    int shown = 0;
    for (size_t i = 0; i < repos.size(); i++)
    {
        if (repos[i].compare(0, 5, ".tmp-") == 0) continue;
        std::vector<std::string> vf, vers;
        listDirNames(root + repos[i] + "/", vf, vers);
        for (size_t k = 0; k < vers.size(); k++)
        {
            if (!pkgVerNameOk(vers[k])) continue;
            std::vector<std::string> ef, ed;
            listDirNames(root + repos[i] + "/" + vers[k] + "/", ef, ed);
            std::string sha = pkgMetaField(root + repos[i] + "/" + vers[k], "sha");
            printf("  %-26s %-12s  %d 个文件  %s\n", repos[i].c_str(), vers[k].c_str(), (int)ef.size(),
                   sha.empty() ? "-" : sha.substr(0, 7).c_str());
            shown++;
        }
    }
    printf("\n共 %d 个已装包（%s）\n", shown, root.c_str());
    printf("用法： import \"pkg:<名字>\"   卸载： esc --pkg remove <名字>[@版本]\n");
    printf("     看有没有新版： esc --pkg outdated   升级： esc --pkg upgrade\n");
    return 0;
}

static int pkgRemoveCmd(const std::string &specIn)
{
    std::string name = specIn, ver;
    size_t at = name.find('@');
    if (at != std::string::npos) { ver = name.substr(at + 1); name = name.substr(0, at); }
    size_t sl = name.find('/');
    if (sl != std::string::npos) name = name.substr(sl + 1);
    if (!pkgTokenOk(name)) { printf("包名不合法：%s\n", name.c_str()); return 2; }
    std::string root = pkgRootPath();
    std::vector<std::string> targets;
    if (!ver.empty()) targets.push_back(ver);
    else { std::vector<std::string> fs, vers; listDirNames(root + name + "/", fs, vers); targets = vers; }
    if (targets.empty()) { printf("没装过这个包：%s\n", name.c_str()); return 1; }
    for (size_t i = 0; i < targets.size(); i++)
    {
        std::string d = root + name + "/" + targets[i];
        if (!isDirPath(d)) { printf("没装过：%s@%s\n", name.c_str(), targets[i].c_str()); continue; }
        removeDirRec(d);
        removeDirRec(d + ".old");   // upgrade 中途留下的旧目录一起清
        printf("已删除 %s@%s\n", name.c_str(), targets[i].c_str());
    }
    std::vector<std::string> fs2, vers2;
    listDirNames(root + name + "/", fs2, vers2);
    if (vers2.empty()) removeDirRec(root + name + "/");
    return 0;
}

// ---------------------------------------------------------
// 包索引：esc --pkg update（强制刷新） / esc --pkg search <关键词>
// 索引是一份纯文本清单（每行「仓库 \t 描述 \t 标签」，# 开头是注释），
// 托管在 GitHub Pages 上，用系统 curl 拉下来缓存在 ~/.esc/pkg/index.txt。
// 故意不解析 JSON：清单是人手写的，纯文本既能直接编辑，也能一行行 grep。
// 清单地址可用环境变量 ESC_PKG_INDEX 覆盖（内网/镜像/自建索引）。
// ---------------------------------------------------------
static std::string pkgIndexUrl()
{
    const char *e = getenv("ESC_PKG_INDEX");
    if (e && e[0]) return std::string(e);
    return std::string("https://janasky.github.io/EasyScript/pkg-index.txt");
}

static std::string pkgIndexCachePath() { return pkgRootPath() + "index.txt"; }

static bool fetchPkgIndex(bool force)
{
    std::string cache = pkgIndexCachePath();
    if (!force && fileExistsP(cache)) return true;
    makeDirsRec(pkgRootPath());
    std::string tmp = cache + ".part";
    std::string url = pkgIndexUrl();
    std::string cmd = "curl -L -s -S -f --retry 2 --connect-timeout 15 -o \"" + ioPath(tmp) + "\" \"" + url + "\"";
    int rc = system(cmd.c_str());
    if (rc != 0 || !fileExistsP(tmp))
    {
        ::remove(ioPath(tmp).c_str());
        printf("拉索引失败（%s）\n", url.c_str());
        if (fileExistsP(cache)) printf("先用本地缓存继续：%s\n", cache.c_str());
        return fileExistsP(cache);
    }
    ::rename(ioPath(tmp).c_str(), ioPath(cache).c_str());
    printf("索引已更新：%s\n", cache.c_str());
    return true;
}

static std::string lowerAscii(std::string s)
{
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
    return s;
}

static int pkgSearchCmd(const std::string &kwIn)
{
    if (!fetchPkgIndex(false)) return 1;
    std::ifstream f(ioPath(pkgIndexCachePath()).c_str());
    if (!f)
    {
        printf("读不到索引：%s\n", pkgIndexCachePath().c_str());
        return 1;
    }
    std::string kw = lowerAscii(kwIn);
    int hit = 0, total = 0;
    std::string line;
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> col;
        std::string cur;
        for (size_t i = 0; i <= line.size(); i++)
        {
            if (i == line.size() || line[i] == '\t') { col.push_back(cur); cur.clear(); }
            else cur += line[i];
        }
        while (!col.empty() && col.back().empty()) col.pop_back();
        if (col.empty() || col[0].empty()) continue;
        total++;
        if (!kw.empty())
        {
            bool match = false;
            for (size_t c = 0; c < col.size() && !match; c++)
                if (lowerAscii(col[c]).find(kw) != std::string::npos) match = true;
            if (!match) continue;
        }
        hit++;
        printf("  %-30s %s\n", col[0].c_str(), col.size() > 1 ? col[1].c_str() : "");
        if (col.size() > 2 && !col[2].empty()) printf("  %-30s [%s]\n", "", col[2].c_str());
    }
    if (hit == 0)
    {
        if (kw.empty()) printf("索引是空的（%s）\n", pkgIndexCachePath().c_str());
        else printf("索引里没有匹配「%s」的包（共 %d 条）\n", kwIn.c_str(), total);
        return 0;
    }
    printf("\n共 %d 个匹配%s（索引 %d 条，缓存 %s）\n", hit, kw.empty() ? "" : "，以下都能直接装",
           total, pkgIndexCachePath().c_str());
    printf("安装： esc --add <仓库名>[@tag]\n");
    return 0;
}

static int pkgCommand(const std::string &action, const std::string &arg)
{
    if (action == "list" || action == "ls") return pkgListCmd();
    if (action == "remove" || action == "rm" || action == "del")
    {
        if (arg.empty()) { printf("用法： esc --pkg remove <包名>[@版本]\n"); return 2; }
        return pkgRemoveCmd(arg);
    }
    if (action == "search" || action == "find") return pkgSearchCmd(arg);
    if (action == "outdated" || action == "old" || action == "check") return pkgOutdatedCmd();
    if (action == "upgrade" || action == "up" || action == "update-all") return pkgUpgradeCmd(arg);
    if (action == "update" || action == "refresh")
    {
        if (!fetchPkgIndex(true)) return 1;
        return 0;
    }
    printf("--pkg 认这些：list / search <kw> / outdated / upgrade [名字] / update / remove <包名>[@版本]\n");
    return 2;
}
bool resolveImportPath(const std::string &pathIn, std::string &src, std::string &real)
{
    // 脚本里写 lib\time.esc 也行：POSIX 只认正斜杠，先把反斜杠换掉再找
    std::string path = pathIn;
    for (size_t i = 0; i < path.size(); i++)
        if (path[i] == '\\') path[i] = '/';

    real = path;
    if (path.empty()) return false;

    // import "pkg:xxx"：从 ~/.esc/pkg/ 里找（esc --add 装进来的包）
    if (path.compare(0, 4, "pkg:") == 0)
        return resolvePkgImport(path.substr(4), src, real);

    bool hasExt = pathHasExt(path);
    bool hasSep = path.find('/') != std::string::npos || path.find('\\') != std::string::npos;

    std::vector<std::string> cands;
    auto addCand = [&cands](const std::string &c)
    {
        if (c.empty()) return;
        for (size_t i = 0; i < cands.size(); i++)
            if (cands[i] == c) return;
        cands.push_back(c);
    };
    auto addFor = [&](const std::string &root)
    {
        addCand(root + path);
        if (!hasExt) addCand(root + path + ".esc");
        if (!hasSep)
        {
            addCand(root + "lib/" + path);
            if (!hasExt) addCand(root + "lib/" + path + ".esc");
        }
    };

    addFor("");                                  // 相对当前工作目录，保持老行为
    std::vector<std::string> roots = importSearchRoots();
    for (size_t i = 0; i < roots.size(); i++) addFor(roots[i]);

    for (size_t i = 0; i < cands.size(); i++)
        if (loadSourceFile(cands[i], src)) { real = cands[i]; return true; }
    return false;
}

// 把相对路径折成绝对路径，用来做 import 去重的 key
std::string canonicalPath(const std::string &p)
{
    char buf[4096];
#ifdef _WIN32
    if (_fullpath(buf, p.c_str(), sizeof(buf) - 1)) return std::string(buf);
#else
    if (realpath(p.c_str(), buf)) return std::string(buf);
#endif
    return p;
}

// import 去重：同一文件只解析执行一次；换别名时复用变量、只重做函数别名
static std::set<std::string> g_importedNoAlias;

struct ModCacheT {
    DictT vars;                            // 模块顶层变量（不含函数名条目）
    std::vector<std::string> funcNames;    // 模块里定义的函数原始名
    // 模块里的 class/struct：成员名（最后一段） → 真实注册名（可能带 namespace 前缀）。
    // import ... as m 之后 m.Secret() / m.Secret 类型标注靠它解析成真类名。
    std::vector<std::pair<std::string, std::string>> classNames;
    std::shared_ptr<DictT> modScope;       // 函数体读模块常量用
};
static std::map<std::string, ModCacheT> g_modCache;

// 按原始名找当前 funcs 里的下标（-1 = 没有）
static size_t findFuncIndex(const std::string &nm)
{
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) return i;
    return funcs.size();
}

// 两个函数签名是否相同（同名 + 参数个数 + 参数声明类型）
static bool sameSig(const FuncDef &a, const FuncDef &b)
{
    if (a.name != b.name) return false;
    if (a.params.size() != b.params.size()) return false;
    for (size_t k = 0; k < a.params.size(); k++)
        if (a.params[k].first != b.params[k].first) return false;
    return true;
}

// 实参和声明的匹配分：-1 = 不兼容，越大越匹配
static int argScore(const FuncDef &fd, std::vector<Variant> &args)
{
    size_t np = fd.params.size();
    size_t fixedNp = fd.varargs ? (np > 0 ? np - 1 : 0) : np;
    if (fd.varargs)
    {
        if (args.size() < fixedNp) return -1;    // 固定参数要给够
    }
    else
    {
        if (args.size() > np) return -1;
        for (size_t k = args.size(); k < np; k++)
            if (k >= fd.hasDefault.size() || !fd.hasDefault[k]) return -1;
    }

    int score = 0;
    for (size_t k = 0; k < args.size() && k < fixedNp; k++)
    {
        TokenType t = fd.params[k].first;
        const Variant &a = args[k];
        if (a.tag == Variant::TAG_NULL) continue;    // null 谁都能接
        switch (t)
        {
        case TOK_INT:
            if (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG) score += 4;
            else if (a.tag == Variant::TAG_FLOAT) score += 1;
            else return -1;
            break;
        case TOK_FLOAT:
            if (a.tag == Variant::TAG_FLOAT) score += 3;
            else if (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG) score += 2;
            else return -1;
            break;
        case TOK_STR:
            if (a.tag == Variant::TAG_STR) score += 4;
            else return -1;
            break;
        case TOK_CHR:
            if (a.tag == Variant::TAG_CHR) score += 4;
            else if (a.tag == Variant::TAG_STR) score += 1;
            else return -1;
            break;
        case TOK_ARRAY:
            if (a.tag != Variant::TAG_ARRAY) return -1;
            score += 4;
            break;
        case TOK_DICT:
            if (a.tag != Variant::TAG_DICT) return -1;
            score += 4;
            break;
        case TOK_PTR:
            if (a.tag != Variant::TAG_PTR) return -1;
            score += 4;
            break;
        default:
            break;    // 没写类型 / 写的是类名：不挑
        }
    }
    if (fd.varargs) score -= 1;   // 能匹配时让定长重载优先
    return score;
}

// 同名多个重载里挑一个最匹配的；一个都不兼容时退回第一个
static size_t chooseOverload(const std::string &baseName, std::vector<Variant> &args, size_t fallback)
{
    size_t best = funcs.size();
    int bestScore = -1;
    for (size_t i = 0; i < funcs.size(); i++)
    {
        if (funcs[i].name != baseName) continue;
        int s = argScore(funcs[i], args);
        if (s > bestScore) { bestScore = s; best = i; }
    }
    if (best == funcs.size()) return fallback;
    return best;
}

// 带模块上下文的函数查找：模块自己的函数优先，其次模块作用域里登记的，最后全局原名
static size_t findFuncIndexCtx(const std::string &nm)
{
    if (!g_curModKey.empty())
    {
        size_t i = findFuncIndex(g_curModKey + "#" + nm);
        if (i < funcs.size()) return i;
    }
    if (!g_modScope.empty() && g_modScope.back())
    {
        auto it = g_modScope.back()->find(nm);
        if (it != g_modScope.back()->end() && it->second.tag == Variant::TAG_FUNC)
        {
            size_t i = findFuncIndex(std::get<std::string>(it->second.data));
            if (i < funcs.size()) return i;
        }
    }
    return findFuncIndex(nm);
}

// 取路径的文件名主干（去目录、去 .esc），用作自动命名空间名；名字不合法就返回空
static std::string moduleBaseName(const std::string &path)
{
    size_t s = path.find_last_of("/\\");
    std::string base = (s == std::string::npos) ? path : path.substr(s + 1);
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ".esc") == 0)
        base = base.substr(0, base.size() - 4);
    if (base.empty()) return "";
    for (size_t i = 0; i < base.size(); i++)
    {
        char c = base[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return "";
    }
    if (base[0] >= '0' && base[0] <= '9') return "";
    return base;
}

// 把已经缓存过的模块按原名并进当前作用域（等价于 runFileInCurrentScope 的注入效果）
static void injectModuleIntoScope(const std::string &key)
{
    auto it = g_modCache.find(key);
    if (it == g_modCache.end()) return;
    ModCacheT &mc = it->second;
    bool filtered = moduleHasExports(key);   // 模块写了 export 才过滤，否则保持老行为
    for (auto &kv : mc.vars)
    {
        if (kv.first.empty()) continue;
        if (filtered && !moduleExportsName(key, kv.first)) continue;
        setVar(kv.first, kv.second);
    }
    for (size_t i = 0; i < mc.funcNames.size(); i++)
    {
        if (filtered && !moduleExportsName(key, mc.funcNames[i])) continue;
        size_t src = findFuncIndex(key + "#" + mc.funcNames[i]);
        if (src >= funcs.size()) continue;
        FuncDef fd = funcs[src];
        fd.name = mc.funcNames[i];
        bool dup = false;
        for (size_t j = 0; j < funcs.size(); j++)
            if (funcs[j].name == fd.name && sameSig(funcs[j], fd)) { dup = true; break; }
        if (!dup) funcs.push_back(fd);
    }
}
void importAsNamespace(const std::string &path, const std::string &alias, bool injectScope)
{
    if (g_importDepth > 8)
    {
        perr("import too deep (%s)\n", path.c_str());
        return;
    }
    std::string src, real;
    if (!resolveImportPath(path, src, real))
    {
        if (path.compare(0, 4, "pkg:") == 0)
            perr("package not installed: %s (install it with: esc --add owner/repo)\n", path.substr(4).c_str());
        else
            perr("cannot open %s for import\n", path.c_str());
        return;
    }

    std::string key = canonicalPath(real);
    ModCacheT *mc = nullptr;
    auto itc = g_modCache.find(key);

    if (itc != g_modCache.end())
    {
        mc = &itc->second;   // 已经解析过，不再跑模块顶层
    }
    else
    {
        size_t funcCountBefore = funcs.size();
        size_t structCountBefore = structs.size();

        // 用一层临时作用域跑模块顶层，声明都落在这层，跑完收走
        frames.push_back({});
        frameLevel.push_back(true);

        g_importDepth++;
        int savedErrLine = g_errLine;
        int savedErrCol = g_errCol;
        std::string savedDir = g_scriptDir;
        std::string savedModKey = g_curModKey;
        g_scriptDir = dirOfPath(real);
        g_curModKey = key;
        // 这个模块定义的类跟已导入模块的类重名 → 整模块的类都挂别名前缀，
        // 否则后导入的会把前一个顶掉（类名是一张全局表，对象的类型也只是字符串）
        bool needPrefix = false;
        if (!alias.empty())
        {
            std::vector<std::string> decl = scanDeclaredClassNames(src);
            g_curModClassNames.clear();
            for (auto &cn : decl)
            {
                g_curModClassNames.insert(cn);
                for (size_t i = 0; i < structs.size(); i++)
                    if (structs[i].modKey != key && tailAfterDot(structs[i].name) == cn) { needPrefix = true; break; }
            }
        }
        if (needPrefix) g_modClassPrefix[key] = alias + ".";
        Lexer sub(src);
        Parser ip(sub);
        ip.parseProgram();
        g_curModKey = savedModKey;
        g_curModClassNames.clear();
        g_scriptDir = savedDir;
        g_errLine = savedErrLine;
        g_errCol = savedErrCol;
        g_importDepth--;

        ModCacheT nc;
        for (auto &v : frames.back()) nc.vars[v.name] = varValue(v);
        frames.pop_back();
        frameLevel.pop_back();

        // 模块顶层变量留一份给函数用：函数体里读模块常量不再是 undefined
        nc.modScope = std::make_shared<DictT>(nc.vars);

        std::string prefix = key + "#";
        for (size_t i = funcCountBefore; i < funcs.size(); i++)
        {
            std::string fn = funcs[i].name;
            if (fn.compare(0, prefix.size(), prefix) != 0) continue;   // 嵌套 import 带进来的别的模块函数，不碰
            funcs[i].modScope = nc.modScope;
            fn = fn.substr(prefix.size());
            nc.funcNames.push_back(fn);
            // 模块自己的函数登记进模块作用域，模块内部调用（含递归）能找到自己那份
            (*nc.modScope)[fn] = Variant::makeFunc(key + "#" + fn);
        }
        // 模块里的 class/struct：记下 成员名 → 真实名，import ... as m 之后 m.X() 要用。
        // 同名重复定义会就地覆盖旧条目（structs[idx] = sd），所以整表扫一遍按 modKey 认领。
        for (size_t i = 0; i < structs.size(); i++)
        {
            if (structs[i].modKey != key) continue;
            if (moduleHasExports(key) && !moduleExportsName(key, structs[i].name) &&
                !moduleExportsName(key, tailAfterDot(structs[i].name))) continue;
            std::string full = structs[i].name;
            size_t dot = full.rfind('.');
            std::string member = (dot == std::string::npos) ? full : full.substr(dot + 1);
            nc.classNames.push_back({ member, full });
            if (member != full) nc.classNames.push_back({ full, full });   // m.geo.Vec 也认
        }
        (void)structCountBefore;
        g_modCache[key] = nc;
        mc = &g_modCache[key];
    }

    // 按别名挂函数：模块函数名唯一（key#name），两个模块同名函数不会互相覆盖
    // 模块写了 export 的话，命名空间里也只挂导出的那几个
    bool filteredNs = moduleHasExports(key);
    DictT ns;
    for (auto &kv : mc->vars)
        if (!filteredNs || moduleExportsName(key, kv.first)) ns[kv.first] = kv.second;
    for (auto &fn : mc->funcNames)
    {
        if (filteredNs && !moduleExportsName(key, fn)) continue;
        std::string target = key + "#" + fn;
        if (findFuncIndex(target) >= funcs.size()) continue;
        ns[fn] = Variant::makeFunc(target);
    }
    setVar(alias, Variant::makeDict(ns));
    // 让 findStruct 认识 m.Secret：别名 → 类名单（同一模块挂多个别名时各记各的）
    if (!mc->classNames.empty()) g_modClasses[alias] = mc->classNames;
    g_modKeyOfAlias[alias] = key;
    if (injectScope) injectModuleIntoScope(key);
}

// namespace a.b：把段拼回 "a.b"
static std::string joinDots(const std::vector<std::string> &segs)
{
    std::string r;
    for (size_t i = 0; i < segs.size(); i++) { if (i) r += "."; r += segs[i]; }
    return r;
}

// namespace 名字 { ... }：块内的 func 和变量都收进一个 dict，外面用 名字.xxx 访问。
// 块内的函数/变量登记名带 "名字." 前缀，函数读自己命名空间的常量靠 modScope。
void Parser::parseNamespace()
{
    advance();   // 吃掉 namespace
    if (current.type != TOK_IDENT)
    {
        perr("need a namespace name after namespace\n");
        return;
    }
    std::string nm = current.strVal;
    advance();
    std::vector<std::string> segs{ nm };
    while (current.type == TOK_DOT)          // namespace a.b { ... }：支持点号写法
    {
        Lexer::Snap s2 = lex.snapshot();
        Token t2 = current;
        advance();
        if (current.type != TOK_IDENT) { lex.restore(s2); current = t2; break; }
        segs.push_back(current.strVal);
        advance();
    }
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after namespace name\n");
        return;
    }

    auto savedDict = g_nsDict;
    std::string savedPrefix = g_nsPrefix;

    // 多段时建一条 dict 链（a -> b -> ...），最内层挂点内容
    std::vector<std::shared_ptr<DictT>> chain;
    for (size_t i = 0; i < segs.size(); i++)
    {
        auto d = std::make_shared<DictT>();
        chain.push_back(d);
        if (i > 0) (*chain[i - 1])[segs[i]] = Variant::makeDictShared(d);
    }
    auto dict = chain.back();

    g_nsDict = dict;
    g_nsPrefix = savedPrefix + joinDots(segs) + ".";
    g_modScope.push_back(dict);     // 块内的裸名先在本命名空间里找

    advance();   // 吃掉 '{'
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI || current.type == TOK_DEDENT)
        {
            advance();
            continue;
        }
        parseStmt();
    }
    if (current.type == TOK_RBRACE) advance();

    g_modScope.pop_back();
    g_nsDict = savedDict;
    g_nsPrefix = savedPrefix;

    if (g_exec)
    {
        // 嵌套命名空间：挂到外层命名空间的导出表里；最外层就正常声明成变量
        if (savedDict) (*savedDict)[segs[0]] = Variant::makeDictShared(chain[0]);
        else setVar(segs[0], Variant::makeDictShared(chain[0]));
    }
}

void runFileInCurrentScope(const std::string &path)
{
    if (g_importDepth > 8)
    {
        perr("import too deep (%s)\n", path.c_str());
        return;
    }
    std::string src, real;
    if (!resolveImportPath(path, src, real))
    {
        if (path.compare(0, 4, "pkg:") == 0)
            perr("package not installed: %s (install it with: esc --add owner/repo)\n", path.substr(4).c_str());
        else
            perr("cannot open %s for import\n", path.c_str());
        return;
    }
    std::string ck = canonicalPath(real);
    if (g_importedNoAlias.count(ck)) return;   // 同一个文件只跑一次
    g_importedNoAlias.insert(ck);

    g_importDepth++;
    int savedErrLine = g_errLine;
    int savedErrCol = g_errCol;
    std::string savedDir = g_scriptDir;
    g_scriptDir = dirOfPath(real);   // 嵌套 import 按被导入文件所在目录找
    Lexer sub(src);
    if (!g_bcUnits.empty())
    {
        int bu = findBcUnitByBase(pathBaseName(real), true);
        if (bu >= 0)
        {
            bcBindSrcId(bu, sub.mySrcId);
            sub.replayMode = true;
            sub.replaySrc = &g_bcUnits[bu].toks;
            sub.replayIdx = 0;
        }
    }
    Parser ip(sub);
    ip.parseProgram();
    g_scriptDir = savedDir;
    g_errLine = savedErrLine;
    g_errCol = savedErrCol;
    g_importDepth--;
}

// throw 当表达式（和 throw 语句共用一套抛出/拦截逻辑）
Variant Parser::doThrowVal(Variant v)
{
    if (!g_exec) return Variant::makeNull();
    g_throwHasVal = true;
    g_throwVal = v;
    std::string msg = throwText(v);
    if (g_throwErrors && g_tryDepth > 0)
    {
        EvalError ex;
        ex.msg = "line " + std::to_string(g_errLine) + ": thrown: " + msg;
        ex.fromThrow = true;
        ex.stack = stackText();
        ex.line = g_errLine;
        throw ex;
    }
    printf(trMsg("line %d: error: thrown: %s\n", "line %d: error: 抛出异常：%s\n"), g_errLine, msg.c_str());
    printf("%s", stackText().c_str());
    g_errorCount++;
    throw EscFatal{2};
}

// switch 当表达式：var n = switch (x) { case 1: 10 case 2: 20 default: 0 }
// 每个 case 后面跟一个表达式，取第一个命中的值；都不命中给 null
// case 的类型模式：v 是不是类型 t（t 是类名，或 array/dict/int/... 这类内置类型名）
static bool typePatternHit(const Variant &v, const std::string &t)
{
    if (t == "array" || t == "dict" || t == "int" || t == "float" ||
        t == "str" || t == "chr" || t == "ptr" || t == "func")
        return variantTypeName(v) == t;
    return v.tag == Variant::TAG_OBJ && isA(objRef(v).type, t);
}

Variant Parser::parseSwitchExpr()
{
    advance();   // switch
    // 括号可省：switch (x) { ... } 和 switch x { ... } 都行
    const bool paren = (current.type == TOK_LPAREN);
    if (paren) advance();
    bool outer = g_exec;
    // 条件按外层 g_exec 解析：以前这里强开 true，导致预扫描函数体时
    // switch (参数) 被当成「真的在执行」，参数还没进帧，白报一条 undefined var
    Variant sw = parseExpr();
    if (paren && current.type != TOK_RPAREN)
    {
        perr("need ')' after switch subject\n");
        return Variant::makeNull();
    }
    if (paren) advance();
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after switch subject\n");
        return Variant::makeNull();
    }
    advance();
    Variant result = Variant::makeNull();
    bool taken = false;
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            advance();
            continue;
        }
        bool hit = false;
        std::string bindName;          // case is Circle c: 里的 c
        if (current.type == TOK_CASE)
        {
            advance();
            if (current.type == TOK_IS)
            {
                // 类型模式：case is Circle: / case is Circle c: / case is array:
                advance();
                std::string pt;
                switch (current.type)
                {
                    case TOK_ARRAY: pt = "array"; advance(); break;
                    case TOK_DICT:  pt = "dict";  advance(); break;
                    case TOK_INT:   pt = "int";   advance(); break;
                    case TOK_FLOAT: pt = "float"; advance(); break;
                    case TOK_STR:   pt = "str";   advance(); break;
                    case TOK_CHR:   pt = "chr";   advance(); break;
                    case TOK_PTR:   pt = "ptr";   advance(); break;
                    case TOK_FUNC:  pt = "func";  advance(); break;
                    default: break;
                }
                if (pt.empty())
                {
                    pt = scanClassPath();                       // 支持 geo.Vec / a.b.C
                    if (pt.empty() && current.type == TOK_IDENT)
                    {
                        pt = current.strVal;                    // 不认识的类名照样收下，匹配回落 false
                        advance();
                    }
                }
                if (!pt.empty() && current.type == TOK_LT) pt += eatTypeArgsSuffix();
                if (current.type == TOK_IDENT) { bindName = current.strVal; advance(); }
                if (!taken && outer && typePatternHit(sw, pt)) hit = true;
            }
            else if (current.type == TOK_IDENT && current.strVal == "when")
            {
                // case when 条件: —— case 后面直接跟 when，当纯条件分支使（和裸 when 等价）
                hit = true;
            }
            else
            while (true)
            {
                Variant cv = parseExpr(false);
                if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
                {
                    bool incl = (current.type == TOK_DOTDOTEQ);
                    advance();
                    Variant hi = parseExpr(false);
                    if (!taken && outer)
                    {
                        double lo = toDouble(cv), h = toDouble(hi), sv = toDouble(sw);
                        if (sv >= lo && (incl ? sv <= h : sv < h)) hit = true;
                    }
                }
                else if (!taken && outer && eqVariant(sw, cv)) hit = true;
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
        }
        else if (current.type == TOK_DEFAULT || current.type == TOK_ELSE)
        {
            advance();
            hit = true;
        }
        else if (current.type == TOK_IDENT && current.strVal == "when")
        {
            // 裸 when：不写 case，纯按条件选（等价 default + when 守卫）
            hit = true;
        }
        else
        {
            perr("need case, default or when in switch expression\n");
            break;
        }
        if (current.type == TOK_IDENT && current.strVal == "when")
        {
            advance();
            bool savedG = g_exec;
            g_exec = outer && !taken;
            Variant gv = parseExpr();
            g_exec = savedG;
            if (!isTruthy(gv)) hit = false;
        }
        if (current.type != TOK_COLON && current.type != TOK_FATARROW)
        {
            perr("need ':' after case in switch expression\n");
            break;
        }
        advance();
        bool takeThis = hit && !taken;
        // 类型模式带绑定名：把匹配到的值按名字放进作用域，分支表达式解析完再弹掉，
        // 这样 case is Circle c: 里的 c 就是 Circle 那个对象本身（引用同一份）
        size_t bindBase = 0;
        bool bound = false;
        if (takeThis && !bindName.empty())
        {
            bindBase = scope.size();
            Var bv;
            bv.name = bindName;
            bv.val = sw;
            scope.push_back(bv);
            bound = true;
        }
        bool savedG2 = g_exec;
        g_exec = outer && takeThis;
        Variant val = parseExpr();
        g_exec = savedG2;
        if (bound) scope.resize(bindBase);
        if (outer && takeThis) { result = val; taken = true; }
    }
    if (current.type == TOK_RBRACE) advance();
    return result;
}
// if 表达式：var y = if x > 0 { x } else if x == 0 { 0 } else { -x }
Variant Parser::parseIfExprBody(bool take)
{
    bool outer = g_exec;
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after if-expression condition\n");
        return Variant::makeNull();
    }
    advance();   // {
    Variant last = Variant::makeNull();
    frames.push_back({});
    frameLevel.push_back(true);
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
        g_exec = outer && take && g_flow == FLOW_NORMAL;
        TokenType tt = current.type;
        bool stmtish = (tt == TOK_LET || tt == TOK_VAR || tt == TOK_INT || tt == TOK_FLOAT ||
                        tt == TOK_STR || tt == TOK_CHR || tt == TOK_ARRAY || tt == TOK_DICT ||
                        tt == TOK_PTR || tt == TOK_VOID || tt == TOK_IF || tt == TOK_WHILE ||
                        tt == TOK_UNTIL ||
                        tt == TOK_FOR || tt == TOK_RETURN || tt == TOK_BREAK || tt == TOK_CONTINUE ||
                        tt == TOK_PRINT || tt == TOK_TRY || tt == TOK_SWITCH);
        if (stmtish) parseStmt();
        else last = parseExpr();   // 最后一个裸表达式的值就是块的值
    }
    if (current.type == TOK_RBRACE) advance();
    frames.pop_back();
    frameLevel.pop_back();
    g_exec = outer;
    return last;
}

Variant Parser::parseIfExpr()
{
    bool outer = g_exec;
    advance();   // if
    Variant cond = parseExpr();
    bool hit = isTruthy(cond);
    bool anyHit = hit;
    Variant res = parseIfExprBody(hit);
    bool done = false;
    while (!done)
    {
        // elif / else 可能换行写，试吃一下；不是就还原
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        std::vector<size_t> savedRec = recSizes;
        markRecord();
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_ELIF)
        {
            advance();
            Variant c2 = parseExpr();
            bool h2 = !anyHit && isTruthy(c2);
            if (h2) anyHit = true;
            Variant r2 = parseIfExprBody(h2);
            if (h2) res = r2;
            continue;
        }
        if (current.type == TOK_ELSE)
        {
            advance();
            Variant r3 = parseIfExprBody(!anyHit);
            if (!anyHit) res = r3;
            done = true;
            break;
        }
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        recSizes = savedRec;
        break;
    }
    return res;
}

Variant Parser::parseAtom()
{
    // if 当表达式：var x = if cond { a } else { b }
    if (current.type == TOK_IF) return parseIfExpr();
    // await 表达式：等异步结果
    // 值是 async 任务（dict 里带 __task__ 句柄）就真等子进程跑完并取回结果；
    // 普通值原样返回，这样 await 套在同步调用上也不会报错
    if (current.type == TOK_IDENT && current.strVal == "await")
    {
        advance();
        Variant v = parseAtom();
        if (v.tag == Variant::TAG_DICT)
        {
            DictT &d = dictOf(v);
            auto it = d.find("__task__");
            if (it != d.end() && (it->second.tag == Variant::TAG_INT))
                return asyncAwait((int)std::get<long long>(it->second.data));
        }
        return v;
    }
    // switch 当表达式：var n = switch (x) { case 1: 10 case 2: 20 }
    if (current.type == TOK_SWITCH) return parseSwitchExpr();
    // throw 当表达式：var v = cond ? 10 : throw E("bad")
    if (current.type == TOK_THROW)
    {
        advance();
        Variant tv = parseExpr();
        return doThrowVal(tv);
    }    // 自定义符号当前缀用：operator !!! (int a) -> int { ... } 然后 !!!x
    if (current.type == TOK_USEROP)
    {
        std::string sym = current.strVal;
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, sym.c_str(), ov)) return ov;
            perr("operator %s has no unary form (define operator %s (T a) -> T ...)\n", sym.c_str(), sym.c_str());
            return Variant(0LL);
        }
        return Variant(0LL);
    }
    // 一元 ! + - ~：先给用户 operator 定义一个机会，没有定义才走内置语义
    if (current.type == TOK_NOT)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "!", ov)) return ov;
        }
        return Variant::makeBool(!isTruthy(v));
    }
    if (current.type == TOK_PLUS)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "+", ov)) return ov;
        }
        return v;
    }
    if (current.type == TOK_MINUS)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "-", ov)) return ov;
        }
        if (v.tag == Variant::TAG_DEC) return makeDec(BigInt::neg(decMant(v)), v.decScale);
        if (v.tag == Variant::TAG_FLOAT) return Variant(-toDouble(v));
        if (v.tag == Variant::TAG_BIG) return Variant::fromBig(BigInt::neg(*std::get<std::shared_ptr<BigInt>>(v.data)));
        if (v.tag == Variant::TAG_INT && std::get<long long>(v.data) == LLONG_MIN) return Variant::fromBig(BigInt::neg(toBig(v)));
        return Variant(-toInt(v));
    }
    if (current.type == TOK_TILDE)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "~", ov)) return ov;
        }
        if (v.tag == Variant::TAG_BIG) return Variant::fromBig(BigInt::bitNot(*std::get<std::shared_ptr<BigInt>>(v.data)));
        return Variant(~toInt(v));
    }
    // &x / &arr[i] / &d["k"]：取地址
    if (current.type == TOK_BITAND)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("& needs a variable\n");
            return Variant::makeNullPtr();
        }
        std::string nm = current.strVal;
        advance();
        std::vector<Variant> path;
        while (current.type == TOK_LBRACK || current.type == TOK_DOT)
        {
            if (current.type == TOK_DOT)
            {
                advance();
                if (current.type != TOK_IDENT)
                {
                    perr("need a field name after '.' in &\n");
                    return Variant::makeNullPtr();
                }
                path.push_back(Variant(current.strVal));
                advance();
                continue;
            }
            advance();
            Variant k = parseExpr();
            if (current.type != TOK_RBRACK)
            {
                perr("missing ] after &\n");
                return Variant::makeNullPtr();
            }
            advance();
            path.push_back(k);
        }
        if (g_exec)
        {
            int fr = findFrameOfVar(nm);
            // 方法里的局部变量 / 参数优先，其次才是 this 的字段（和 d[i] 的解析顺序一致）
            bool isLocal = (fr >= 0 && fr == (int)frames.size() - 1);
            if (!isLocal && !g_curClass.empty() && classHasField(g_curClass, nm))
            {
                if (path.empty())
                {
                    // 整个字段是值拷贝，指过去写不回来，干脆不让指
                    perr("&%s: only container elements can be pointed to (&%s[0] / &%s[\"k\"])\n",
                         nm.c_str(), nm.c_str(), nm.c_str());
                    return Variant::makeNullPtr();
                }
                Variant *th = getVar("this");
                if (th)
                {
                    std::vector<Variant> full;
                    full.reserve(path.size() + 1);
                    full.push_back(Variant(nm));
                    for (auto &k : path) full.push_back(k);
                    return Variant(makeSlotPtr(*th, std::move(full)));
                }
            }
            if (fr == -2)
            {
                perr("&%s: undefined var\n", nm.c_str());
                return Variant::makeNullPtr();
            }
            // 取变量里的容器元素（&arr[i] / &d["k"] / &obj.arr[i]）：用 holder 指那份值。
            // array / dict 内部是共享的，写元素照样同步回原变量；
            // 而且函数帧出栈后指针依然有效（operator[] 返回 ptr 靠的就是这条）。
            if (!path.empty())
            {
                Variant *vs = getVar(nm);
                if (vs && (vs->tag == Variant::TAG_ARRAY || vs->tag == Variant::TAG_DICT ||
                           (vs->tag == Variant::TAG_OBJ && path.size() >= 2)))
                    return Variant(makeSlotPtr(*vs, std::move(path)));
            }
        }
        return Variant(makePtrTo(nm, std::move(path)));
    }
    // *p：解引用取值
    if (current.type == TOK_STAR)
    {
        advance();
        Variant pv = parsePrimary();
        return ptrRead(pv, true);
    }
    // null 字面量
    if (current.type == TOK_NULL)
    {
        advance();
        return Variant::makeNull();
    }
    // 匿名函数：func(x) { ... } 或 func(x) -> int { ... }，当回调传给 .map / .filter
    if (current.type == TOK_FUNC)
        return parseLambda();

    // input()  -> 返回字符串（Python 语义）
    if (current.type == TOK_INPUT)
    {
        advance();
        if (current.type != TOK_LPAREN)
        {
            perr("input need ()\n");
            return Variant(std::string(""));
        }
        advance();

        std::string prompt;
        if (current.type == TOK_STRING || current.type == TOK_RSTRING)
        {
            prompt = current.strVal;
            advance();
        }
        else if (current.type == TOK_FSTRING)
        {
            prompt = resolveFString(current.strVal);
            advance();
        }

        if (current.type != TOK_RPAREN)
        {
            perr("input accept at most one prompt string\n");
            return Variant(std::string(""));
        }
        advance();

        if (!g_exec || g_trial)
        {
            // 没命中的分支里不读输入；试跑时也不等键盘，免卡住。
            // 但交互脚本（while true 里反复 input）会拿空串无限转圈把诊断刷爆，所以调 8 次后刹车。
            if (g_trial && ++g_trialInputs > 8) throw TrialStop{};
            return Variant(std::string(""));
        }

        if (g_dapMode)
        {
            // 调试会话的 stdin 归协议用，这里不能抢，直接给空串
            outEmit("input 在调试会话里不会读键盘，返回空字符串\n", 2);
            return Variant(std::string(""));
        }

        if (!prompt.empty())
        {
            std::cout << prompt;
            std::cout.flush();
        }
        std::string line;
        if (!std::getline(std::cin, line))
            line = "";
        return Variant(line);
    }

    // 类型转换内建：int(x) / float(x) / str(x) / chr(x)
    if (current.type == TOK_INT || current.type == TOK_FLOAT ||
        current.type == TOK_STR || current.type == TOK_CHR)
    {
        TokenType t = current.type;
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        advance();
        if (current.type == TOK_LPAREN)
        {
            advance();
            Variant v = parseExpr();
            if (current.type != TOK_RPAREN) printf("missing )\n");
            else advance();
            if (t == TOK_INT) return asIntSlot(v);
            if (t == TOK_FLOAT) return Variant(toDouble(v));
            if (t == TOK_STR) return Variant(toStr(v));
            return makeChr(v);   // chr(x)：数字按码点、字符串取首字符
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    if (current.type == TOK_CHAR)
    {
        std::string s = current.strVal;
        advance();
        return Variant::makeChar(s.empty() ? std::string(1, '\0') : s);
    }
    if (current.type == TOK_STRING || current.type == TOK_RSTRING)
    {
        bool isRaw = (current.type == TOK_RSTRING);
        std::string s = current.strVal;
        advance();
        if (!isRaw && s.find("${") != std::string::npos) s = resolveDollarInterp(s);
        return Variant(s);
    }
    if (current.type == TOK_FSTRING)
    {
        std::string s = resolveFString(current.strVal);
        advance();
        return Variant(s);
    }
    if (current.type == TOK_NUMBER)
    {
        // true / false 字面量：值还是 1/0，但带上 bool 标记（打印成 true/false）
        if (current.strVal == "true" || current.strVal == "false")
        {
            bool bv = (current.strVal == "true");
            advance();
            return Variant::makeBool(bv);
        }
        if (current.strVal.size() > 1 &&
            (current.strVal.back() == 'm' || current.strVal.back() == 'M') &&
            (isdigit((unsigned char)current.strVal[0]) || current.strVal[0] == '.'))
        {
            std::string lit = current.strVal.substr(0, current.strVal.size() - 1);
            advance();
            BigInt m; int sc = 0;
            if (!parseDecStr(lit, m, sc))
            {
                if (g_exec) perr("decimal: bad number '%s'\n", lit.c_str());
                return makeDec(BigInt(), 0);
            }
            return makeDec(m, sc);
        }
        if (current.isFloatLit)
        {
            double v = current.numberVal;
            advance();
            return Variant(v);
        }
        if (!current.hasInt)
        {
            // 超过 64 位的整数字面量：按任意精度从原文解析（0x / 0b 前缀也认）
            std::string lit;
            for (char c : current.strVal) if (c != '_') lit += c;
            advance();
            return Variant(BigInt::parse(lit));
        }
        long long v = current.hasInt ? current.intVal : (long long)current.numberVal;
        advance();
        return Variant(v);
    }
    if (current.type == TOK_IDENT)
    {
        std::string n = current.strVal;
        advance();
        Variant *p = getVar(n);
        return p ? *p : Variant(0LL);
    }
    if (current.type == TOK_LPAREN)
    {
        advance();
        Variant v = parseExpr();
        // (1, 2)：括号里逗号分隔 → 元组（按数组返回），return (a, b) 和 -> (int a, int b) 配套
        if (current.type == TOK_COMMA)
        {
            ArrayT tup;
            tup.push_back(v);
            while (current.type == TOK_COMMA)
            {
                advance();
                skipNewlines();
                tup.push_back(parseExpr());
            }
            if (current.type == TOK_RPAREN) advance();
            else printf("missing )\n");
            return Variant(tup);
        }
        if (current.type != TOK_RPAREN) printf("missing )\n");
        else advance();
        return v;
    }
    // {1, 2, 3} 和 [1, 2, 3] 都是数组字面量，{"a": 1} 和 ["a": 1] 都是字典字面量。
    // [] 这一支留着是因为索引用 a[i]、花括号又兼代码块，[] 读起来更像别的语言。
    if (current.type == TOK_LBRACE || current.type == TOK_LBRACK)
    {
        const bool sqLit = (current.type == TOK_LBRACK);   // 方括号写法
        const TokenType closeTok = sqLit ? TOK_RBRACK : TOK_RBRACE;
        advance();
        skipNewlines();   // 字面量可以跨行写
        // 空 {} / []：既是空数组也是空字典，按数组算
        if (current.type == closeTok) { advance(); return Variant(ArrayT{}); }

        // {"a": 1, "b": 2} / {name: 1} / {1: "a"} —— 字典字面量
        // 但 {k: v for k, v in d} 是字典推导式：顶层出现 for 就交给下面的推导式块
        bool dictLit = isDictAhead();
        if (dictLit)
        {
            Lexer::Snap dcs = lex.snapshot();
            Token dct = current;
            markRecord();
            int dcd = 0;
            bool dcFor = false;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) dcd++;
                else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                {
                    if (dcd == 0) break;
                    dcd--;
                }
                else if (dcd == 0 && current.type == TOK_FOR) { dcFor = true; break; }
                advance();
            }
            lex.restore(dcs);
            current = dct;
            rollbackRecord();
            if (dcFor) dictLit = false;
        }
        if (dictLit)
        {
            DictT d;
            bool hasStrKey = false, hasNumKey = false;
            while (current.type != closeTok && current.type != TOK_EOF)
            {
                skipNewlines();
                // {...d}：把 d 的键值全并进来（写在前面的先铺，后面的覆盖它）
                if (current.type == TOK_ELLIPSIS)
                {
                    advance();
                    bool svUnknown = false;
                    Variant sv;
                    {
                        bool sv0 = g_checkUnknown;
                        g_checkUnknown = false;
                        sv = parseExpr();
                        svUnknown = g_checkUnknown;
                        g_checkUnknown = sv0;
                    }
                    if (sv.tag == Variant::TAG_DICT)
                    {
                        DictT &sd = dictOf(sv);
                        for (size_t si = 0; si < sd.order.size(); si++) d[sd.order[si]] = sd.at(sd.order[si]);
                    }
                    else if (!svUnknown)
                        perr("... in a dict literal needs a dict to spread\n");
                    skipNewlines();
                    if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
                    break;
                }
                std::string key;
                if (current.type == TOK_STRING) { key = current.strVal; advance(); hasStrKey = true; }
                else if (current.type == TOK_IDENT) { key = current.strVal; advance(); hasStrKey = true; }
                else if (current.type == TOK_NUMBER)
                {
                    // 数字键统一按字符串存：d[1] 和 d["1"] 是同一个键
                    if (current.isFloatLit) key = toStr(Variant(current.numberVal));
                    else key = toStr(Variant(current.hasInt ? current.intVal : (long long)current.numberVal));
                    advance();
                    hasNumKey = true;
                }
                else
                {
                    perr("dict key must be a string, name or number\n");
                    break;
                }
                if (current.type != TOK_COLON)
                {
                    perr("need ':' after dict key\n");
                    break;
                }
                advance();
                d[key] = parseExpr();
                skipNewlines();
                if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
                break;
            }
            skipNewlines();
            if (current.type == closeTok) advance();
            else perr(sqLit ? "missing ] in dict literal\n" : "missing } in dict literal\n");
            d.keyKind = (hasStrKey && hasNumKey) ? 2 : (hasNumKey ? 1 : 0);
            return Variant::makeDict(std::move(d));
        }

        // 推导式：{x * 2 for x in 0..4} / {k: v * 2 for k, v in d}
        // —— 先扫一遍看顶层是不是 "for 变量 in"，顺便看 for 之前有没有顶层冒号（有就是字典推导）
        {
            Lexer::Snap ps = lex.snapshot();
            Token pt = current;
            markRecord();
            int pdepth = 0;
            bool sawFor = false;
            bool sawColon = false;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) pdepth++;
                else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                {
                    if (pdepth == 0) break;
                    pdepth--;
                }
                else if (pdepth == 0 && current.type == TOK_COMMA) break;
                else if (pdepth == 0 && current.type == TOK_COLON) sawColon = true;   // 键值分隔，不终止扫描
                else if (pdepth == 0 && current.type == TOK_FOR) { sawFor = true; break; }
                advance();
            }
            std::string cName, cName2;
            if (sawFor)
            {
                advance();   // for
                if (current.type == TOK_IDENT) { cName = current.strVal; advance(); }
                if (current.type == TOK_COMMA)   // for k, v in d：两个循环变量
                {
                    advance();
                    if (current.type == TOK_IDENT) { cName2 = current.strVal; advance(); }
                }
                if (current.type != TOK_IN) sawFor = false;
            }
            lex.restore(ps);
            current = pt;
            rollbackRecord();
            if (sawFor && !cName.empty())
            {
                bool two = !cName2.empty();
                size_t baseSz = (frames.empty() ? scope.size() : frames.back().size());
                // 循环变量可能和外层同名（{x + 1 for x in xs} 里 x 已经存在）：
                // 先把外层的名字和值记下来，推导式跑完原样放回去，外层不被改
                bool has1 = false, has2 = false;
                size_t sIdx1 = 0, sIdx2 = 0;
                Variant sv1, sv2;
                {
                    std::vector<Var> &tbl = frames.empty() ? scope : frames.back();
                    for (size_t si = 0; si < tbl.size(); si++)
                    {
                        if (tbl[si].name == cName) { has1 = true; sIdx1 = si; sv1 = varValue(tbl[si]); }
                        if (two && tbl[si].name == cName2) { has2 = true; sIdx2 = si; sv2 = varValue(tbl[si]); }
                    }
                }
                declareLocal(cName, Variant(0LL));   // 占位，让 body 里的 cName 不报 undefined
                if (two) declareLocal(cName2, Variant(0LL));
                std::vector<Token> cbody, cval;
                bool isDictComp = sawColon;
                auto recCompExpr = [&](std::vector<Token> &outToks) {
                    bool sRec4 = lex.recording;
                    bool sG4 = g_exec;
                    lex.recFrames.push_back(&outToks);
                    lex.recording = true;
                    g_exec = false;
                    parseExpr();
                    g_exec = sG4;
                    lex.recording = sRec4;
                    lex.recFrames.pop_back();
                };
                recCompExpr(cbody);
                if (isDictComp)
                {
                    if (current.type != TOK_COLON)
                    {
                        perr("need ':' after the key in dict comprehension\n");
                        return Variant::makeDict(std::move(DictT()));
                    }
                    advance();
                    recCompExpr(cval);
                }
                if (current.type == TOK_FOR) advance();
                if (current.type == TOK_IDENT) advance();
                if (two && current.type == TOK_COMMA)
                {
                    advance();
                    if (current.type == TOK_IDENT) advance();
                }
                if (current.type == TOK_IN) advance();
                bool citUnknown = false;
                Variant cit;
                {
                    bool sv0 = g_checkUnknown;
                    g_checkUnknown = false;
                    cit = parseExpr();
                    citUnknown = g_checkUnknown;
                    g_checkUnknown = sv0;
                }
                // 可选过滤条件：{x for x in xs if x > 0}
                std::vector<Token> ccond;
                bool hasCond = false;
                skipNewlines();
                if (current.type == TOK_IF)
                {
                    advance();
                    hasCond = true;
                    bool sRec5 = lex.recording;
                    bool sG5 = g_exec;
                    lex.recFrames.push_back(&ccond);
                    lex.recording = true;
                    g_exec = false;
                    parseExpr();
                    g_exec = sG5;
                    lex.recording = sRec5;
                    lex.recFrames.pop_back();
                    skipNewlines();
                }
                if (current.type == closeTok) advance();
                ArrayT couts;
                DictT cdouts;
                // 单变量：a 就是元素；两个变量：a = 下标/键，b = 值
                auto cEmit = [&](Variant a, Variant b) {
                    // body 是表达式，不会声明新变量，每轮只要把循环变量重写一遍
                    if (!frames.empty()) frames.back().resize(baseSz);
                    declareLocal(cName, a);
                    if (two) declareLocal(cName2, b);
                    if (hasCond)
                    {
                        bool okc = false;
                        Variant cv = evalTokenExpr(ccond, okc);
                        if (!okc || !isTruthy(cv)) return;
                    }
                    bool okd = false;
                    Variant one = evalTokenExpr(cbody, okd);
                    if (!okd) return;
                    if (!isDictComp) { couts.push_back(one); return; }
                    bool okv = false;
                    Variant vv = evalTokenExpr(cval, okv);
                    if (okv) cdouts[toStr(one)] = vv;   // 键按字符串存，和 d[1] / d["1"] 同一个键
                };
                if (cit.tag == Variant::TAG_ARRAY)
                {
                    ArrayT csrc = arrCopy(cit);
                    for (size_t ck = 0; ck < csrc.size(); ck++)
                        cEmit(two ? Variant((long long)ck) : csrc[ck], csrc[ck]);
                }
                else if (cit.tag == Variant::TAG_DICT)
                {
                    DictT cd = dictOf(cit);
                    for (auto &kv : cd)
                        cEmit(Variant(kv.first), kv.second);
                }
                else if (cit.tag == Variant::TAG_STR)
                {
                    std::string cs = std::get<std::string>(cit.data);
                    for (size_t ck = 0; ck < cs.size(); ck++)
                    {
                        Variant ch = Variant::makeChar(std::string(1, cs[ck]));
                        cEmit(two ? Variant((long long)ck) : ch, ch);
                    }
                }
                else if (!citUnknown)
                    perr("comprehension needs an array, dict or string to iterate\n");
                if (!frames.empty()) frames.back().resize(baseSz);
                else if (scope.size() > baseSz) scope.resize(baseSz);   // 顶层推导：循环变量不留痕
                {
                    std::vector<Var> &tbl = frames.empty() ? scope : frames.back();
                    if (has1 && sIdx1 < tbl.size() && tbl[sIdx1].name == cName) varAssign(tbl[sIdx1], sv1);
                    if (has2 && sIdx2 < tbl.size() && tbl[sIdx2].name == cName2) varAssign(tbl[sIdx2], sv2);
                }
                if (isDictComp) return Variant::makeDict(std::move(cdouts));
                return Variant(couts);
            }
        }

        ArrayT arr;
        int spreadCount = 0;          // 展开项个数
        bool allSpreadDict = true;    // 展开的全是字典（且没有普通项）就按字典返回
        bool sawNormal = false;       // 有没有普通元素（有就不是纯展开）
        DictT sdAcc;
        while (current.type != closeTok && current.type != TOK_EOF)
        {
            skipNewlines();
            if (current.type == closeTok) break;
            // {...a, 3}：把 a 的元素摊进来（数组 / 字典键值 / 字符串字符）
            // 若整个字面量只有 {...d} 这种纯字典展开，最后按字典给你（见循环后的判定）
            if (current.type == TOK_ELLIPSIS)
            {
                advance();
                bool svUnknown = false;
                Variant sv;
                {
                    bool sv0 = g_checkUnknown;
                    g_checkUnknown = false;
                    sv = parseExpr();
                    svUnknown = g_checkUnknown;
                    g_checkUnknown = sv0;
                }
                spreadCount++;
                if (sv.tag == Variant::TAG_ARRAY)
                {
                    allSpreadDict = false;
                    ArrayT &sa = arrOf(sv);
                    for (size_t si = 0; si < sa.size(); si++) arr.push_back(sa[si]);
                }
                else if (sv.tag == Variant::TAG_DICT)
                {
                    DictT &sd = dictOf(sv);
                    if (allSpreadDict)
                        for (size_t si = 0; si < sd.order.size(); si++) sdAcc[sd.order[si]] = sd.at(sd.order[si]);
                    for (auto &kv : sd) { arr.push_back(Variant(kv.first)); arr.push_back(kv.second); }
                }
                else if (sv.tag == Variant::TAG_STR)
                {
                    allSpreadDict = false;
                    std::string ss = std::get<std::string>(sv.data);
                    for (size_t si = 0; si < ss.size(); si++) arr.push_back(Variant::makeChar(std::string(1, ss[si])));
                }
                else
                {
                    allSpreadDict = false;
                    if (!svUnknown)
                        perr("... can only spread array, dict or string\n");
                }
                skipNewlines();
                if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
                break;
            }
            sawNormal = true;
            arr.push_back(parseExpr());
            skipNewlines();
            if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
            break;
        }
        skipNewlines();
        if (current.type == closeTok) advance();
        else perr(sqLit ? "missing ]\n" : "missing }\n");
        // {...a, ...b}：纯粹由字典拼出来的，直接给字典（后铺的覆盖先铺的）
        if (!sawNormal && spreadCount > 0 && allSpreadDict)
            return Variant::makeDict(std::move(sdAcc));
        return Variant(arr);
    }

    if (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS)
    {
        perr("need a variable after '++' / '--'\n");
        recoverToEOL();
    }
    else
    {
        perr("unexpected token\n");
        recoverToEOL();
    }
    advance();
    return Variant(0LL);
}

// 出错之后把本行剩下的 token 吃掉，避免一条错误引发一串连带报错
void Parser::recoverToEOL()
{
    while (current.type != TOK_EOF && current.type != TOK_NEWLINE &&
           current.type != TOK_SEMI && current.type != TOK_RBRACE &&
           current.type != TOK_DEDENT && current.type != TOK_ELSE &&
           current.type != TOK_ELIF)
        advance();
}

// Counter.make(3)：类名上的 static func（不建对象，this 不可用）
// 也支持 geo.Vec.make(3) 这种带命名空间的全名
std::string Parser::scanClassPath()
{
    if (current.type != TOK_IDENT) return "";
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    std::vector<size_t> savedRec = recSizes;   // 嵌套调用：探测期用完要把录入游标还原回去
    markRecord();

    // 贪心吃完 ident(.ident)*，再从最长前缀往回找第一个能被 findStruct 命中的
    std::vector<std::string> segs{ current.strVal };
    advance();
    while (current.type == TOK_DOT)
    {
        Lexer::Snap s2 = lex.snapshot();
        Token t2 = current;
        advance();
        if (current.type != TOK_IDENT) { lex.restore(s2); current = t2; break; }
        segs.push_back(current.strVal);
        advance();
    }
    std::string acc;
    int best = 0;
    for (size_t i = 0; i < segs.size(); i++)
    {
        acc = acc.empty() ? segs[i] : acc + "." + segs[i];
        if (findStruct(acc)) best = (int)i + 1;
    }

    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
    recSizes = savedRec;
    if (best == 0) return "";

    // 真实前进 best 段（这一段正常录制 token）
    std::string out = current.strVal;
    advance();
    for (int i = 1; i < best; i++)
    {
        advance();                       // '.'
        out += "." + current.strVal;
        advance();
    }
    return out;
}

bool Parser::tryStaticCall(Variant &out)
{
    if (current.type != TOK_IDENT) return false;

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    std::string cls = scanClassPath();          // Counter / geo.Vec / a.b.C

    const StructDef *fs = cls.empty() ? nullptr : findStruct(cls);

    // 泛型类上的静态调用：Box<int>.make(3)
    if (fs && current.type == TOK_LT && !fs->typeParams.empty())
    {
        std::vector<std::string> tmp;
        if (scanExplicitTypeArgs(tmp) && current.type == TOK_DOT && tmp.size() == fs->typeParams.size())
        {
            cls = instantiateStruct(*fs, tmp)->name;
            fs = findStruct(cls);
        }
    }

    if (!fs || current.type != TOK_DOT)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    cls = fs->name;                  // 用全名去定位类
    advance();                       // 吃掉 '.'
    if (current.type != TOK_IDENT)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    std::string mname = current.strVal;
    advance();
    if (current.type != TOK_LPAREN)     // C.field 之类的走原来的字段分支
    {
        // 类级静态字段读取（Point.count / m.Point.count）：值在 g_statics 里
        auto it = g_statics.find(cls + "." + mname);
        if (it != g_statics.end())
        {
            out = it->second;
            return true;
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    advance();

    std::vector<Variant> args;
    std::vector<Variant *> argSlots;    // 引用参数要能写回
    std::vector<std::pair<std::string, Variant>> namedArgs;   // Counter.make(b = 2)
    std::vector<Variant *> namedSlots;
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        for (;;)
        {
            std::string pn;
            if (namedAhead(pn))
            {
                advance(); advance();
                Variant *sl = peekArgSlot();
                namedArgs.push_back({pn, parseExpr()});
                namedSlots.push_back(sl);
                argSlots.push_back(nullptr);
                anyNamed = true;
            }
            else
            {
                argSlots.push_back(peekArgSlot());
                if (anyNamed) perr("positional argument cannot follow a named one (in static call)\n");
                pushArg(args, &argSlots);
            }
            if (current.type != TOK_COMMA) break;
            advance();
            if (isListCloseTok(current.type)) break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in %s.%s(...)\n", cls.c_str(), mname.c_str());

    out = Variant(0LL);
    if (!g_exec) return true;           // 录制阶段只吃语法

    std::vector<char> given;
    if (anyNamed)
    {
        const MethodDef *sm = nullptr;
        std::string sowner;
        for (const StructDef *s : baseChainOf(cls))
            for (auto &mm : s->methods)
                if (mm.name == mname && mm.isStatic) { sm = &mm; sowner = s->name; break; }
        if (sm && !arrangeNamedArgs(sowner + "." + mname, paramNamesOfMethod(*sm), args, namedArgs, given, &argSlots, &namedSlots))
            return true;
    }

    bool found = false;
    out = callStaticMethod(cls, mname, args, found, &argSlots, anyNamed ? &given : nullptr);
    if (!found && g_exec)
        perr("%s has no static method %s\n", cls.c_str(), mname.c_str());
    return true;
}

// Point(1, 2)：结构体构造（也支持 namespace 里的全名 geo.Vec(1, 2)）
static std::string kwTokenName(TokenType t);   // 定义在运算符重载那一节

bool Parser::tryStructInit(Variant &out)
{
    if (current.type != TOK_IDENT) return false;

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();

    // 先把 ident(.ident)* 拼成可能的全名，只有拼出来的确实是类名才吃下去
    std::string nm = scanClassPath();          // Point / geo.Vec / a.b.C

    const StructDef *found = nm.empty() ? nullptr : findStruct(nm);

    // 泛型类构造：Box<int>(5) / Pair<str, int>("a", 1)
    std::vector<std::string> targs;
    if (found && current.type == TOK_LT && !found->typeParams.empty())
    {
        std::vector<std::string> tmp;
        if (scanExplicitTypeArgs(tmp) && current.type == TOK_LPAREN)
        {
            if (tmp.size() != found->typeParams.size())
            {
                perr("%s takes %d type argument(s), but %d given\n", nm.c_str(),
                     (int)found->typeParams.size(), (int)tmp.size());
                out = Variant();
                return true;
            }
            targs = tmp;
        }
    }

    if (!found || current.type != TOK_LPAREN)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;               // 不是构造，是个同名变量
    }
    StructDef sd = targs.empty() ? *found : *instantiateStruct(*found, targs);   // 拷一份，防止中途 structs 变长
    nm = sd.name;                   // 用全名（错误消息 / 对象类型名）

    // abstract class / interface 不能实例化（抽象方法没实现）
    if (g_exec && (sd.isAbstract || sd.isInterface))
    {
        bool stillAbstract = sd.isAbstract || sd.isInterface;
        for (auto &m : sd.methods) if (m.isAbstract) stillAbstract = true;
        if (stillAbstract)
        {
            perr("%s is abstract, cannot instantiate\n", nm.c_str());
        }
    }

    advance();   // 吃掉 '('

    std::vector<Variant> args;
    std::vector<std::pair<std::string, Variant>> namedArgs;   // P(b = 9, a = 2)
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        for (;;)
        {
            std::string pn;
            if (namedAhead(pn))
            {
                advance(); advance();
                namedArgs.push_back({pn, parseExpr()});
                anyNamed = true;
            }
            else
            {
                if (anyNamed) perr("positional argument cannot follow a named one (in %s(...))\n", nm.c_str());
                pushArg(args);
            }
            if (current.type != TOK_COMMA) break;
            advance();
            if (isListCloseTok(current.type)) break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in %s(...)\n", nm.c_str());

    std::vector<std::string> fnames;
    std::vector<TokenType> ftypes;
    std::vector<bool> fHasDef;
    std::vector<Variant> fDefs;
    std::vector<bool> fNull;
    collectFields(sd.name, fnames, ftypes, fHasDef, fDefs, fNull);

    bool hasInit = (findMethod(sd.name, "init") != nullptr);

    // 命名实参：有 init 按 init 的形参名重排，没有 init 就按字段名重排
    std::vector<char> given;
    if (anyNamed)
    {
        const MethodDef *initMd = hasInit ? findMethod(sd.name, "init") : nullptr;
        if (initMd && !initMd->params.empty())
        {
            if (!arrangeNamedArgs(nm + "(...)", paramNamesOfMethod(*initMd), args, namedArgs, given))
            {
                out = Variant();
                return true;
            }
        }
        else if (!arrangeNamedArgs(nm, fnames, args, namedArgs, given))
        {
            out = Variant();
            return true;
        }
    }

    if (!hasInit && args.size() > fnames.size() && g_exec)
        perr("%s has only %d fields, got %d\n", nm.c_str(), (int)fnames.size(), (int)args.size());

    ObjT o;
    o.type = sd.name;
    for (size_t i = 0; i < fnames.size(); i++)
    {
        // 有 init 时实参归 init 管，别顺手按字段顺序塞进去（否则 init 之外的字段会被实参冲掉）
        bool has = !hasInit && (given.empty() ? (i < args.size()) : (i < given.size() && given[i]));
        bool nullable = i < fNull.size() && fNull[i];
        if (has)                      o.fields[fnames[i]] = convByDecl(ftypes[i], args[i], nullable);
        else if (fHasDef[i])          o.fields[fnames[i]] = deepCopy(fDefs[i]);   // 每个实例各一份初值
        else if (ftypes[i] == TOK_ARRAY) o.fields[fnames[i]] = Variant(ArrayT{});   // array 字段没写初值：空数组，不是 0
        else if (nullable)            o.fields[fnames[i]] = Variant::makeNull();    // str? tag 没写初值：null，不是 "0"
        else                          o.fields[fnames[i]] = convByDecl(ftypes[i], Variant(0LL), nullable);
    }

    // 有 init 就走 init：它负责把参数塞进字段
    if (hasInit && g_exec)
    {
        Variant self(o);
        bool found = false;
        callMethodOn(sd.name, "init", &self, args, found, nullptr, anyNamed ? &given : nullptr);
        if (self.tag == Variant::TAG_OBJ) o = objRef(self);
    }
    out = Variant(o);
    return true;
}

void Parser::parseStruct(bool isClass)
{
    parseStructEx(isClass, false, false);
}

// abstract class X : Base / interface I : J
static std::string opTokenName(TokenType t);   // 前置声明：类体里的 operator 分支要用

void Parser::parseStructEx(bool isClass, bool isAbstract, bool isInterface, std::string namePrefix)
{
    advance();   // 吃掉 struct / class / interface
    if (current.type != TOK_IDENT)
    {
        perr("need a %s name\n", isInterface ? "interface" : (isClass ? "class" : "struct"));
        return;
    }
    StructDef sd;
    sd.name = namePrefix + current.strVal;
    sd.isClass = isClass;
    sd.isAbstract = isAbstract || isInterface;
    sd.isInterface = isInterface;
    advance();

    // class Box<T> / struct Pair<K, V>：记下类型参数名，用的时候按实参造一份具体类
    if (current.type == TOK_LT) sd.typeParams = collectTypeParams(&sd.typeCons);

    // class Dog extends Animal：兼容写法，等价于 class Dog : Animal
    bool extKw = false;
    if (current.type == TOK_IDENT && current.strVal == "extends")
    {
        extKw = true;
        advance();
        if (!(isClass || isInterface))
        {
            perr("struct cannot extend another type (only class / interface do)\n");
            if (current.type == TOK_IDENT) advance();   // 吃掉基类名，免得再连带报错
        }
    }

    // class Dog : Animal, Pet / interface A : B, C（多继承）
    if ((isClass || isInterface) && (current.type == TOK_COLON || extKw))
    {
        if (current.type == TOK_COLON) advance();
        for (;;)
        {
            if (current.type != TOK_IDENT)
            {
                perr("need a base class name after ':'\n");
                return;
            }
            std::string bnm = current.strVal;
            advance();
            if (!findStruct(bnm)) perr("unknown base class %s\n", bnm.c_str());
            else if (bnm == sd.name) perr("%s cannot extend itself\n", bnm.c_str());
            else if (std::find(sd.bases.begin(), sd.bases.end(), bnm) == sd.bases.end())
                sd.bases.push_back(bnm);
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        if (!sd.bases.empty()) sd.base = sd.bases[0];
    }

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after %s %s\n", isClass ? "class" : "struct", sd.name.c_str());
        return;
    }
    advance();

    std::vector<std::pair<std::string, Variant>> seenFields;   // 已算好的字段（默认值可以互相引用）
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI || current.type == TOK_COMMA)
        {
            advance();
            continue;
        }
        // 嵌套类：class Outer { class Inner { ... } } → 登记成 Outer.Inner
        if (current.type == TOK_CLASS || current.type == TOK_STRUCT)
        {
            bool isC3 = (current.type == TOK_CLASS);
            parseStructEx(isC3, false, false, sd.name + ".");
            continue;
        }
        if (current.type == TOK_IDENT && (current.strVal == "abstract" || current.strVal == "interface"))
        {
            Lexer::Snap sn3 = lex.snapshot();
            Token tk3 = current;
            markRecord();
            advance();
            bool isCls3 = (current.type == TOK_CLASS || current.type == TOK_STRUCT);
            lex.restore(sn3);
            current = tk3;
            rollbackRecord();
            if (isCls3)
            {
                bool isAbs3 = (current.strVal == "abstract");
                advance();   // 吃掉 abstract / interface
                parseStructEx(true, isAbs3, !isAbs3, sd.name + ".");
                continue;
            }
        }
        // 修饰符：private / protected / public / static / abstract（可以连着写）
        bool fPriv = false, fStatic = false;
        while (current.type == TOK_IDENT &&
               (current.strVal == "private" || current.strVal == "public" ||
                current.strVal == "protected" || current.strVal == "static" ||
                current.strVal == "abstract"))
        {
            if (current.strVal == "private" || current.strVal == "protected") fPriv = true;
            else if (current.strVal == "static") fStatic = true;
            advance();
        }
        // 类内运算符：operator +(P o) -> P { ... }，等价于 func +(P o)
        if (current.type == TOK_IDENT && current.strVal == "operator")
        {
            advance();   // 吃掉 operator
            std::string sym;
            bool ateSym = false;
            if (current.type == TOK_USEROP)
            {
                sym = current.strVal;
                advance();
                ateSym = true;
            }
            else if (current.type == TOK_LBRACK)
            {
                advance();
                if (current.type != TOK_RBRACK) { perr("need ']' to make operator[]\n"); continue; }
                advance();
                sym = "[]";
                ateSym = true;
            }
            else if (current.type == TOK_LPAREN)
            {
                advance();
                if (current.type != TOK_RPAREN) { perr("need ')' to make operator()\n"); continue; }
                advance();
                sym = "()";
                ateSym = true;
            }
            if (!ateSym)
            {
                sym = opTokenName(current.type);
                if (sym.empty()) sym = kwTokenName(current.type);
                if (sym.empty())
                {
                    perr("need an operator symbol after operator\n");
                    continue;
                }
                advance();
            }
            parseMethodDef(sd, fPriv, fStatic, sym, true);
            continue;
        }
        // 构造函数：init func(参数) { ... }（名字写在 func 前面；老的 func init(...) 也照样能用）
        if (current.type == TOK_IDENT && current.strVal == "init")
        {
            Lexer::Snap cs = lex.snapshot();
            Token ct = current;
            markRecord();
            advance();
            bool isCtor = (current.type == TOK_FUNC);
            lex.restore(cs);
            current = ct;
            rollbackRecord();
            if (isCtor)
            {
                advance();    // 吃掉 init
                parseMethodDef(sd, fPriv, fStatic, "init");
                continue;
            }
        }
        // 方法：func name(...) -> type { ... }
        if (current.type == TOK_FUNC)
        {
            // func NAME ( → 方法定义（含 func get v() / func +(P o)）；funcref cb → 函数值类型的字段
            if (funcStartsDef())
            {
                parseMethodDef(sd, fPriv, fStatic);
                continue;
            }
        }
        TokenType ft = TOK_IDENT;
        std::string fTypeName;   // 字段声明的类型描述（T / array<T> / Point / Box<int>）：泛型实例化要把 T 换掉
        if (current.type == TOK_FUNC)   // funcref cb / func(int) -> int cb：函数值类型的字段
        {
            ft = TOK_FUNC;
            fTypeName = "func";
            advance();
            if (current.type == TOK_LPAREN)   // 跳过签名：func(int) -> bool cb
            {
                int d = 0;
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LPAREN) d++;
                    else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                    advance();
                }
                if (current.type == TOK_ARROW)
                {
                    advance();
                    if (isTypeLikeTok(current.type) || current.type == TOK_IDENT) advance();
                    skipTypeArgs();
                    if (current.type == TOK_LPAREN)   // -> func(int) -> int
                    {
                        int d2 = 0;
                        while (current.type != TOK_EOF)
                        {
                            if (current.type == TOK_LPAREN) d2++;
                            else if (current.type == TOK_RPAREN) { d2--; if (d2 == 0) { advance(); break; } }
                            advance();
                        }
                    }
                }
            }
        }
        else if (current.type == TOK_VAR || current.type == TOK_CONST)
        {
            // var v = 1 / const v = 1：不做类型转换，值原样存（和函数体里 var 一致）
            ft = TOK_IDENT;
            fTypeName.clear();
            advance();
        }
        else if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
                 current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                 current.type == TOK_PTR)
        {
            ft = current.type;
            fTypeName = kwTokenName(current.type);
            advance();
            fTypeName += eatTypeArgsSuffix();     // array<T> / dict<str, T>
        }
        else if (current.type == TOK_IDENT)
        {
            // Point a / Line l：字段类型是另一个结构体，两个标识符连写
            Lexer::Snap s0 = lex.snapshot();
            Token t0 = current;
            markRecord();
            advance();
            bool typeAhead = (current.type == TOK_IDENT || current.type == TOK_LT);
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (typeAhead)
            {
                fTypeName = current.strVal;
                advance();      // 吃掉类型名，字段按值原样存
                fTypeName += eatTypeArgsSuffix();   // Box<int> inner
                ft = tokenTypeOfDesc(fTypeName);
            }
        }
        bool fNull = false;
        if (current.type == TOK_QUESTION) { fNull = true; advance(); }   // int? n：字段允许 null
        if (current.type != TOK_IDENT)
        {
            perr("need a field name in %s %s\n", isClass ? "class" : "struct", sd.name.c_str());
            advance();
            continue;
        }
        sd.fields.push_back({current.strVal, ft});
        sd.fieldTypeNames.push_back(fTypeName);
        sd.fieldPrivate.push_back(fPriv);
        sd.fieldStatic.push_back(fStatic);
        sd.fieldNullable.push_back(fNull);
        advance();
        // 字段默认值：int age = 3（可以引用同类前面已经算好的字段，如 int b = a * 3）
        bool hasDef = false;
        Variant defV(0LL);
        if (current.type == TOK_EQ)
        {
            advance();
            bool savedG = g_exec;
            g_exec = true;
            frames.push_back({});
            frameLevel.push_back(false);
            for (auto &sf : seenFields)
            {
                Var sv;
                sv.name = sf.first;
                sv.val = sf.second;
                frames.back().push_back(sv);
            }
            defV = convByDecl(ft, parseExpr(), fNull);
            frames.pop_back();
            frameLevel.pop_back();
            g_exec = savedG;
            hasDef = true;
        }
        seenFields.push_back({sd.fields.back().first, defV});
        sd.fieldHasDefault.push_back(hasDef);
        sd.fieldDefaults.push_back(defV);
    }
    if (current.type == TOK_RBRACE) advance();

    // namespace 里的类/结构体登记成全名（geo.Vec）：外面只能写 geo.Vec，不污染全局
    if (!g_nsPrefix.empty())
    {
        sd.name = g_nsPrefix + sd.name;
        for (auto &b : sd.bases)
        {
            const StructDef *bp = findStruct(b);
            if (bp) b = bp->name;
        }
        if (!sd.base.empty())
        {
            const StructDef *bp = findStruct(sd.base);
            if (bp) sd.base = bp->name;
        }
    }

    // 同名重复定义：后一个覆盖前一个
    sd.modKey = g_curModKey;                            // 记下来源模块：没 export 出去的类模块外看不见
    std::string bareName = sd.name;                     // export 名单用裸名登记
    {
        auto itp = g_modClassPrefix.find(g_curModKey);
        std::string pre = (itp == g_modClassPrefix.end()) ? std::string() : itp->second;
        if (!pre.empty())
        {
            // 本模块有同名类被别的模块占了：自己的类统一改名成 别名.类名，两边都活着
            sd.name = pre + bareName;
            if (!sd.base.empty())
            {
                const StructDef *bp = findStructRaw(sd.base);
                std::string tn = tailAfterDot(sd.base);
                if (g_curModClassNames.count(tn) && (!bp || bp->modKey != g_curModKey)) sd.base = pre + tn;
            }
            for (auto &b : sd.bases) b = addClassPrefix(b, pre, g_curModClassNames);
            for (auto &ft : sd.fieldTypeNames) ft = addClassPrefix(ft, pre, g_curModClassNames);
            for (auto &m : sd.methods)
            {
                for (auto &pt : m.paramTypeName) pt = addClassPrefix(pt, pre, g_curModClassNames);
                m.retTypeName = addClassPrefix(m.retTypeName, pre, g_curModClassNames);
            }
        }
    }
    size_t idx = structs.size();
    for (size_t i = 0; i < structs.size(); i++)
        if (structs[i].name == sd.name) { idx = i; break; }
    if (idx == structs.size()) structs.push_back(sd);
    else structs[idx] = sd;
    noteExportName(bareName);

    // interface / abstract 类：没实现完的抽象方法留在自己身上，继续传给子类
    if (sd.isAbstract || sd.isInterface) structs[idx].isAbstract = true;
    else
    {
        // 具体类：父类链上的抽象方法必须都实现（含在自己祖先里实现的）
        auto implAny = [&](const std::string &from, const std::string &mnm, size_t argc) -> bool
        {
            std::vector<const StructDef *> ch = baseChainOf(from);
            for (size_t ci = 0; ci < ch.size(); ci++)
            {
                for (auto &m : ch[ci]->methods)
                    if (m.name == mnm && m.params.size() == argc && !m.isAbstract) return true;
            }
            return false;
        };
        std::vector<std::string> missing;
        std::vector<const StructDef *> chain = baseChainOf(sd.name);
        for (size_t ci = 1; ci < chain.size(); ci++)   // 跳过自己
        {
            const StructDef *bs = chain[ci];
            for (auto &bm : bs->methods)
            {
                if (!bm.isAbstract) continue;
                if (!implAny(sd.name, bm.name, bm.params.size()) &&
                    std::find(missing.begin(), missing.end(), bm.name) == missing.end())
                    missing.push_back(bm.name);
            }
        }
        if (!missing.empty())
        {
            std::string lst;
            for (size_t i = 0; i < missing.size(); i++) lst += (i ? ", " : "") + missing[i];
            perr("%s must implement abstract method(s): %s\n", sd.name.c_str(), lst.c_str());
            structs[idx].isAbstract = true;   // 没实现完，还是抽象的
        }
    }

    // 预初始化 static 字段：没构造过对象也能用 类名.字段 读
    for (size_t k = 0; k < sd.fields.size(); k++)
    {
        if (k >= sd.fieldStatic.size() || !sd.fieldStatic[k]) continue;
        std::string key = sd.name + "." + sd.fields[k].first;
        if (g_statics.find(key) != g_statics.end()) continue;
        Variant dv(0LL);
        if (k < sd.fieldHasDefault.size() && sd.fieldHasDefault[k]) dv = deepCopy(sd.fieldDefaults[k]);
        else
        {
            TokenType ft = sd.fields[k].second;
            if (ft == TOK_FLOAT) dv = Variant(0.0);
            else if (ft == TOK_STR) dv = Variant(std::string(""));
            else if (ft == TOK_CHR) dv = Variant::makeChar(std::string(""));
            else if (ft == TOK_ARRAY) dv = Variant(ArrayT{});
            else if (ft == TOK_DICT) dv = Variant::makeDict(DictT{});
            else if (ft == TOK_PTR) dv = Variant::makeNullPtr();
        }
        g_statics[key] = dv;
    }
}

// 运算符 token 当方法名：func +(P o) / func ==(P o)
static std::string opTokenName(TokenType t)
{
    switch (t)
    {
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_PERCENT: return "%";
        case TOK_EQEQ: return "==";
        case TOK_NEQ: return "!=";
        case TOK_LT: return "<";
        case TOK_LE: return "<=";
        case TOK_GT: return ">";
        case TOK_GE: return ">=";
        case TOK_BITAND: return "&";
        case TOK_BITOR: return "|";
        case TOK_XOR: return "^";
        case TOK_SHL: return "<<";
        case TOK_SHR: return ">>";
        case TOK_TILDE: return "~";
        case TOK_NOT: return "!";
        case TOK_POW: return "**";
        case TOK_NULLCOALESCE: return "??";
        case TOK_CMP3: return "<=>";
        case TOK_AND: return "&&";
        case TOK_OR: return "||";
        default: return "";
    }
}

// 关键字 token 当方法名：func str() / func int()
static std::string kwTokenName(TokenType t)
{
    switch (t)
    {
        case TOK_STR: return "str";
        case TOK_INT: return "int";
        case TOK_FLOAT: return "float";
        case TOK_CHR: return "chr";
        case TOK_ARRAY: return "array";
        case TOK_DICT: return "dict";
        case TOK_PTR: return "ptr";
        case TOK_IN: return "in";
        case TOK_IS: return "is";
        case TOK_NULL: return "null";
        default: return "";
    }
}

// impl int { func twice() -> int { return self * 2 } }
// 等价于 func (int self) twice() -> int { ... }：块里的 func 全按扩展方法登记，
// 调用时 5.twice() 落到它身上（"self" 就是被调的那个值）
void Parser::parseImplBlock()
{
    advance();   // impl
    std::string ty;
    if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_STR ||
        current.type == TOK_CHR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
        current.type == TOK_PTR)
    {
        ty = kwTokenName(current.type);
        advance();
        if (current.type == TOK_LT) ty += eatTypeArgsSuffix();
    }
    else if (current.type == TOK_IDENT)
    {
        ty = scanClassPath();                  // Point / geo.Vec
        if (current.type == TOK_LT) ty += eatTypeArgsSuffix();
    }
    if (ty.empty())
    {
        perr("need a type name after impl\n");
        return;
    }
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after impl %s\n", ty.c_str());
        return;
    }
    advance();   // {
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
            current.type == TOK_INDENT || current.type == TOK_DEDENT)
        {
            advance();
            continue;
        }
        if (current.type == TOK_PASS) { advance(); continue; }
        if (current.type == TOK_FUNC)
        {
            g_implSelf = ty;      // parseFunc 看见它就按 func (T self) 处理
            parseFunc();
            g_implSelf.clear();
            continue;
        }
        perr("only func is allowed inside impl %s\n", ty.c_str());
        advance();                // 不吞整块：一个 token 一个 token 往前走，避免死循环
    }
    if (current.type == TOK_RBRACE) advance();
}

// class 体里的 func：和 parseFunc 一个套路，只是把 body 挂在类上，不注册进全局 funcs
void Parser::parseMethodDef(StructDef &sd, bool isPrivate, bool isStatic, const std::string &forcedName, bool alreadyAdvanced)
{
    if (!alreadyAdvanced) advance();   // 吃掉 func（类内 operator + 从别的入口进来时已吃过）
    MethodDef md;
    md.isPrivate = isPrivate;
    md.isStatic = isStatic;
    if (!forcedName.empty())
    {
        md.name = forcedName;      // init func(参数)：名字写在 func 前面了，这里不再读
    }
    else if (current.type == TOK_IDENT)
    {
        md.name = current.strVal;
        advance();
        if (current.type == TOK_LT) md.typeParams = collectTypeParams(&md.typeCons);   // func map<T>(...)：方法级泛型

        // func get y() / func set y(v)：属性访问器，注册成名为 y 的方法
        if ((md.name == "get" || md.name == "set") && current.type == TOK_IDENT)
        {
            std::string kind = md.name;
            std::string prop = current.strVal;
            advance();
            if (current.type == TOK_LPAREN)
            {
                md.name = prop;
                md.isGetter = (kind == "get");
                md.isSetter = (kind == "set");
            }
            else
            {
                perr("need '(' after %s %s\n", kind.c_str(), prop.c_str());
                return;
            }
        }
    }
    else
    {
        bool ateSym = false;
        // func [](int i) / func ()(int x)：下标和调用运算符（左操作数是 this）
        if (current.type == TOK_LBRACK)
        {
            advance();
            if (current.type != TOK_RBRACK)
            {
                perr("need ']' after '[' in operator\n");
                return;
            }
            advance();
            md.name = "[]";
            ateSym = true;
        }
        else if (current.type == TOK_LPAREN)
        {
            advance();
            if (current.type != TOK_RPAREN)
            {
                perr("need ')' after '(' in operator\n");
                return;
            }
            advance();
            md.name = "()";
            ateSym = true;
        }
        if (!ateSym)
        {
            std::string opn = opTokenName(current.type);
            if (opn.empty()) opn = kwTokenName(current.type);
            if (opn.empty())
            {
                perr("need a method name after func (token type %d)\n", (int)current.type);
                return;
            }
            md.name = opn;      // func +(P o)：运算符重载
            advance();
        }
    }

    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after method name\n");
        return;
    }
    advance();

    bool hasFirstParam = false;      // 类内运算符误写成顶层形式时要看第一个形参的类型
    std::string firstParamType;
    while (current.type != TOK_RPAREN)
    {
        TokenType t = TOK_IDENT;
        std::string mptd;      // 参数类型描述（T / array<T> / Point）：泛型实例化要用
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            t = current.type;
            mptd = kwTokenName(current.type);
            advance();
            mptd += eatTypeArgsSuffix();
        }
        else if (current.type == TOK_FUNC)   // funcref cb / func(int) -> int cb：函数值参数
        {
            t = TOK_FUNC;
            mptd = "func";
            advance();
            if (current.type == TOK_LPAREN)   // 跳过签名
            {
                int d = 0;
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LPAREN) d++;
                    else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                    advance();
                }
                if (current.type == TOK_ARROW)
                {
                    advance();
                    if (isTypeLikeTok(current.type) || current.type == TOK_IDENT) advance();
                    skipTypeArgs();
                    if (current.type == TOK_LPAREN)   // -> func(int) -> int
                    {
                        int d2 = 0;
                        while (current.type != TOK_EOF)
                        {
                            if (current.type == TOK_LPAREN) d2++;
                            else if (current.type == TOK_RPAREN) { d2--; if (d2 == 0) { advance(); break; } }
                            advance();
                        }
                    }
                }
            }
        }
        else if (current.type == TOK_IDENT)
        {
            // Point a：两个标识符连写，前一个是类名；Box<int> a 也在这儿
            Lexer::Snap s0 = lex.snapshot();
            Token t0 = current;
            markRecord();
            advance();
            bool typeAhead = (current.type == TOK_IDENT || current.type == TOK_LT);
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (typeAhead)
            {
                mptd = current.strVal;
                advance();
                mptd += eatTypeArgsSuffix();
                t = tokenTypeOfDesc(mptd);
            }
        }
        // 联合类型：int|str / Point|int|float —— 实参满足任一支就行
        while (current.type == TOK_BITOR)
        {
            advance();
            std::string uni;
            if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
                current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                current.type == TOK_PTR)
            {
                uni = kwTokenName(current.type);
                advance();
                uni += eatTypeArgsSuffix();
            }
            else if (current.type == TOK_IDENT)
            {
                uni = current.strVal;
                advance();
                if (current.type == TOK_LT) uni += eatTypeArgsSuffix();
            }
            else { perr("need a type after '|' in param\n"); break; }
            mptd += "|" + uni;
        }
        bool mByRef = false;
        if (current.type == TOK_BITAND) { mByRef = true; advance(); }    // int &v
        bool mNull = false;
        if (current.type == TOK_QUESTION) { mNull = true; advance(); }    // int? x
        // func m([a, b])：参数解构，展开成几个普通形参
        if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
        {
            DestrPat dp;
            if (!parseDestrPat(dp)) return;
            std::vector<std::string> names;
            collectDestrNames(dp, names);
            for (size_t ni = 0; ni < names.size(); ni++)
            {
                md.params.push_back({TOK_LET, names[ni]});
                md.paramTypeName.push_back("");
                md.byRef.push_back(false);
                md.paramNullable.push_back(0);
                md.hasDefault.push_back(false);
                md.defaults.push_back(Variant(0LL));
                md.defaultToks.push_back({});
            }
            if (current.type == TOK_COMMA) advance();
            else break;
            continue;
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a param name in method %s\n", md.name.c_str());
            return;
        }
        std::string pname = current.strVal;
        advance();

        bool hasDef = false;
        Variant defV(0LL);
        std::vector<Token> mdtoks;
        if (current.type == TOK_EQ)
        {
            advance();
            bool savedG = g_exec;
            bool savedRec = lex.recording;
            g_exec = false;
            lex.recFrames.push_back(&mdtoks);
            lex.recording = true;
            parseExpr();
            lex.recording = savedRec;
            lex.recFrames.pop_back();
            g_exec = savedG;
            hasDef = true;
        }
        md.params.push_back({t, pname});
        md.paramTypeName.push_back(mptd);
        if (!hasFirstParam) { hasFirstParam = true; firstParamType = mptd; }
        md.byRef.push_back(mByRef);
        md.paramNullable.push_back(mNull ? 1 : 0);
        md.hasDefault.push_back(hasDef);
        md.defaults.push_back(defV);
        md.defaultToks.push_back(mdtoks);
        if (current.type == TOK_COMMA) advance();
        else break;
    }
    if (current.type == TOK_RPAREN) advance();
    else perr("method params missing )\n");

    // 类内运算符写成顶层形式（operator [](Vec a, int i)）：第一个形参就是 this，
    // 以前这种写法静默失效（v[0] 给 null / m(3) 报 no match），现在直接指出错误
    // 注意别误伤 func +(P o)：那是「右侧操作数就是同类」，只有一个参数，合法
    bool isSubscriptOp = (md.name == "[]" || md.name == "()");
    if (hasFirstParam && !md.name.empty() &&
        !(isalpha((unsigned char)md.name[0]) || md.name[0] == '_') &&
        firstParamType == sd.name && (isSubscriptOp || md.params.size() >= 2))
    {
        perr("operator %s inside a class must not repeat the left operand '%s' "
             "(write %s(...) and use `this`)\n",
             md.name.c_str(), sd.name.c_str(), md.name.c_str());
        // 把整个方法体吃掉再返回，否则 { ... } 里的每个记号都会被当成类成员再报一串
        while (current.type != TOK_EOF && current.type != TOK_LBRACE && current.type != TOK_RBRACE)
            advance();
        if (current.type == TOK_LBRACE)
        {
            int depth = 0;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LBRACE) depth++;
                else if (current.type == TOK_RBRACE) { depth--; advance(); if (depth <= 0) break; }
                advance();
            }
        }
        return;
    }

    if (current.type == TOK_ARROW)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_VOID || current.type == TOK_FUNC)
        {
            md.retType = current.type;
            if (current.type == TOK_INT && current.strVal == "bool") md.retTypeName = "bool";   // -> bool：返回 true/false
            advance();
            skipTypeArgs();
            if (current.type == TOK_QUESTION) { md.retNullable = true; advance(); }   // -> int?
            if (md.retType == TOK_FUNC && current.type == TOK_LPAREN)   // -> func(int) -> bool
            {
                md.hasRetFuncSig = true;
                parseRetFuncSig(md.retFuncParams, md.retFuncRet);
            }
        }
        else if (current.type == TOK_LPAREN)    // -> (int a, int b)：命名多返回值，语义同 -> {int, int}
        {
            advance();
            int dpt = 1;
            while (current.type != TOK_EOF && dpt > 0)
            {
                if (current.type == TOK_LPAREN) dpt++;
                else if (current.type == TOK_RPAREN) dpt--;
                advance();
            }
            md.retType = TOK_ARRAY;
            md.retTypeName = "array";
        }
        else if (current.type == TOK_IDENT)     // -> Counter / -> geo.Vec：返回一个类/结构体
        {
            std::string cls = scanClassPath();
            if (cls.empty()) { cls = current.strVal; advance(); }
            if (current.type == TOK_LT) cls += eatTypeArgsSuffix();   // -> Box<int>
            if (current.type == TOK_QUESTION) { md.retNullable = true; advance(); }   // -> Point?
            md.retTypeName = cls;
        }
        else
        {
            perr("need a type after ->\n");
            return;
        }
    }

    if (current.type != TOK_LBRACE)
    {
        // 抽象方法：func area() -> int（没有 {} 体）
        if (sd.isAbstract || sd.isInterface)
        {
            md.isAbstract = true;
            sd.methods.push_back(md);
            return;
        }
        perr("need '{' for method body\n");
        return;
    }
    advance();

    // 先登记再录体：这样方法体内的 this.other() 能找到兄弟方法
    sd.methods.push_back(md);
    size_t mi = sd.methods.size() - 1;

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    std::string savedClass = g_curClass;
    g_exec = false;
    g_curClass = sd.name;      // 录制期让 super 能认出「我在哪个类里」
    g_curDefers = &sd.methods[mi].defers; g_curStatics = &sd.methods[mi].statics;
    lex.recFrames.push_back(&sd.methods[mi].body);
    lex.recording = true;
    g_funcDepth++;      // 体内 return 合法
    g_loopDepth++;      // 定义阶段不追究 break 的位置
    g_switchDepth++;
    parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_curStatics = nullptr;
    for (auto &sv : sd.methods[mi].statics) sv.key = sd.name + "::" + md.name + "::" + sv.name;
    sd.methods[mi].hasYield = false;
    for (auto &t : sd.methods[mi].body)
        if (t.type == TOK_IDENT && t.strVal == "yield") { sd.methods[mi].hasYield = true; break; }   // 生成器
    g_curClass = savedClass;
    g_exec = savedExec;
}

// super.m(...)：current 是 "super"
bool Parser::trySuperCall(Variant &out)
{
    if (g_curClass.empty()) return false;     // 不在方法里：只是个叫 super 的变量

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    if (current.type != TOK_DOT)               // 没有 .method：当普通变量
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    advance();
    if (current.type != TOK_IDENT)
    {
        perr("need a method name after super.\n");
        return true;
    }
    std::string m = current.strVal;
    advance();
    if (current.type != TOK_LPAREN)
    {
        perr("need ( after super.%s\n", m.c_str());
        return true;
    }
    advance();

    std::vector<Variant> args;
    if (current.type != TOK_RPAREN)
    {
        pushArg(args);
        while (current.type == TOK_COMMA)
        {
            advance();
            pushArg(args);
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in super.%s(...)\n", m.c_str());

    if (!g_exec)
    {
        out = Variant(0LL);                    // 录制阶段只吃 token
        return true;
    }

    std::string base = baseOf(g_curClass);
    if (base.empty())
    {
        perr("%s has no base class\n", g_curClass.c_str());
        out = Variant(0LL);
        return true;
    }
    Variant *self = findVarRef("this");
    bool found = false;
    Variant r = callMethodOn(base, m, self, args, found);
    if (!found)
    {
        perr("%s has no method %s\n", base.c_str(), m.c_str());
        out = Variant(0LL);
        return true;
    }
    g_methodCall = false;
    out = r;
    return true;
}

// 内建调用：名字后面紧跟 '(' 才算，否则当普通变量
bool Parser::tryBuiltin(Variant &out)
{
    if (current.type != TOK_IDENT) return false;
    std::string nm = current.strVal;
    if (!g_aliases.empty())
    {
        // 别名指向内置函数（含 str/int/float/chr 这类转换名）也能调
        std::string al = resolveAliasName(nm);
        if (al != nm && (isBuiltinName(al) || isCastName(al)) && findFuncIndexCtx(al) == funcs.size())
            nm = al;
    }
    if (!isBuiltinName(nm) && !isCastName(nm)) return false;
    // 用户自己定义过同名函数（lib/math.esc 里的 sqrt/abs/...）就以用户的为准
    if (findFuncIndexCtx(nm) != funcs.size()) return false;
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    if (current.type != TOK_LPAREN)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;      // 只是个同名变量
    }
    advance();
    if (nm == "limit") { out = parseLimit(); return true; }

    std::vector<Variant> args;
    if (current.type != TOK_RPAREN)
    {
        pushArg(args);
        while (current.type == TOK_COMMA)
        {
            advance();
            pushArg(args);
        }
    }
    if (current.type != TOK_RPAREN)
    {
        if (g_exec) perr("missing ) in %s(...)\n", nm.c_str());
    }
    else advance();

    out = callBuiltin(nm, args);
    return true;
}

// a[st:en]：end 不含，负值从尾部算（Python 风格），越界自动夹紧
Variant Parser::sliceValue(const Variant &c, Variant st, bool hasSt, Variant en, bool hasEn, Variant sp, bool hasSp, std::string &err)
{
    err.clear();
    if (c.tag == Variant::TAG_ARRAY)
    {
        const ArrayT &src = arrOf(c);
        long long n = (long long)src.size();
        long long step = hasSp ? toInt(sp) : 1;
        if (step == 0)
        {
            err = trMsg("slice step cannot be 0", "切片步长不能是 0");
            return Variant(0LL);
        }
        long long s = hasSt ? normIdx(toInt(st), n) : (step > 0 ? 0 : n - 1);
        long long e = hasEn ? normIdx(toInt(en), n) : (step > 0 ? n : -1);
        if (step > 0)
        {
            if (s < 0) s = 0;
            if (e > n) e = n;
            if (e < s) e = s;
        }
        else
        {
            if (s >= n) s = n - 1;
            if (e < -1) e = -1;
        }
        ArrayT out;
        if (step > 0)
            for (long long i = s; i < e; i += step) out.push_back(src[i]);
        else
            for (long long i = s; i > e; i += step) out.push_back(src[i]);
        return Variant(out);
    }
    if (c.tag == Variant::TAG_STR)
    {
        const std::string &s0 = std::get<std::string>(c.data);
        long long n = utf8Len(s0);
        long long step = hasSp ? toInt(sp) : 1;
        if (step == 0)
        {
            err = trMsg("slice step cannot be 0", "切片步长不能是 0");
            return Variant(0LL);
        }
        long long s = hasSt ? normIdx(toInt(st), n) : (step > 0 ? 0 : n - 1);
        long long e = hasEn ? normIdx(toInt(en), n) : (step > 0 ? n : -1);
        if (step > 0)
        {
            if (s < 0) s = 0;
            if (e > n) e = n;
            if (e < s) e = s;
            if (step == 1) return Variant(utf8Substr(s0, s, e - s));
            std::string out2;
            for (long long i = s; i < e; i += step) out2 += utf8Substr(s0, i, 1);
            return Variant(out2);
        }
        if (s >= n) s = n - 1;
        if (e < -1) e = -1;
        std::string out;
        for (long long i = s; i > e; i += step) out += utf8Substr(s0, i, 1);
        return Variant(out);
    }
    err = trMsg("slice needs an array or a string", "切片只支持数组和字符串");
    return Variant(0LL);
}

// 实参：通常是一个表达式；写成 ...xs 就是把这个数组摊成多个实参
// （slots 是引用参数的可写槽，摊出来的实参没有槽，一律补 nullptr）
void Parser::pushArg(std::vector<Variant> &args, std::vector<Variant *> *slots)
{
    // a.map(_ * 2) / a.filter(_.ok)：实参里出现裸 `_`（外层又没声明同名变量）时，
    // 把整段实参包成一个 lambda —— 形参名就叫 `_`，body 里原样就能取到，不用改写 token。
    {
        bool hasUserUnder = false;
        for (auto &x : scope)
            if (x.name == "_") { hasUserUnder = true; break; }
        for (int f = (int)frames.size() - 1; f >= 0 && !hasUserUnder; f--)
            for (auto &x : frames[f])
                if (x.name == "_") { hasUserUnder = true; break; }
        if (!hasUserUnder)
        {
            Lexer::Snap snap = lex.snapshot();
            Token saveTok = current;
            std::vector<size_t> saves;
            for (size_t i = 0; i < lex.recFrames.size(); i++) saves.push_back(lex.recFrames[i]->size());
            std::vector<Token> seg;
            bool hasU = false;
            Token prev = current;
            int depth = 0;
            while (true)
            {
                if (current.type == TOK_EOF || current.type == TOK_ERROR) break;
                if (depth == 0 && (current.type == TOK_COMMA || current.type == TOK_RPAREN ||
                                   current.type == TOK_SEMI || current.type == TOK_RBRACE ||
                                   current.type == TOK_RBRACK || current.type == TOK_NEWLINE))
                    break;
                if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) depth++;
                else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                {
                    if (depth == 0) break;
                    depth--;
                }
                if (current.type == TOK_IDENT && current.strVal == "_" && prev.type != TOK_DOT) hasU = true;
                seg.push_back(current);
                prev = current;
                advance();
            }
            for (size_t i = 0; i < lex.recFrames.size() && i < saves.size(); i++) lex.recFrames[i]->resize(saves[i]);
            lex.restore(snap);
            current = saveTok;
            if (hasU && !seg.empty())
            {
                FuncDef fd;
                static int usSeq = 0;
                char nm[64];
                snprintf(nm, sizeof(nm), "__uslam%d", usSeq++);
                fd.name = nm;
                fd.params.push_back({TOK_LET, "_"});
                fd.paramNames.push_back("_");
                fd.paramTypeName.push_back("");
                fd.byRef.push_back(false);
                fd.hasDefault.push_back(false);
                fd.defaults.push_back(Variant(0LL));
                fd.defaultToks.push_back(std::vector<Token>{});
                Token rt;
                rt.type = TOK_RETURN;
                rt.strVal = "return";
                fd.body.push_back(rt);
                for (auto &t : seg) fd.body.push_back(t);
                Token nl2;
                nl2.type = TOK_NEWLINE;
                nl2.strVal = "\n";
                fd.body.push_back(nl2);
                auto capOne = [&](Var &x) {
                    if (fd.capBox.find(x.name) != fd.capBox.end()) return;
                    if (!x.box) x.box = std::make_shared<Variant>(x.val);
                    fd.capBox[x.name] = x.box;
                };
                for (int f = (int)frames.size() - 1; f >= 0; f--)
                    for (auto &x : frames[f]) capOne(x);
                for (auto &x : scope) capOne(x);
                funcs.push_back(fd);
                for (size_t i = 0; i < seg.size(); i++) advance();   // 正常走一遍，外层的录制也要吃到这些 token
                args.push_back(Variant::makeFunc(fd.name));
                if (slots) slots->push_back(nullptr);
                return;
            }
        }
    }
    if (current.type == TOK_ELLIPSIS)
    {
        advance();
        Variant v = parseExpr();
        if (slots && !slots->empty()) slots->pop_back();   // 调用方给 '...' 整体留的那个槽不要了
        if (!g_exec)
        {
            if (slots) slots->push_back(nullptr);
            return;
        }
        int cnt = 0;
        if (v.tag == Variant::TAG_ARRAY)
        {
            for (auto &x : arrOf(v)) { args.push_back(x); cnt++; }
        }
        else
        {
            args.push_back(v);
            cnt = 1;
        }
        if (slots)
            for (int i = 0; i < cnt; i++) slots->push_back(nullptr);
        return;
    }
    args.push_back(parseExpr());
}

// 解构模式：名字 / [子模式, ...] / {"key": 子模式, 名字, ...]
bool Parser::parseDestrPat(DestrPat &p)
{
    if (current.type == TOK_IDENT)
    {
        p.kind = 0;
        p.name = current.strVal;
        advance();
        return true;
    }
    if (current.type == TOK_LBRACK)
    {
        p.kind = 1;
        advance();
        while (current.type != TOK_RBRACK && current.type != TOK_EOF)
        {
            if (current.type == TOK_COMMA) { advance(); continue; }
            DestrPat sub;
            if (!parseDestrPat(sub)) return false;
            p.items.push_back(sub);
        }
        if (current.type == TOK_RBRACK) advance();
        else { perr("destructuring pattern missing ]\n"); return false; }
        return true;
    }
    if (current.type == TOK_LBRACE)
    {
        p.kind = 2;
        advance();
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            if (current.type == TOK_COMMA) { advance(); continue; }
            if (current.type == TOK_STRING)
            {
                std::string key = current.strVal;
                advance();
                if (current.type != TOK_COLON)
                {
                    perr("dict destructuring needs ':' after key\n");
                    return false;
                }
                advance();
                DestrPat sub;
                if (!parseDestrPat(sub)) return false;
                p.pairs.push_back({key, sub});
                continue;
            }
            if (current.type == TOK_IDENT)
            {
                std::string key = current.strVal;
                advance();
                if (current.type == TOK_COLON)
                {
                    advance();
                    DestrPat sub;
                    if (!parseDestrPat(sub)) return false;
                    p.pairs.push_back({key, sub});
                }
                else
                {
                    DestrPat sub;
                    sub.kind = 0;
                    sub.name = key;
                    p.pairs.push_back({key, sub});
                }
                continue;
            }
            perr("bad destructuring pattern\n");
            return false;
        }
        if (current.type == TOK_RBRACE) advance();
        else { perr("destructuring pattern missing }\n"); return false; }
        return true;
    }
    perr("bad destructuring pattern\n");
    return false;
}

void Parser::bindDestrPat(const DestrPat &p, const Variant &src)
{
    if (p.kind == 0)
    {
        declareLocal(p.name, src);
        return;
    }
    if (p.kind == 1)
    {
        ArrayT none;
        const ArrayT *arr = (src.tag == Variant::TAG_ARRAY) ? &arrOf(src) : &none;
        for (size_t i = 0; i < p.items.size(); i++)
            bindDestrPat(p.items[i], (i < arr->size()) ? (*arr)[i] : Variant::makeNull());
        return;
    }
    DictT noDict;
    const DictT *dd = (src.tag == Variant::TAG_DICT) ? &dictOf(src) : &noDict;
    // {a, b} 对数组也当位置解构（{3, 4} 是数组字面量），对字典才按键名取
    if (src.tag == Variant::TAG_ARRAY)
    {
        const ArrayT &arr = arrOf(src);
        for (size_t i = 0; i < p.pairs.size(); i++)
            bindDestrPat(p.pairs[i].second, (i < arr.size()) ? arr[i] : Variant::makeNull());
        return;
    }
    // {name, age} = p：类/结构体实例按字段名取
    if (src.tag == Variant::TAG_OBJ)
    {
        Variant tmp = src;
        for (auto &kv : p.pairs)
        {
            Variant *fp = elemRef(&tmp, Variant(kv.first), false);
            bindDestrPat(kv.second, fp ? *fp : Variant::makeNull());
        }
        return;
    }
    for (auto &kv : p.pairs)
    {
        auto it = dd->find(kv.first);
        bindDestrPat(kv.second, (it != dd->end()) ? it->second : Variant::makeNull());
    }
}

// 赋值侧解构：{a, b} = xs / [a, [b, c]] = xs —— 写到已有变量（未声明就报错）
void Parser::bindDestrPatAt(const DestrPat &p, const Variant &src)
{
    if (p.kind == 0)
    {
        Variant *slot = getVar(p.name);
        if (!slot)
        {
            if (g_exec) perr("undefined var %s (declare it first, e.g. int %s = 0)\n",
                             p.name.c_str(), p.name.c_str());
            return;
        }
        if (g_exec) *slot = src;
        return;
    }
    if (p.kind == 1)
    {
        ArrayT none;
        const ArrayT *arr = (src.tag == Variant::TAG_ARRAY) ? &arrOf(src) : &none;
        for (size_t i = 0; i < p.items.size(); i++)
            bindDestrPatAt(p.items[i], (i < arr->size()) ? (*arr)[i] : Variant::makeNull());
        return;
    }
    DictT noDict;
    const DictT *dd = (src.tag == Variant::TAG_DICT) ? &dictOf(src) : &noDict;
    if (src.tag == Variant::TAG_ARRAY)
    {
        const ArrayT &arr = arrOf(src);
        for (size_t i = 0; i < p.pairs.size(); i++)
            bindDestrPatAt(p.pairs[i].second, (i < arr.size()) ? arr[i] : Variant::makeNull());
        return;
    }
    // {name, age} = p：类/结构体实例按字段名取
    if (src.tag == Variant::TAG_OBJ)
    {
        Variant tmp = src;
        for (auto &kv : p.pairs)
        {
            Variant *fp = elemRef(&tmp, Variant(kv.first), false);
            bindDestrPatAt(kv.second, fp ? *fp : Variant::makeNull());
        }
        return;
    }
    for (auto &kv : p.pairs)
    {
        auto it = dd->find(kv.first);
        bindDestrPatAt(kv.second, (it != dd->end()) ? it->second : Variant::makeNull());
    }
}

// 单元后面可以接任意多个 [index]，支持 arr[0]、arr[1][2]
Variant Parser::parsePrimary()
{
    // await expr：等异步结果（值是任务句柄就真等子进程，否则原样返回）
    if (current.type == TOK_IDENT && current.strVal == "await")
    {
        advance();
        Variant v = parsePrimary();   // 后面那串（含调用、下标链）照常解析
        if (v.tag == Variant::TAG_DICT)
        {
            DictT &d = dictOf(v);
            auto it = d.find("__task__");
            if (it != d.end() && it->second.tag == Variant::TAG_INT)
                return asyncAwait((int)std::get<long long>(it->second.data));
        }
        return v;
    }
    // match 表达式：match x { 1: "one"; 2, 3: "few"; default: "many" }
    if (current.type == TOK_IDENT && current.strVal == "match") return parseMatch();

    // try 表达式：var x = try { panic("x") } catch e { 2 }
    if (current.type == TOK_TRY) return parsePostfix(parseTryExpr());

    // 箭头函数：(x) => x * 2 / x => x * 2 / (a, b) => { ... }
    if (current.type == TOK_LPAREN || current.type == TOK_IDENT)
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        bool arrow = false;
        if (current.type == TOK_LPAREN)
        {
            int d = 0;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LPAREN) d++;
                else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                advance();
            }
            arrow = (current.type == TOK_FATARROW);
        }
        else
        {
            advance();
            arrow = (current.type == TOK_FATARROW);
        }
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (arrow) return parsePostfix(parseArrowFunc());
    }

    // 前缀 ++i / --i：先加减，再取（加完之后）的值
    if (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS)
    {
        bool plus = (current.type == TOK_PLUSPLUS);
        advance();
        if (current.type != TOK_IDENT)
        {
            if (g_exec) perr("need a variable after '%s'\n", plus ? "++" : "--");
            return Variant(0LL);
        }
        std::string nm = current.strVal;
        advance();
        Variant *base = findVarRef(nm);
        if (!base)
        {
            if (g_exec) perr("undefined var %s\n", nm.c_str());
            return Variant(0LL);
        }
        Var *entry = findVarEntry(nm);
        if (entry && entry->isConst && g_exec)
        {
            perr("%s is const\n", nm.c_str());
            return Variant(0LL);
        }
        Variant *target = base;
        if (current.type == TOK_LBRACK)
        {
            advance();
            Variant idxV = parseExpr();
            if (current.type != TOK_RBRACK)
            {
                perr("missing ]\n");
                return Variant(0LL);
            }
            advance();
            target = elemRef(base, idxV, true);
            if (!target)
            {
                if (g_exec) perr("%s: no element for index %s\n", nm.c_str(), toStr(idxV).c_str());
                return Variant(0LL);
            }
        }
        else if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            advance();
            if (current.type != TOK_IDENT)
            {
                perr("need a field name after '.'\n");
                return Variant(0LL);
            }
            std::string fn = current.strVal;
            advance();
            target = elemRef(base, Variant(fn), true);
            if (!target)
            {
                if (g_exec) perr("%s.%s is not a field\n", nm.c_str(), fn.c_str());
                return Variant(0LL);
            }
        }
        if (g_exec)
        {
            Variant nv = plus ? opAdd(*target, Variant(1LL)) : opSub(*target, Variant(1LL));
            *target = (target->tag == Variant::TAG_CHR) ? makeChr(nv) : nv;
        }
        return parsePostfix(*target);
    }

    // super.m(...)：在当前类的父类链上调方法，作用在同一个 this 上
    if (current.type == TOK_IDENT && current.strVal == "super")
    {
        Variant sup(0LL);
        if (trySuperCall(sup)) return parsePostfix(sup);
    }

    Variant bt(0LL);
    // 后面的字符一眼能看出来时只走必要的那条探测：以前每个标识符都把四条全试一遍，
    // 失败路径上的快照 / 录制回滚是循环里最大的一笔固定开销。
    // static 必须有 '.'，构造 / 内置 / 用户函数必须有 '('（泛型构造和泛型函数还能是 '<'）。
    int __pk = lex.peekSigChar();
    bool __any = (__pk == 0 || __pk == '(' || __pk == '<' || __pk == '.');
    if (__any)
    {
        // 静态调用也认泛型实参：Maker<int>.make(9) 的 '<' 后面还是静态调用
        if ((__pk == 0 || __pk == '.' || __pk == '<') && tryStaticCall(bt)) return parsePostfix(bt);   // Counter.make(3)
        // 构造也认「限定名」：m.Point(1, 2) 要先由 tryStructInit 扫过模块前缀，所以 '.' 不能跳
        if ((__pk == 0 || __pk == '(' || __pk == '<' || __pk == '.') && tryStructInit(bt)) return parsePostfix(bt);   // Point(1, 2)
        if ((__pk == 0 || __pk == '(') && tryBuiltin(bt)) return parsePostfix(bt);      // len / substr / upper ...
        if ((__pk == 0 || __pk == '(' || __pk == '<') && tryCallFunc(bt)) return parsePostfix(bt);      // 用户函数
    }
    // 变量（含下标）单独走一条路：这样 a++ / a-- 能直接改左值，并返回「加之前」的值
    if (current.type == TOK_IDENT)
    {
        std::string name = current.strVal;
        int nameLine = current.line, nameCol = current.col;   // 报错时插入符要指到名字本身
        advance();
        Variant *slot = findVarRef(name);
        Var *entry = findVarEntry(name);

        std::vector<Variant> path;
        while (current.type == TOK_LBRACK || current.type == TOK_SAFELBRACK)
        {
            if (current.type == TOK_SAFELBRACK)
            {
                // a?[k]：基变量是 null 就整段跳过，给 null
                Variant *base0 = slot;
                for (size_t k = 0; k < path.size() && base0; k++) base0 = elemRef(base0, path[k], false);
                if (g_exec && (!base0 || base0->tag == Variant::TAG_NULL))
                {
                    int depth = 0;
                    advance();
                    while (current.type != TOK_EOF)
                    {
                        if (current.type == TOK_LBRACK || current.type == TOK_LPAREN || current.type == TOK_LBRACE) depth++;
                        else if (current.type == TOK_RBRACK || current.type == TOK_RPAREN || current.type == TOK_RBRACE)
                        {
                            if (depth == 0) { advance(); break; }
                            depth--;
                        }
                        advance();
                    }
                    return parsePostfix(Variant::makeNull(), nullptr, true);
                }
                current.type = TOK_LBRACK;
            }
            advance();
            // 切片：a[1:3] / a[:3] / a[1:] / a[:] / a[..]（.. 和 : 一样是全切片写法）
            bool hasSt = true;
            Variant stV(0LL);
            if (current.type == TOK_COLON || current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ) hasSt = false;
            else stV = parseExpr(false);   // 关掉区间层：a[1..3] 里的 .. 是切片分隔符，不是 a..b 区间

            if (hasSt && current.type == TOK_COMMA)
            {
                // a[0, 1]：多参下标，快速路径交给 operator[]
                std::vector<Variant> args{stV};
                while (current.type == TOK_COMMA)
                {
                    advance();
                    args.push_back(parseExpr());
                }
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ]\n");
                    return Variant(0LL);
                }
                advance();
                if (!g_exec) return parsePostfix(Variant(0LL));
                Variant base(0LL);
                bool okBase = (slot != nullptr);
                if (okBase)
                {
                    Variant *t = slot;
                    for (size_t k = 0; k < path.size(); k++)
                    {
                        Variant *nx = elemRef(t, path[k], false);
                        if (!nx) { okBase = false; break; }
                        t = nx;
                    }
                    if (okBase) base = *t;
                }
                if (okBase)
                {
                    Variant opOut;
                    if (trySubscriptCall("[]", base, args, opOut)) return parsePostfix(slotValue(opOut));
                }
                perr("multi-arg subscript needs operator[]\n");
                return Variant(0LL);
            }

            const bool inclEnd = (current.type == TOK_DOTDOTEQ);   // a[1..=3]：右端闭合
            if (current.type == TOK_COLON || current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
            {
                advance();
                bool hasEn = false;
                Variant enV(0LL);
                if (current.type != TOK_RBRACK && current.type != TOK_COLON)
                {
                    enV = parseExpr();
                    hasEn = true;
                }
                // 步长：a[0:6:2] / a[::-1] / a[::2]（第三段空着就是 1）
                bool hasSp = false;
                Variant spV(1LL);
                if (current.type == TOK_COLON)
                {
                    advance();
                    if (current.type != TOK_RBRACK)
                    {
                        spV = parseExpr();
                        hasSp = true;
                    }
                }
                // ..= 闭区间：正步长 end+1，负步长 end-1
                if (inclEnd && hasEn)
                {
                    bool negStep = false;
                    if (hasSp && spV.tag == Variant::TAG_INT && std::get<long long>(spV.data) < 0) negStep = true;
                    if (hasSp && spV.tag == Variant::TAG_FLOAT && std::get<double>(spV.data) < 0.0) negStep = true;
                    enV = negStep ? opSub(enV, Variant(1LL)) : opAdd(enV, Variant(1LL));
                }
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ] after slice\n");
                    return Variant(0LL);
                }
                advance();

                Variant container(0LL);
                bool bad = false;
                if (slot)
                {
                    Variant *t = slot;
                    for (size_t k = 0; k < path.size(); k++)
                    {
                        Variant *nx = elemRef(t, path[k], false);
                        if (!nx) { bad = true; break; }
                        t = nx;
                    }
                    if (!bad) container = *t;
                }
                std::string err;
                Variant sv = sliceValue(container, stV, hasSt, enV, hasEn, spV, hasSp, err);
                if (!err.empty())
                {
                    if (g_exec)
                    {
                        perr("%s: %s\n", name.c_str(), err.c_str());
                        return Variant(0LL);
                    }
                    // 录制阶段（变量还不存在）：照样把后面的 .method() / [i] 吃干净
                    return parsePostfix(Variant(0LL));
                }
                return parsePostfix(sv);   // 切出来的值还能接着 .method()
            }

            if (current.type != TOK_RBRACK)
            {
                perr("missing ]\n");
                return Variant(0LL);
            }
            advance();
            // 类/字典定义了 operator[](基, 下标)：这一级由它接手，剩下的后缀交给 parsePostfix
            if (g_exec && slot)
            {
                Variant base;
                bool okBase = true;
                Variant *t = slot;
                for (size_t k = 0; k < path.size(); k++)
                {
                    Variant *nx = elemRef(t, path[k], false);
                    if (!nx) { okBase = false; break; }
                    t = nx;
                }
                if (okBase)
                {
                    base = *t;
                    std::vector<Variant> oa{stV};
                    Variant opOut;
                    if (trySubscriptCall("[]", base, oa, opOut)) return parsePostfix(slotValue(opOut));
                }
            }
            path.push_back(stV);
        }

        bool isInc = (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS);
        bool plus = (current.type == TOK_PLUSPLUS);
        if (isInc)
        {
            if (entry && entry->isConst && g_exec) { perr("%s is const\n", name.c_str()); return Variant(0LL); }
            advance();
        }

        // 定位左值：前面几级必须是数组，最后一级可以是数组元素，也可以是字符串里的字符
        if (!slot)
        {
            // 泛型类名：Box<int>.count → 先按实参造出具体类，name 换成全名
            if (findStruct(name) && current.type == TOK_LT)
            {
                std::vector<std::string> ta;
                if (scanExplicitTypeArgs(ta))
                {
                    const StructDef *tpl = findStruct(name);
                    if (tpl && !tpl->typeParams.empty() && ta.size() == tpl->typeParams.size())
                        name = instantiateStruct(*tpl, ta)->name;
                }
            }
            // 类名.静态字段：A.count
            if (findStruct(name) && current.type == TOK_DOT)
            {
                Lexer::Snap s3 = lex.snapshot();
                Token tk3 = current;
                markRecord();
                advance();
                bool got = false;
                Variant sv(0LL);
                if (current.type == TOK_IDENT)
                {
                    std::string key = name + "." + current.strVal;
                    auto it = g_statics.find(key);
                    if (it != g_statics.end())
                    {
                        advance();
                        sv = it->second;
                        got = true;
                    }
                }
                if (got) return parsePostfix(sv);
                lex.restore(s3);
                current = tk3;
                rollbackRecord();
            }

            // 不是变量，但可能是函数名：当值传给 .map / .filter 这种要回调的地方
            if (isFuncName(name))
                return parsePostfix(Variant::makeFunc(name));
            if (!g_aliases.empty())
            {
                std::string al = resolveAliasName(name);
                if (al != name && isFuncName(al)) return parsePostfix(Variant::makeFunc(al));
            }

            // 录制期常见：方法体里构造泛型类，而类还没注册进 structs（Box<T>(x)）
            if (!g_exec && current.type == TOK_LT)
            {
                Lexer::Snap s5 = lex.snapshot();
                Token tk5 = current;
                markRecord();
                std::vector<std::string> ta;
                if (scanExplicitTypeArgs(ta) && current.type == TOK_LPAREN)
                {
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA)
                        {
                            advance();
                            parseExpr();
                        }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    return parsePostfix(Variant::makeNull());
                }
                lex.restore(s5);
                current = tk5;
                rollbackRecord();
            }

            // 录制期常见：方法体里构造 Point(...)，而类还没注册进 structs
            if (!g_exec && current.type == TOK_LPAREN)
            {
                advance();
                if (current.type != TOK_RPAREN)
                {
                    parseExpr();
                    while (current.type == TOK_COMMA)
                    {
                        advance();
                        parseExpr();
                    }
                }
                if (current.type == TOK_RPAREN) advance();
                return parsePostfix(Variant::makeNull());
            }

            // 变量还没定义（录制方法体时的 this.xxx 就是这种情况）：
            // .方法(...) 要把语法吃干净，.字段 就当读到 null
            if (current.type == TOK_DOT)
            {
                Lexer::Snap snap2 = lex.snapshot();
                Token save2 = current;
                markRecord();
                advance();
                bool isCall = false;
                if (current.type == TOK_IDENT)
                {
                    advance();
                    isCall = (current.type == TOK_LPAREN);
                }
                lex.restore(snap2);
                current = save2;
                rollbackRecord();

                if (!isCall) return parsePostfix(Variant::makeNull(), nullptr, true);

                Variant dummy(0LL);
                advance();
                if (current.type != TOK_IDENT)
                {
                    perr("need a method name after '.'\n");
                    return Variant(0LL);
                }
                bool savedExec = g_exec;
                g_exec = false;
                Variant r = parseMethodCall(&dummy);
                g_exec = savedExec;
                return r;
            }

            if (g_exec)
            {
                g_errLine = nameLine;
                g_errCol = nameCol;
                perr("undefined var %s\n", name.c_str());
                return parsePostfix(Variant(0LL));
            }
            // 预扫阶段变量还没有：下标 / 后缀照样吃掉，别把 ']' '!' '?' 留在流里
            g_checkUnknown = true;   // 这次求值碰到未知名字，调用方的形状校验别当真
            return parsePostfix(Variant(0LL));
        }

        // 逐级钻进去：数组按整数下标、字典按字符串键，最后一级留给取值/方法/自增
        for (int k = 0; k + 1 < (int)path.size(); k++)
        {
            Variant *nx = elemRef(slot, path[k], false);
            if (!nx)
            {
                if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path[k]).c_str());
                return parsePostfix(Variant(0LL));
            }
            slot = nx;
        }

        // 方法调用 or 字段读：a.push(x) / p.x / d.k
        if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            bool safe = (current.type == TOK_SAFEDOT);
            Variant *target = slot;
            if (!path.empty())
            {
                target = elemRef(slot, path.back(), false);
                if (!target)
                {
                    if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path.back()).c_str());
                    return Variant(0LL);
                }
            }
            if (safe && target && target->tag == Variant::TAG_NULL)
            {
                // o?.x / o?.m(...) / f?.(...)：左边是 null 就整段跳过，实参不求值
                advance();
                if (current.type == TOK_LPAREN)
                {
                    bool savedE = g_exec;
                    g_exec = false;
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA) { advance(); parseExpr(); }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    else perr("missing ) in ?. call\n");
                    g_exec = savedE;
                    return parsePostfix(Variant::makeNull(), nullptr, true);
                }
                if (current.type == TOK_IDENT) advance();
                else { perr("need a field or method name after '?.'\n"); return Variant(0LL); }
                if (current.type == TOK_LPAREN)
                {
                    bool savedE = g_exec;
                    g_exec = false;
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA) { advance(); parseExpr(); }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    else perr("missing ) in ?. call\n");
                    g_exec = savedE;
                }
                return parsePostfix(Variant::makeNull(), nullptr, true);
            }
            advance();   // 吃掉 '.' / '?.'
            if (safe && current.type == TOK_LPAREN)
            {
                // f?.(...)：左边不是 null，按普通函数值调用走（parsePostfix 里的 '(' 分支）
                return parsePostfix(*target, target);
            }
            // 数组 / 元组的点号下标：t.0 t.1 t.0.2（和 parsePostfix 主循环里的那条同义）
            if (current.type == TOK_NUMBER && target && target->tag == Variant::TAG_ARRAY)
            {
                long long idx = current.hasInt ? current.intVal : (long long)current.numberVal;
                advance();
                Variant *slot = elemRef(target, Variant(idx), false);
                if (!slot)
                {
                    if (g_exec) perr("%s has no element %lld\n", target->isTuple ? "tuple" : "array", idx);
                    return Variant::makeNull();
                }
                return parsePostfix(*slot);
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a method name after '.'\n");
                return Variant(0LL);
            }
            // 后面是 '(' 就是方法调用，否则当字段读（结构体字段 / 字典键）
            Lexer::Snap snap = lex.snapshot();
            Token saveTok = current;
            markRecord();
            std::string fname = current.strVal;
            advance();
            if (current.type == TOK_LPAREN || current.type == TOK_SAFECALL)
            {
                lex.restore(snap);
                current = saveTok;
                rollbackRecord();
                return parseMethodCall(target, target);   // parseMethodCall 自己会吃掉名字和 '('
            }
            if (target && target->tag == Variant::TAG_OBJ && g_exec &&
                objRef(target).fields.find(fname) == objRef(target).fields.end())
            {
                // func get y()：o.y 就是调用 getter
                std::string cls0 = objRef(target).type;
                std::string own0;
                std::vector<Variant> noArgs0;
                const MethodDef *pm0 = findMethodOverload(cls0, fname, noArgs0, &own0);
                if (pm0 && pm0->isGetter)
                {
                    std::vector<Variant> noArgs;
                    bool okm = false;
                    Variant r = callMethodOn(cls0, fname, target, noArgs, okm);
                    if (!okm && g_exec) perr("%s has no getter %s\n", cls0.c_str(), fname.c_str());
                    g_methodCall = true;
                    return parsePostfix(r);
                }
                // o.add（后面没有括号，且不是字段）：把方法绑上 this，当值用
                std::string cls = objRef(target).type;
                std::string owner;
                if (findMethodByName(cls, fname, &owner))
                {
                    // 记住根变量名 + 路径，调用时取回真身，字段改动才能写回
                    std::string key = makeBoundKey(cls, fname, *target, name, path);
                    return parsePostfix(Variant::makeFunc(key));
                }
            }
            Variant *fv = elemRef(target, Variant(fname), false);
            if (!fv && g_exec && target && target->tag == Variant::TAG_OBJ &&
                !classHasField(objRef(target).type, fname))
            {
                // 类里没声明过、对象上也没有：打错字段名直接报错（不再是静默 null）
                perr("%s.%s is not a field\n", objRef(target).type.c_str(), fname.c_str());
            }
            Variant res = fv ? *fv : Variant::makeNull();
            return parsePostfix(res, fv);   // 带上字段槽，a.b.push(x) 才改得到原字段
        }

        Variant old(0LL);
        bool isStrIdx = false;
        long long strIdx = 0;
        if (path.empty())
        {
            old = *slot;
        }
        else if (slot->tag == Variant::TAG_STR)
        {
            std::string &s = std::get<std::string>(slot->data);
            strIdx = normIdx(toInt(path.back()), (long long)utf8Len(s));
            if (strIdx < 0 || strIdx >= (long long)utf8Len(s))
            {
                if (g_exec) perr("index %lld out of range (size %d)\n", toInt(path.back()), utf8Len(s));
                return Variant(0LL);
            }
            old = utf8AtVariant(s, strIdx);
            isStrIdx = true;
        }
        else
        {
            // func [] / operator[] 命中就交给它（obj[0] 这种自定义下标）
            if (g_exec)
            {
                std::vector<Variant> oa{path.back()};
                Variant opOut;
                if (trySubscriptCall("[]", *slot, oa, opOut)) return parsePostfix(slotValue(opOut));
            }
            Variant *nx = elemRef(slot, path.back(), false);
            if (nx) old = *nx;
            else if (slot->tag == Variant::TAG_DICT || slot->tag == Variant::TAG_OBJ)
                old = Variant::makeNull();   // 字典缺键 / 结构体缺字段给 null
            else
            {
                if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path.back()).c_str());
                return Variant(0LL);
            }
        }

        if (isInc && g_exec)
        {
            Variant nv = plus ? opAdd(old, Variant(1LL)) : opSub(old, Variant(1LL));
            if (path.empty()) *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(nv) : nv;
            else if (isStrIdx) utf8Set(std::get<std::string>(slot->data), strIdx, toCharString(nv));
            else
            {
                // v[i]++：写版本 → 返回 ptr 的槽 → 内建槽
                std::vector<Variant> sa{path.back(), nv};
                Variant sink;
                bool wrote = trySubscriptCall("[]", *slot, sa, sink);
                if (!wrote)
                {
                    std::vector<Variant> ra{path.back()};
                    Variant pv2;
                    if (trySubscriptCall("[]", *slot, ra, pv2) && pv2.tag == Variant::TAG_PTR)
                        wrote = ptrWrite(pv2, nv, true);
                }
                if (!wrote && slot->tag == Variant::TAG_OBJ)
                {
                    std::string ocls = objRef(slot).type;
                    std::string own0;
                    std::vector<Variant> probeR{path.back()};
                    if (findMethodOverload(ocls, "[]", probeR, &own0))
                    {
                        perr("%s: operator[] has no write form, add func [](idx, value)\n", ocls.c_str());
                        return Variant(0LL);
                    }
                }
                if (!wrote)
                {
                    Variant *nx = elemRef(slot, path.back(), true);
                    if (nx) *nx = nv;
                }
            }
        }
        // 函数值直接调用：g(1) 里的 g
        if (old.tag == Variant::TAG_FUNC && current.type == TOK_LPAREN)
        {
            bool ok2 = false;
            Variant r = invokeFuncValue(old, ok2);
            if (ok2) return parsePostfix(r);
        }
        return parsePostfix(old);   // 先用再加：表达式取的是加/减之前的值
    }

    Variant v = parseAtom();
    return parsePostfix(v);
}

// 值后面接 [i] / .method(...)，可以连着写
Variant Parser::parsePostfix(Variant v, Variant *root, bool safeInit)
{
    // 安全链短路后把剩下的后缀统统吃掉：o?.a[0].b.c(x) / a?[i][j].k —— 一律 null，
    // 下标表达式和实参一概不求值（和 ?. 对 null 的语义一致）
    auto skipSafeTail = [&]() {
        while (true)
        {
            if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
            {
                advance();
                if (current.type != TOK_IDENT) return;
                advance();
                continue;
            }
            if (current.type == TOK_SAFECALL)
            {
                // ?( 的 '(' 在词法阶段就被吃掉了，advance() 之后直接就是实参或 ')'
                advance();
                int dc = 0;
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) dc++;
                    else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                    {
                        dc--;
                        if (dc < 0) { advance(); break; }
                    }
                    advance();
                }
                continue;
            }
            if (current.type != TOK_LPAREN && current.type != TOK_LBRACK &&
                current.type != TOK_SAFELBRACK)
                return;
            int depth = 0;
            advance();   // 吃掉开括号
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LBRACK || current.type == TOK_LPAREN || current.type == TOK_LBRACE) depth++;
                else if (current.type == TOK_RBRACK || current.type == TOK_RPAREN || current.type == TOK_RBRACE)
                {
                    depth--;
                    if (depth < 0) { advance(); break; }
                }
                advance();
            }
        }
    };
    bool safeChain = safeInit;   // 走过 ?. / ?[ 就是安全链，链中出 null 后面一律短路
    while (true)
    {
        // expr?：值为 null 就当场从这个函数返回（错误传播）；非 null 原样往下走
        // 要和三元 a ? b : c 区分：? 后面跟的是表达式开头 → 三元，否则是后缀
        if (current.type == TOK_QUESTION)
        {
            Lexer::Snap sQ = lex.snapshot();
            Token tQ = current;
            markRecord();
            advance();
            TokenType nt = current.type;
            bool exprStart = (nt == TOK_IDENT || nt == TOK_NUMBER || nt == TOK_STRING ||
                              nt == TOK_CHR || nt == TOK_LPAREN || nt == TOK_LBRACK || nt == TOK_LBRACE ||
                              nt == TOK_NOT || nt == TOK_MINUS || nt == TOK_PLUS || nt == TOK_TILDE ||
                              nt == TOK_FUNC || nt == TOK_IF || nt == TOK_SWITCH || nt == TOK_TRY ||
                              nt == TOK_THROW || nt == TOK_NULL || nt == TOK_COLON);   // ?: 是 elvis
            lex.restore(sQ);
            current = tQ;
            rollbackRecord();
            if (!exprStart)
            {
                advance();   // 吃掉 ?
                if (v.tag == Variant::TAG_NULL)
                {
                    if (g_funcDepth == 0)
                    {
                        perr("'?' (null propagation) can only be used inside a function\n");
                        return v;
                    }
                    g_retVal = v;
                    g_flow = FLOW_RETURN;
                }
                continue;
            }
        }
        // expr!：非空断言 —— null 就报错，非 null 原样往下走（链式用：m!.len()）
        if (current.type == TOK_NOT)
        {
            advance();
            if (v.tag == Variant::TAG_NULL)
            {
                perr("null value on '!' (non-null assertion)\n");
                return v;
            }
            continue;
        }
        // 安全链中段炸出 null（o?.a.b 里 a 是 null）：后面 . [ ( 全不吃，直接给 null
        if (safeChain && v.tag == Variant::TAG_NULL &&
            (current.type == TOK_DOT || current.type == TOK_SAFEDOT || current.type == TOK_LBRACK ||
             current.type == TOK_LPAREN || current.type == TOK_SAFELBRACK || current.type == TOK_SAFECALL))
        {
            skipSafeTail();
            return v;
        }
        // 非破坏更新：p with { x = 9 }（对象）/ d with {"k": v}（字典）
        // 复制一份再改，原来的变量不动——「改一个字段、其余照旧」不用手写一堆赋值
        if (current.type == TOK_IDENT && current.strVal == "with" &&
            (v.tag == Variant::TAG_OBJ || v.tag == Variant::TAG_DICT))
        {
            advance();
            if (current.type != TOK_LBRACE)
            {
                perr("need '{' after with\n");
                return v;
            }
            advance();
            bool isObj = (v.tag == Variant::TAG_OBJ);
            DictT nf;
            if (isObj) nf = objRef(v).fields;   // 浅拷贝字段表（数组/字典字段仍是共享引用）
            else nf = dictOf(v);
            while (current.type != TOK_RBRACE && current.type != TOK_EOF)
            {
                skipNewlines();
                if (current.type == TOK_RBRACE) break;
                std::string key;
                if (current.type == TOK_IDENT) { key = current.strVal; advance(); }
                else if (current.type == TOK_STRING) { key = current.strVal; advance(); }
                else
                {
                    perr("need a field name or key inside with\n");
                    break;
                }
                if (current.type == TOK_EQ) advance();
                else if (current.type == TOK_COLON) advance();
                else
                {
                    perr("need = or ':' after %s in with\n", key.c_str());
                    break;
                }
                Variant nv2 = parseExpr();
                if (isObj && nf.find(key) == nf.end())
                {
                    perr("%s.%s is not a field\n", objRef(v).type.c_str(), key.c_str());
                    break;
                }
                nf[key] = nv2;
                skipNewlines();
                if (current.type == TOK_COMMA) advance();
            }
            if (current.type != TOK_RBRACE) perr("missing } in with\n");
            else advance();
            if (isObj)
            {
                ObjT o = objRef(v);
                o.fields = std::move(nf);
                v = Variant(std::move(o));
            }
            else v = Variant::makeDict(std::move(nf));
            continue;
        }
        // f?()：f 是 null 就整个调用跳过、给 null；否则照常调
        if (current.type == TOK_SAFECALL)
        {
            safeChain = true;
            advance();                       // ?( 里的 '(' 已被词法吃掉，这里直接到实参或 ')'
            if (v.tag == Variant::TAG_NULL)
            {
                int depth = 0;
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) depth++;
                    else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                    {
                        depth--;
                        if (depth < 0) { advance(); break; }
                    }
                    advance();
                }
                skipSafeTail();
                continue;
            }
            if (v.tag != Variant::TAG_FUNC)
            {
                perr("?() needs a function value\n");
                return v;
            }
            std::vector<Variant> sargs;
            if (current.type != TOK_RPAREN)
            {
                pushArg(sargs);
                while (current.type == TOK_COMMA)
                {
                    advance();
                    if (isListCloseTok(current.type)) break;
                    pushArg(sargs);
                }
            }
            if (current.type != TOK_RPAREN)
            {
                perr("missing ) in ?() call\n");
                return Variant(0LL);
            }
            advance();
            bool okc = false;
            Variant r = invokeFuncValueArgs(v, sargs, okc);
            if (!okc)
            {
                perr("?() call failed\n");
                return Variant(0LL);
            }
            v = r;
            continue;
        }
        if (current.type == TOK_LPAREN && v.tag == Variant::TAG_FUNC)
        {
            bool ok2 = false;
            Variant r = invokeFuncValue(v, ok2);
            if (ok2) { v = r; continue; }
        }
        // func () / operator()：对象当函数用 a(1)
        bool hasCallOp = g_exec && (v.tag == Variant::TAG_OBJ || hasUserOp("()"));
        if (current.type == TOK_LPAREN && v.tag != Variant::TAG_FUNC && hasCallOp)
        {
            advance();
            std::vector<Variant> oa;
            if (current.type != TOK_RPAREN)
            {
                pushArg(oa);
                while (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; pushArg(oa); }
            }
            if (current.type != TOK_RPAREN)
            {
                perr("missing ) in call\n");
                return Variant(0LL);
            }
            advance();
            Variant opOut;
            if (trySubscriptCall("()", v, oa, opOut)) { v = opOut; continue; }
            perr("no operator() matches this call\n");
            return Variant(0LL);
        }
        if (current.type == TOK_SAFELBRACK)
        {
            // a?[i]：a 是 null 就整个下标跳过，给 null；否则按普通下标走
            safeChain = true;
            if (v.tag == Variant::TAG_NULL)
            {
                int depth = 0;
                advance();   // '?['
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LBRACK || current.type == TOK_LPAREN || current.type == TOK_LBRACE) depth++;
                    else if (current.type == TOK_RBRACK || current.type == TOK_RPAREN || current.type == TOK_RBRACE)
                    {
                        if (depth == 0) { advance(); break; }
                        depth--;
                    }
                    advance();
                }
                skipSafeTail();   // a?[i][j].k 后面的后缀同样短路成 null
                continue;
            }
            current.type = TOK_LBRACK;
        }
        if (current.type == TOK_LBRACK)
        {
            advance();
            bool hasSt = true;
            std::vector<Variant> multi;   // v[a, b]：多参下标，只有 operator[] 接得住
            Variant idxV(0LL);
            if (current.type == TOK_COLON || current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ) hasSt = false;
            else
            {
                idxV = parseExpr(false);   // 同理：v[1..3] 的 .. 是切片分隔符
                while (current.type == TOK_COMMA)
                {
                    advance();
                    multi.push_back(idxV);
                    idxV = parseExpr(false);
                }
            }
            if (!multi.empty())
            {
                multi.push_back(idxV);
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ]\n");
                    return Variant(0LL);
                }
                advance();
                if (!g_exec) { v = Variant(0LL); continue; }
                Variant opOut;
                if (trySubscriptCall("[]", v, multi, opOut)) { v = slotValue(opOut); continue; }
                perr("multi-arg subscript needs operator[]\n");
                return Variant(0LL);
            }

            // 切片：a[:] / a[1:3] / a[..]（.. 是全切片，和 a[:] 等价）
            const bool inclEnd2 = (current.type == TOK_DOTDOTEQ);   // v[1..=3]：右端闭合
            if (current.type == TOK_COLON || current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
            {
                advance();
                bool hasEn = false;
                Variant enV(0LL);
                if (current.type != TOK_RBRACK && current.type != TOK_COLON) { enV = parseExpr(); hasEn = true; }
                bool hasSp = false;
                Variant spV(1LL);
                if (current.type == TOK_COLON)
                {
                    advance();
                    if (current.type != TOK_RBRACK) { spV = parseExpr(); hasSp = true; }
                }
                if (inclEnd2 && hasEn)
                {
                    bool negStep = false;
                    if (hasSp && spV.tag == Variant::TAG_INT && std::get<long long>(spV.data) < 0) negStep = true;
                    if (hasSp && spV.tag == Variant::TAG_FLOAT && std::get<double>(spV.data) < 0.0) negStep = true;
                    enV = negStep ? opSub(enV, Variant(1LL)) : opAdd(enV, Variant(1LL));
                }
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ] after slice\n");
                    return Variant(0LL);
                }
                advance();
                std::string err;
                Variant sv = sliceValue(v, idxV, hasSt, enV, hasEn, spV, hasSp, err);
                if (!err.empty())
                {
                    if (g_exec)
                    {
                        perr("%s\n", err.c_str());
                        return Variant(0LL);
                    }
                    v = Variant(0LL);   // 录制阶段：值不合法也继续把后面的后缀吃掉
                    continue;
                }
                v = sv;
                continue;
            }

            if (current.type != TOK_RBRACK)
            {
                perr("missing ]\n");
                return Variant(0LL);
            }
            advance();

            // func [] / operator[](_ a, idx) 命中就先走重载（obj[0] 这种自定义下标）
            if (g_exec)
            {
                std::vector<Variant> oa{idxV};
                Variant opOut;
                if (trySubscriptCall("[]", v, oa, opOut))
                {
                    v = slotValue(opOut);   // 返回 ptr 就是可写槽，读位置自动解引用
                    continue;
                }
            }

            if (v.tag == Variant::TAG_ARRAY || v.tag == Variant::TAG_DICT || v.tag == Variant::TAG_OBJ)
            {
                Variant *nx = elemRef(&v, idxV, false);
                Variant elem;
                if (nx) elem = *nx;
                else if (v.tag == Variant::TAG_DICT || v.tag == Variant::TAG_OBJ) elem = Variant::makeNull();   // 缺键给 null
                else
                {
                    if (g_exec) perr("index %lld out of range (size %d)\n", toInt(idxV), (int)arrOf(v).size());
                    return Variant(0LL);
                }
                v = elem;   // 先拷出来，再覆盖 v（避免引用失效）
            }
            else if (v.tag == Variant::TAG_STR)
            {
                const std::string &s = std::get<std::string>(v.data);
                long long i = normIdx(toInt(idxV), (long long)utf8Len(s));
                if (i < 0 || i >= (long long)utf8Len(s))
                {
                    if (g_exec) perr("index %lld out of range (size %d)\n", toInt(idxV), utf8Len(s));
                    return Variant(0LL);
                }
                v = utf8AtVariant(s, i);
            }
            else
            {
                if (!g_exec) { v = Variant(0LL); continue; }   // 预扫阶段只想把 token 吃掉
                perr("value is not an array, dict or string\n");
                return Variant(0LL);
            }
            continue;
        }

        if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            bool safe = (current.type == TOK_SAFEDOT);
            if (safe) safeChain = true;
            advance();
            // 元组 / 数组的下标也能用点号写：t.0 t.1（Python 那边就是这么写的）
            if (v.tag == Variant::TAG_ARRAY && current.type == TOK_NUMBER)
            {
                long long idx = current.hasInt ? current.intVal : (long long)current.numberVal;
                advance();
                Variant *slot = elemRef(&v, Variant(idx), false);
                if (!slot)
                {
                    if (g_exec) perr("%s has no element %lld\n", v.isTuple ? "tuple" : "array", idx);
                    v = Variant::makeNull();
                }
                else v = *slot;
                continue;
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a method name after '.'\n");
                return Variant(0LL);
            }
            if (safe && v.tag == Variant::TAG_NULL)
            {
                // o?.x / o?.m(...)：左边是 null 就整段跳过，实参不求值，结果还是 null
                advance();
                if (current.type == TOK_LPAREN)
                {
                    bool savedE = g_exec;
                    g_exec = false;      // 只把括号吃干净
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA) { advance(); parseExpr(); }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    else perr("missing ) in ?. call\n");
                    g_exec = savedE;
                }
                v = Variant::makeNull();
                // 安全链一路短路：o?.a[0].b.c(x) 全是 null，下标和实参都不求值
                skipSafeTail();
                continue;
            }
            // 后面是 '(' 就是方法调用，否则当字段读（结构体字段 / 字典键）
            Lexer::Snap snap = lex.snapshot();
            Token saveTok = current;
            markRecord();
            std::string fname = current.strVal;
            advance();
            if (current.type == TOK_LPAREN)
            {
                lex.restore(snap);
                current = saveTok;
                rollbackRecord();
                Variant res = parseMethodCall(&v, root);
                v = res;
                continue;
            }
            if (v.tag == Variant::TAG_OBJ && g_exec &&
                objRef(v).fields.find(fname) == objRef(v).fields.end())
            {
                // func get y()：值形式也走 getter
                std::string cls0 = objRef(v).type;
                std::string own0;
                std::vector<Variant> noArgs0;
                const MethodDef *pm0 = findMethodOverload(cls0, fname, noArgs0, &own0);
                if (pm0 && pm0->isGetter)
                {
                    Variant selfCopy = v;
                    std::vector<Variant> noArgs;
                    bool okm = false;
                    Variant r = callMethodOn(cls0, fname, &selfCopy, noArgs, okm);
                    g_methodCall = true;
                    v = r;
                    continue;
                }
                // o.add（后面没有括号，字段里也没有 add）：把方法绑上 this，让它能当值传/存
                std::string cls = objRef(v).type;
                std::string owner;
                if (findMethodByName(cls, fname, &owner))
                {
                    // root 是值的真实住处（字段槽/元素槽），有它绑上去就能回写
                    std::string key = makeBoundKey(cls, fname, v, std::string(), std::vector<Variant>(),
                                                   (root && root->tag == Variant::TAG_OBJ) ? root : nullptr);
                    v = Variant::makeFunc(key);
                    continue;
                }
            }
            Variant *fv = elemRef(&v, Variant(fname), false);
            if (!fv && g_exec && v.tag == Variant::TAG_OBJ &&
                !classHasField(objRef(v).type, fname))
            {
                // 类里没声明过这个字段、对象上也没有：打错名字直接报错，不再静默给 null
                perr("%s.%s is not a field\n", objRef(v).type.c_str(), fname.c_str());
            }
            v = fv ? *fv : Variant::makeNull();
            continue;
        }
        break;
    }
    return v;
}

// 当前位置是「形参名 = 」的命名实参开头吗（'==' 是另一个 token，不会误判）
bool Parser::namedAhead(std::string &pn)
{
    if (current.type != TOK_IDENT) return false;
    Lexer::Snap s = lex.snapshot();
    Token tk = current;
    markRecord();
    pn = current.strVal;
    advance();
    bool named = (current.type == TOK_EQ);
    lex.restore(s);
    current = tk;
    rollbackRecord();
    return named;
}

// 把「位置实参 + 命名实参」重排成按形参顺序摆好的 args：
//   f(1, c = 3)  →  args[0] = 1、args[2] = 3，given = {1, 0, 1}
// given 标出哪些位置真的给了值，没给的地方交给调用方填默认值。
// 出错返回 false（已经 perr 过），调用方别再往下走。
static bool arrangeNamedArgs(const std::string &who,
                             const std::vector<std::string> &pnames,
                             std::vector<Variant> &args,
                             const std::vector<std::pair<std::string, Variant>> &named,
                             std::vector<char> &given,
                             std::vector<Variant *> *argSlots,
                             const std::vector<Variant *> *namedSlots)
{
    // 形参位置 → 实参槽（引用参数写回要用，命名实参乱序时不能直接按下标取）
    std::vector<Variant *> ns(pnames.size(), nullptr);
    auto fillSlots = [&]() {
        if (!argSlots) return;
        for (size_t i = 0; i < args.size() && i < ns.size(); i++)
            if (i < argSlots->size()) ns[i] = (*argSlots)[i];
    };
    given.assign(pnames.size(), 0);
    if (named.empty())
    {
        for (size_t i = 0; i < args.size() && i < given.size(); i++) given[i] = 1;
        return true;
    }
    if (args.size() > pnames.size())
    {
        perr("%s takes %d argument(s), but %d positional given\n", who.c_str(), (int)pnames.size(), (int)args.size());
        return false;
    }
    std::vector<Variant> na(pnames.size());
    std::vector<char> ng(pnames.size(), 0);
    for (size_t i = 0; i < args.size(); i++) { na[i] = args[i]; ng[i] = 1; }
    if (argSlots) { fillSlots(); }
    bool bad = false;
    for (size_t j = 0; j < named.size(); j++)
    {
        auto &pr = named[j];
        int idx = -1;
        for (size_t i = 0; i < pnames.size(); i++)
            if (pnames[i] == pr.first) { idx = (int)i; break; }
        if (idx < 0)
        {
            perr("%s has no param named %s\n", who.c_str(), pr.first.c_str());
            bad = true;
            continue;
        }
        if (ng[idx])
        {
            perr("%s: param %s given twice\n", who.c_str(), pr.first.c_str());
            bad = true;
            continue;
        }
        na[idx] = pr.second;
        ng[idx] = 1;
        if (argSlots && namedSlots && j < namedSlots->size()) ns[idx] = (*namedSlots)[j];
    }
    args = na;
    given = ng;
    if (argSlots) *argSlots = ns;
    return !bad;
}

static std::vector<std::string> paramNamesOfMethod(const MethodDef &md)
{
    std::vector<std::string> out;
    for (auto &p : md.params) out.push_back(p.second);
    return out;
}

// 沿继承链找「形参名能对得上这组命名实参」的同名方法（方法当值调用时用）
static const MethodDef *findMethodByNamed(const std::string &cls, const std::string &m,
                                          const std::vector<std::pair<std::string, Variant>> &named,
                                          std::string &owner, std::set<std::string> &seen)
{
    if (!seen.insert(cls).second) return nullptr;
    const StructDef *sd = findStructRaw(cls);
    if (!sd) return nullptr;
    for (auto &mm : sd->methods)
    {
        if (mm.name != m) continue;
        bool ok = true;
        for (auto &pr : named)
        {
            bool hit = false;
            for (auto &pp : mm.params) if (pp.second == pr.first) { hit = true; break; }
            if (!hit) { ok = false; break; }
        }
        if (ok) { owner = sd->name; return &mm; }
    }
    for (auto &b : sd->bases)
        if (const MethodDef *r = findMethodByNamed(b, m, named, owner, seen)) return r;
    return nullptr;
}

// 当前实参若恰好是单个变量名（后面紧跟 , 或 )），返回它的槽；否则 nullptr。
Variant *Parser::peekArgSlot()
{
    if (current.type != TOK_IDENT) return nullptr;
    Lexer::Snap s = lex.snapshot();
    Token tk = current;
    markRecord();
    std::string vn = current.strVal;
    advance();
    bool simple = (current.type == TOK_COMMA || current.type == TOK_RPAREN);
    lex.restore(s);
    current = tk;
    rollbackRecord();
    return simple ? findVarRef(vn) : nullptr;
}

// 已经吃掉 '.'，current 是方法名
Variant Parser::parseMethodCall(Variant *slot, Variant *root)
{
    std::string m = current.strVal;
    advance();
    if (current.type == TOK_SAFECALL) advance();   // obj.m?()：'(' 已被词法吃掉，直接到实参
    else if (current.type != TOK_LPAREN)
    {
        perr("need ( after .%s\n", m.c_str());
        return Variant(0LL);
    }
    else advance();

    std::vector<Variant> args;
    std::vector<Variant *> argSlots;   // 实参是单个变量时的槽（引用参数要写回）
    std::vector<std::pair<std::string, Variant>> namedArgs;   // 命名实参 p.add(e = 5)
    std::vector<Variant *> namedSlots;
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        for (;;)
        {
            std::string pn;
            if (namedAhead(pn))
            {
                advance();      // 形参名
                advance();      // '='
                Variant *sl = peekArgSlot();
                namedArgs.push_back({pn, parseExpr()});
                namedSlots.push_back(sl);
                argSlots.push_back(nullptr);
                anyNamed = true;
            }
            else
            {
                argSlots.push_back(peekArgSlot());
                if (anyNamed) perr("positional argument cannot follow a named one (in .%s(...))\n", m.c_str());
                pushArg(args, &argSlots);
            }
            if (current.type != TOK_COMMA) break;
            advance();
            if (isListCloseTok(current.type)) break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in .%s(...)\n", m.c_str());

    if (!g_exec)
    {
        // 死分支/预扫：仍要把后面的 .xxx(...) / [i] 吃掉，否则链式会被截断
        g_methodCall = true;
        return parsePostfix(Variant::makeNull());
    }

    bool ok = false;
    Variant res;
    if (slot && slot->tag == Variant::TAG_DICT)
    {
        // 命名空间模块：ns.f(...) 里存的是函数名
        DictT &d = dictOf(*slot);
        auto it = d.find(m);
        if (it != d.end() && it->second.tag == Variant::TAG_FUNC)
        {
            std::string fnm = std::get<std::string>(it->second.data);
            // 命名实参：ns.f(b = 2) 也要按目标函数的形参名重排，否则会被当位置实参塞进去
            std::vector<char> fgiven;
            if (anyNamed)
            {
                std::vector<std::string> pnames;
                for (size_t fi = 0; fi < funcs.size(); fi++)
                    if (funcs[fi].name == fnm)
                    {
                        pnames = funcs[fi].paramNames;
                        if (pnames.empty())
                            for (size_t pi = 0; pi < funcs[fi].params.size(); pi++)
                                pnames.push_back(funcs[fi].params[pi].second);
                        break;
                    }
                if (pnames.empty())
                {
                    perr("%s does not take named arguments\n", m.c_str());
                    return Variant();
                }
                if (!arrangeNamedArgs(m, pnames, args, namedArgs, fgiven, &argSlots, &namedSlots))
                    return Variant();
            }
            bool found = false;
            res = callFuncByName(fnm, args, found, anyNamed ? &fgiven : nullptr);
            if (!found)
                perr("no such func %s\n", m.c_str());
            g_methodCall = false;
            return parsePostfix(res);
        }
        res = applyDictMethod(m, slot, args, ok);
    }
    else if (slot && slot->tag == Variant::TAG_SET)
    {
        res = applySetMethod(m, slot, args, ok);
    }
    else if (slot && slot->tag == Variant::TAG_OBJ)
    {
        // 结构体里字段如果是函数（后面留扩展用），也按调用处理
        DictT &f = objRef(slot).fields;
        auto it = f.find(m);
        if (it != f.end() && it->second.tag == Variant::TAG_FUNC)
        {
            bool found = false;
            res = callFuncByName(std::get<std::string>(it->second.data), args, found);
            g_methodCall = false;
            return parsePostfix(res);
        }
        // class 上定义的方法（含父类链）
        std::string cls = objRef(slot).type;
        std::vector<char> given;
        if (anyNamed)
        {
            // 先按命名实参挑出那个方法，再把实参重排到它的形参顺序上
            std::string owner;
            std::set<std::string> seen;
            const MethodDef *md = findMethodByNamed(cls, m, namedArgs, owner, seen);
            if (md)
            {
                if (!arrangeNamedArgs(owner + "." + m, paramNamesOfMethod(*md), args, namedArgs, given, &argSlots, &namedSlots))
                    return Variant();
            }
        }
        bool found = false;
        Variant r = callMethodOn(cls, m, slot, args, found, &argSlots, anyNamed ? &given : nullptr);
        if (!found)
        {
            // 类上没有这个方法：试试用户挂上去的扩展方法
            if (callExtMethod(cls, m, slot, args, r)) found = true;
        }
        if (!found)
        {
            perr("%s has no method %s\n", cls.c_str(), m.c_str());
            return Variant(0LL);
        }
        if (root && root != slot) *root = *slot;   // a.m().n()：改过的对象同步回根变量
        g_methodCall = true;         // 语句级 a.m() 不回显返回值
        return parsePostfix(r, root);      // 返回值还能接着 .xxx / [i]
    }
    else if (slot && slot->tag == Variant::TAG_GEN)
    {
        // 生成器：next() 取下一个值（结束给 null），done() 问是否跑完
        std::shared_ptr<GenState> gs = std::get<std::shared_ptr<GenState>>(slot->data);
        ok = true;
        if (!args.empty()) perr(".%s takes no arguments\n", m.c_str());
        else if (m == "next")
        {
            bool hv = genNext(gs);
            res = hv ? gs->value : Variant::makeNull();
        }
        else if (m == "done") res = Variant::makeBool(gs->done);
        else if (m == "reset") { perr("a generator cannot be restarted, call the func again\n"); res = Variant::makeNull(); }
        else { perr("gen has no method %s (only next() and done())\n", m.c_str()); res = Variant(0LL); }
    }
    else
    {
        // 枚举值的 name()/ordinal()/value()：先按枚举成员反查，认不出再走原来的方法表
        bool enumOk = false;
        if (slot && (slot->tag == Variant::TAG_INT || slot->tag == Variant::TAG_BIG || slot->tag == Variant::TAG_STR))
            res = applyEnumValMethod(m, slot, args, enumOk);
        if (!enumOk)
        {
            // int/float/bool 这类没有内建方法表的值：先试用户挂的扩展方法，
            // 否则 5.twice() 会被 applyArrayMethod 抢先报一句 "needs an array"
            bool extHit = false;
            if (slot && slot->tag != Variant::TAG_ARRAY && slot->tag != Variant::TAG_DICT)
            {
                static const std::map<int, std::string> kNm0 = {
                    {Variant::TAG_STR, "str"}, {Variant::TAG_CHR, "chr"},
                    {Variant::TAG_INT, "int"}, {Variant::TAG_BIG, "int"},
                    {Variant::TAG_FLOAT, "float"}, {Variant::TAG_DEC, "decimal"}};
                auto ni0 = kNm0.find((int)slot->tag);
                if (ni0 != kNm0.end() && callExtMethod(ni0->second, m, slot, args, res)) extHit = ok = true;
            }
            if (extHit) { /* 扩展方法已经处理完 */ }
            else if (slot && (slot->tag == Variant::TAG_STR || slot->tag == Variant::TAG_CHR))
                res = applyStrMethod(m, slot, args, ok);
            else
                res = applyArrayMethod(m, slot, args, ok);
            // 内建方法都没有：试扩展方法（func (array<int> xs) total() ...）
            if (!ok && slot)
            {
                static const std::map<int, std::string> kNm = {
                    {Variant::TAG_ARRAY, "array"}, {Variant::TAG_DICT, "dict"},
                    {Variant::TAG_STR, "str"}, {Variant::TAG_CHR, "chr"},
                    {Variant::TAG_INT, "int"}, {Variant::TAG_FLOAT, "float"},
                    {Variant::TAG_BIG, "int"}, {Variant::TAG_DEC, "decimal"}};
                auto ni = kNm.find((int)slot->tag);
                if (ni != kNm.end() && callExtMethod(ni->second, m, slot, args, res)) ok = true;
            }
        }
    }
    if (root && root != slot) *root = *slot;   // 改过的容器同步回根槽（a.b.push(x) 才改得到字段）
    g_methodCall = true;
    return parsePostfix(res);           // 结果还能继续 .xxx / [i]
}

// ** 幂运算：比 * / 高一级，右结合（2 ** 3 ** 2 = 2 ** 9）
Variant Parser::parsePower()
{
    Variant base = parsePrimary();
    if (current.type == TOK_POW)
    {
        advance();
        Variant exp = parsePower();
        return opPow(base, exp);
    }
    return base;
}

// % 后面这个 token 还能不能起一个操作数？能就是二元取模（a % b），不能就是后缀百分比（p%）。
// 数字 / 字符串 / 标识符 / 括号 / 字面容器 / 类型转换 / 自定义运算符算「操作数起点」；
// 逗号、右括号、换行、+ - * / 这些一律算「接不上」，于是 a% 解释成 a / 100.0。
static bool pctModFollow(TokenType t)
{
    switch (t)
    {
        case TOK_NUMBER: case TOK_STRING: case TOK_FSTRING: case TOK_RSTRING: case TOK_CHAR:
        case TOK_IDENT: case TOK_LPAREN: case TOK_LBRACK: case TOK_LBRACE:
        case TOK_NULL: case TOK_FUNC: case TOK_USEROP:
        // 类型转换也是操作数起点：float(v) % float(d) / n % int(d)
        case TOK_INT: case TOK_FLOAT: case TOK_CHR: case TOK_STR:
        case TOK_ARRAY: case TOK_DICT: case TOK_PTR:
            return true;
        default:
            return false;
    }
}

Variant Parser::parseMul()
{
    Variant val = parsePower();
    while (current.type == TOK_STAR || current.type == TOK_SLASH || current.type == TOK_PERCENT)
    {
        TokenType op = current.type;
        advance();
        // 后缀百分比：p% 里的 % 后面接不上操作数，就当 p / 100.0。
        // 37% 这种纯数字字面量在词法阶段已经折成 0.37，走不到这里；
        // 这里管的是变量、成员、函数调用、括号表达式。
        if (op == TOK_PERCENT && !pctModFollow(current.type))
        {
            val = opDiv(val, Variant(100.0));
            continue;
        }
        Variant rhs = parsePower();

        if (op == TOK_STAR)         val = opMul(val, rhs);
        else if (op == TOK_PERCENT) val = opMod(val, rhs);
        else                        val = opDiv(val, rhs);
    }
    return val;
}

Variant Parser::parseAdd()
{
    Variant val = parseMul();
    while (current.type == TOK_PLUS || current.type == TOK_MINUS)
    {
        TokenType op = current.type;
        advance();
        Variant rhs = parseMul();
        val = (op == TOK_PLUS) ? opAdd(val, rhs) : opSub(val, rhs);
    }
    return val;
}

Variant Parser::parseShift()
{
    Variant val = parseAdd();
    while (current.type == TOK_SHL || current.type == TOK_SHR)
    {
        TokenType op = current.type;
        advance();
        Variant rhs = parseAdd();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, (op == TOK_SHL) ? "<<" : ">>", ov)) { val = ov; continue; }
        }
        long long n = toInt(rhs);
        if (n < 0)
        {
            if (g_exec) perr("shift count %lld is negative\n", n);
            n = 0;
        }
        if (n > BigInt::MAX_BITS)
        {
            if (g_exec) perr("shift count too large\n");
            n = 0;
        }
        if (op == TOK_SHL)
        {
            if (val.tag == Variant::TAG_INT && n <= 31)
            {
                long long a = std::get<long long>(val.data);
                long long lim = (1LL << (63 - n)) - 1;
                if (a >= -lim - 1 && a <= lim) { val = Variant(a * (1LL << n)); continue; }
            }
            val = Variant::fromBig(BigInt::shlBits(toBig(val), n));
        }
        else
        {
            if (val.tag == Variant::TAG_INT)
            {
                val = Variant(std::get<long long>(val.data) >> std::min<long long>(n, 63));
                continue;
            }
            val = Variant::fromBig(BigInt::shrBits(toBig(val), n));
        }
    }
    return val;
}

Variant Parser::parseCompare()
{
    Variant val = parseShift();
    // 类型转换：5 as str / "12" as int / 3 as float / x as Point
    while (current.type == TOK_IDENT && current.strVal == "as")
    {
        advance();
        TokenType ct = current.type;
        std::string clsName;
        if (ct == TOK_STR || ct == TOK_INT || ct == TOK_FLOAT || ct == TOK_CHR ||
            ct == TOK_ARRAY || ct == TOK_DICT || ct == TOK_PTR) advance();
        else if (ct == TOK_IDENT) { clsName = current.strVal; advance(); }
        else
        {
            if (g_exec) perr("need a type after 'as'\n");
            break;
        }
        if (current.type == TOK_LT) eatTypeArgsSuffix();
        if (!g_exec) { val = Variant(0LL); continue; }
        if (ct == TOK_STR) val = Variant(toStr(val));
        else if (ct == TOK_INT) val = Variant(toInt(val));
        else if (ct == TOK_FLOAT) val = Variant(toDouble(val));
        else if (ct == TOK_CHR) val = makeChr(val);
        else if (ct == TOK_ARRAY)
        {
            if (val.tag == Variant::TAG_STR)   // "abc" as array<str>：按字符拆开
            {
                ArrayT out;
                std::string s = std::get<std::string>(val.data);
                size_t i = 0;
                while (i < s.size())
                {
                    int n = 1;
                    unsigned char c0 = (unsigned char)s[i];
                    if (c0 >= 0xF0) n = 4; else if (c0 >= 0xE0) n = 3; else if (c0 >= 0xC0) n = 2;
                    out.push_back(Variant(s.substr(i, n)));
                    i += n;
                }
                val = Variant(out);
            }
            else if (val.tag != Variant::TAG_ARRAY)
                perr("cannot cast %s to array\n", variantTypeName(val).c_str());
        }
        else if (ct == TOK_DICT)
        {
            if (val.tag != Variant::TAG_DICT)
                perr("cannot cast %s to dict\n", variantTypeName(val).c_str());
        }
        else if (!clsName.empty())
        {
            if (!(val.tag == Variant::TAG_OBJ && isA(objRef(val).type, clsName)))
                perr("cannot cast %s to %s\n", variantTypeName(val).c_str(), clsName.c_str());
        }
    }
    auto containsIn = [](const Variant &hay, const Variant &needle) -> bool {
        if (hay.tag == Variant::TAG_ARRAY)
        {
            for (auto &x : arrOf(hay))
                if (eqVariant(x, needle)) return true;
            return false;
        }
        if (hay.tag == Variant::TAG_DICT)
        {
            const DictT &dd = dictOf(hay);
            if (needle.tag == Variant::TAG_CHR)
                return dd.count(toCharString(needle)) > 0;
            return dd.count(toStr(needle)) > 0;
        }
        if (hay.tag == Variant::TAG_STR)
        {
            const std::string &hs = std::get<std::string>(hay.data);
            if (needle.tag == Variant::TAG_CHR)
                return hs.find(toCharString(needle)) != std::string::npos;
            return hs.find(toStr(needle)) != std::string::npos;
        }
        return false;
    };
    bool chained = false;      // 已经比较过一次：后面再来比较符就走链式（1<x<5）
    bool allTrue = true;
    Variant prevRhs = val;
    // x not in xs：not 夹在中间，不是一元运算符，也不能当标识符读。
    // 先用 lexer 的快照嗅一下「not 后面是不是 in / is」，是才把这一轮交给比较循环。
    auto peekNotOp = [&]() -> bool
    {
        if (current.type != TOK_NOT) return false;
        Lexer::Snap s = lex.snapshot();
        Token saved = current;
        advance();
        bool ok = (current.type == TOK_IN || current.type == TOK_IS);
        lex.restore(s);
        current = saved;
        return ok;
    };
    while (current.type == TOK_GT || current.type == TOK_LT ||
           current.type == TOK_GE || current.type == TOK_LE ||
           current.type == TOK_EQEQ || current.type == TOK_NEQ ||
           current.type == TOK_MATCH || current.type == TOK_NMATCH ||
           current.type == TOK_IS || current.type == TOK_IN || current.type == TOK_CMP3 ||
           peekNotOp())
    {
        // 前置 not：not in / not is
        bool negOp = false;
        if (current.type == TOK_NOT) { negOp = true; advance(); }
        // a <=> b：三路比较，给 -1 / 0 / 1（用户定义过 operator <=> 就走用户的）
        if (current.type == TOK_CMP3)
        {
            advance();
            Variant rhs3 = parseShift();
            Variant ov3(0LL);
            if (tryOpOverload(val, rhs3, "<=>", ov3)) { val = ov3; chained = false; continue; }
            long long c3 = 0;
            if (val.tag == Variant::TAG_STR && rhs3.tag == Variant::TAG_STR)
            {
                const std::string &a = std::get<std::string>(val.data);
                const std::string &b = std::get<std::string>(rhs3.data);
                c3 = (a < b) ? -1 : ((a > b) ? 1 : 0);
            }
            else
            {
                double a = toDouble(val), b = toDouble(rhs3);
                c3 = (a < b) ? -1 : ((a > b) ? 1 : 0);
            }
            val = Variant(c3);
            prevRhs = rhs3;
            chained = false;
            continue;
        }
        // s =~ 模式 / s !~ 模式：等价于 reMatch(s, 模式)
        if (current.type == TOK_MATCH || current.type == TOK_NMATCH)
        {
            bool neg = (current.type == TOK_NMATCH);
            advance();
            Variant rhsM = parseShift();
            Variant lhsM = chained ? prevRhs : val;
            std::vector<Variant> ra;
            ra.push_back(lhsM);
            ra.push_back(rhsM);
            bool hit = toInt(callBuiltin("reMatch", ra)) != 0;
            if (neg) hit = !hit;
            allTrue = allTrue && hit;
            prevRhs = lhsM;
            chained = true;
            val = Variant::makeBool(allTrue);
            continue;
        }
        // x in arr / k in dict / sub in str / n in 1..5
        if (current.type == TOK_IN)
        {
            advance();
            Variant rhs = parseShift();
            Variant lhs = chained ? prevRhs : val;
            bool hit = false;
            if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
            {
                // 区间：3 in 1..5 → 1 <= 3 < 5；0..=5 两端都含
                bool incl = (current.type == TOK_DOTDOTEQ);
                advance();
                Variant hi = parseShift();
                double lo = toDouble(rhs), h = toDouble(hi), v = toDouble(lhs);
                hit = (v >= lo && (incl ? v <= h : v < h));
            }
            else hit = containsIn(rhs, lhs);
            if (negOp) hit = !hit;                 // x not in xs
            allTrue = allTrue && hit;
            prevRhs = lhs;
            chained = true;
            val = Variant::makeBool(allTrue);
            continue;
        }

        // o is B：右边是类名，判断运行时类型（子类算）；a is not A 取反
        if (current.type == TOK_IS)
        {
            advance();
            bool negIs = false;
            if (current.type == TOK_NOT) { negIs = true; advance(); }
            negIs = negIs || negOp;
            // 内置类型判断：x is array<int> / x is dict<str,int> / x is str（只看外层类型）
            std::string builtin;
            switch (current.type)
            {
                case TOK_ARRAY: builtin = "array"; break;
                case TOK_DICT:  builtin = "dict"; break;
                case TOK_INT:   builtin = "int"; break;
                case TOK_FLOAT: builtin = "float"; break;
                case TOK_STR:   builtin = "str"; break;
                case TOK_CHR:   builtin = "chr"; break;
                case TOK_PTR:   builtin = "ptr"; break;
                case TOK_FUNC:  builtin = "func"; break;
                default: break;
            }
            if (!builtin.empty())
            {
                advance();
                if (current.type == TOK_LT) eatTypeArgsSuffix();
                Variant lhs = chained ? prevRhs : val;
                bool hit = (variantTypeName(lhs) == builtin);
                if (negIs) hit = !hit;
                allTrue = allTrue && hit;
                prevRhs = lhs;
                chained = true;
                val = Variant::makeBool(allTrue);
                continue;
            }
            std::string target = scanClassPath();       // 支持 geo.Vec / a.b.C
            if (target.empty())
            {
                if (current.type != TOK_IDENT)
                {
                    if (g_exec) perr("need a class name after 'is'\n");
                    val = Variant(0LL);
                    continue;
                }
                target = current.strVal;               // 不认识的类名：照样收下，isA 会返回 false
                advance();
            }
            if (!target.empty() && current.type == TOK_LT) target += eatTypeArgsSuffix();   // x is Box<int>
            Variant lhs = chained ? prevRhs : val;
            bool hit = (lhs.tag == Variant::TAG_OBJ) && isA(objRef(lhs).type, target);
            if (negIs) hit = !hit;
            allTrue = allTrue && hit;
            prevRhs = lhs;
            chained = true;
            val = Variant::makeBool(allTrue);
            continue;
        }
        TokenType op = current.type;
        advance();
        Variant rhs = parseShift();
        if (chained) val = prevRhs;      // 链式：拿上一段右操作数当左操作数
        prevRhs = rhs;

        bool res = false;
        // 用户 operator 定义优先：定义了就用它，没定义照旧走内置比较
        bool opHandled = false;
        if (g_exec)
        {
            std::string opName;
            switch (op)
            {
                case TOK_EQEQ: opName = "=="; break;
                case TOK_NEQ:  opName = "!="; break;
                case TOK_LT:   opName = "<";  break;
                case TOK_GT:   opName = ">";  break;
                case TOK_LE:   opName = "<="; break;
                case TOK_GE:   opName = ">="; break;
                default: break;
            }
            if (!opName.empty())
            {
                std::vector<Variant> oa{val, rhs};
                Variant ov;
                if (tryUserOp(opName, oa, ov)) { res = (toInt(ov) != 0); opHandled = true; }
            }
        }
        if (opHandled)
        {
        }
        else
        // 指针：只支持 == / !=，比「指向谁」；和 null 比就是比空不空
        if (val.tag == Variant::TAG_PTR || rhs.tag == Variant::TAG_PTR)
        {
            if (op == TOK_EQEQ) res = eqVariant(val, rhs);
            else if (op == TOK_NEQ) res = !eqVariant(val, rhs);
            else
            {
                if (g_exec) perr("pointer only supports == / !=\n");
                res = false;
            }
        }
        else if (val.tag == Variant::TAG_NULL || rhs.tag == Variant::TAG_NULL)
        {
            // null 只和 null 相等；比大小属于没定义，直接报错
            bool an = (val.tag == Variant::TAG_NULL);
            bool bn = (rhs.tag == Variant::TAG_NULL);
            if (op == TOK_EQEQ) res = (an && bn);
            else if (op == TOK_NEQ) res = !(an && bn);
            else
            {
                if (g_exec) perr("null only supports == / !=\n");
                res = false;
            }
        }
        else if (val.tag == Variant::TAG_OBJ || rhs.tag == Variant::TAG_OBJ)
        {
            // 结构体 / 类：== / != 按类型名和字段内容比；< > <= >= 走运算符重载
            if (op == TOK_EQEQ) res = eqVariant(val, rhs);
            else if (op == TOK_NEQ) res = !eqVariant(val, rhs);
            else
            {
                std::string opName = (op == TOK_GT) ? ">" : (op == TOK_LT) ? "<" :
                                     (op == TOK_GE) ? ">=" : (op == TOK_LE) ? "<=" : "";
                Variant ov(0LL);
                if (!opName.empty() && tryOpOverload(val, rhs, opName.c_str(), ov))
                    res = (toInt(ov) != 0);
                else
                {
                    if (g_exec) perr("objects only support == / != / < / > / <= / >=\n");
                    res = false;
                }
            }
        }
        else if ((val.tag == Variant::TAG_STR || val.tag == Variant::TAG_CHR) &&
                 (rhs.tag == Variant::TAG_STR || rhs.tag == Variant::TAG_CHR) &&
                 (val.tag == Variant::TAG_STR || rhs.tag == Variant::TAG_STR))
        {
            // 一边是 str 就当文本比：chr 与 str 直接比（s[0] == "a"）也走得通
            std::string a = val.tag == Variant::TAG_STR ? std::get<std::string>(val.data) : toCharString(val);
            std::string b = rhs.tag == Variant::TAG_STR ? std::get<std::string>(rhs.data) : toCharString(rhs);
            switch (op)
            {
                case TOK_GT:   res = a > b; break;
                case TOK_LT:   res = a < b; break;
                case TOK_GE:   res = a >= b; break;
                case TOK_LE:   res = a <= b; break;
                case TOK_EQEQ: res = (a == b); break;
                case TOK_NEQ:  res = (a != b); break;
                default: break;
            }
        }
        else if (anyFloat(val, rhs))
        {
            double a = toDouble(val);
            double b = toDouble(rhs);
            // 浮点比较带相对容差：0.1+0.2 == 0.3 算相等
            double eps = 1e-9 * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
            switch (op)
            {
                case TOK_GT:   res = a > b; break;
                case TOK_LT:   res = a < b; break;
                case TOK_GE:   res = a >= b || std::fabs(a - b) <= eps; break;
                case TOK_LE:   res = a <= b || std::fabs(a - b) <= eps; break;
                case TOK_EQEQ: res = std::fabs(a - b) <= eps; break;
                case TOK_NEQ:  res = std::fabs(a - b) > eps; break;
                default: break;
            }
        }
        else if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
        {
            int c = BigInt::cmp(toBig(val), toBig(rhs));
            switch (op)
            {
                case TOK_GT:   res = c > 0; break;
                case TOK_LT:   res = c < 0; break;
                case TOK_GE:   res = c >= 0; break;
                case TOK_LE:   res = c <= 0; break;
                case TOK_EQEQ: res = (c == 0); break;
                case TOK_NEQ:  res = (c != 0); break;
                default: break;
            }
        }
        else
        {
            long long a = toInt(val);
            long long b = toInt(rhs);
            switch (op)
            {
                case TOK_GT:   res = a > b; break;
                case TOK_LT:   res = a < b; break;
                case TOK_GE:   res = a >= b; break;
                case TOK_LE:   res = a <= b; break;
                case TOK_EQEQ: res = (a == b); break;
                case TOK_NEQ:  res = (a != b); break;
                default: break;
            }
        }
        allTrue = allTrue && res;
        chained = true;
        val = Variant::makeBool(allTrue);
    }
    if (chained) val = Variant::makeBool(allTrue);
    return val;
}

Variant Parser::parseBitAnd()
{
    Variant val = parseCompare();
    while (current.type == TOK_BITAND)
    {
        advance();
        Variant rhs = parseCompare();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "&", ov)) { val = ov; continue; }
        }
        if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
            val = Variant::fromBig(BigInt::bitOp(toBig(val), toBig(rhs), '&'));
        else
            val = Variant(toInt(val) & toInt(rhs));
    }
    return val;
}

Variant Parser::parseBitXor()
{
    Variant val = parseBitAnd();
    while (current.type == TOK_XOR)
    {
        advance();
        Variant rhs = parseBitAnd();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "^", ov)) { val = ov; continue; }
        }
        if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
            val = Variant::fromBig(BigInt::bitOp(toBig(val), toBig(rhs), '^'));
        else
            val = Variant(toInt(val) ^ toInt(rhs));
    }
    return val;
}

Variant Parser::parseBitOr()
{
    Variant val = parseBitXor();
    while (current.type == TOK_BITOR && !stopAtBar)
    {
        advance();
        Variant rhs = parseBitXor();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "|", ov)) { val = ov; continue; }
        }
        if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
            val = Variant::fromBig(BigInt::bitOp(toBig(val), toBig(rhs), '|'));
        else
            val = Variant(toInt(val) | toInt(rhs));
    }
    return val;
}

Variant Parser::parseLogicAnd()
{
    Variant val = parseBitOr();
    while (current.type == TOK_AND)
    {
        advance();
        // 左操作数是对象、且它（或顶层）定义了 &&：交给用户函数，两侧都求值、不短路
        bool over = g_exec && val.tag == Variant::TAG_OBJ &&
                    (findMethod(objRef(val).type, "&&") != nullptr ||
                     g_userOps.count("&&#2") != 0);
        if (over)
        {
            Variant rhs = parseBitOr();
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "&&", ov)) { val = ov; continue; }
            val = Variant::makeBool(isTruthy(val) && isTruthy(rhs));
            continue;
        }
        bool left = isTruthy(val);
        bool savedExec = g_exec;
        if (!left) g_exec = false;   // 短路：右边照样解析吃干净，但不做赋值/打印/自增
        Variant rhs = parseBitOr();
        g_exec = savedExec;
        val = Variant::makeBool(left && isTruthy(rhs));
    }
    return val;
}

Variant Parser::parseLogicOr()
{
    Variant val = parseLogicAnd();
    while (current.type == TOK_OR)
    {
        advance();
        bool over = g_exec && val.tag == Variant::TAG_OBJ &&
                    (findMethod(objRef(val).type, "||") != nullptr ||
                     g_userOps.count("||#2") != 0);
        if (over)
        {
            Variant rhs = parseLogicAnd();
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "||", ov)) { val = ov; continue; }
            val = Variant::makeBool(isTruthy(val) || isTruthy(rhs));
            continue;
        }
        bool left = isTruthy(val);
        bool savedExec = g_exec;
        if (left) g_exec = false;    // 短路：右边只解析不执行
        Variant rhs = parseLogicAnd();
        g_exec = savedExec;
        val = Variant::makeBool(left || isTruthy(rhs));
    }
    return val;
}

Variant Parser::parseTernary()
{
    Variant cond = parseLogicOr();
    if (current.type != TOK_QUESTION) return cond;

    advance();
    bool outer = g_exec;
    // a ?: b：? 后面紧跟 :，null 才走右边（Elvis）
    if (current.type == TOK_COLON)
    {
        advance();
        bool isNull = (cond.tag == Variant::TAG_NULL);
        g_exec = outer && isNull;
        Variant bElvis = parseTernary();
        g_exec = outer;
        return isNull ? bElvis : cond;
    }
    bool takeTrue = isTruthy(cond);

    g_exec = outer && takeTrue;      // 只有选中的那支会执行（副作用/报错都跟着走）
    Variant a = parseExpr();
    g_exec = outer;

    if (current.type != TOK_COLON)
    {
        perr("need ':' in ?: expression\n");
        return a;
    }
    advance();

    g_exec = outer && !takeTrue;
    Variant b = parseTernary();      // 右结合：a ? b : c ? d : e 等价于 a ? b : (c ? d : e)
    g_exec = outer;

    return takeTrue ? a : b;
}

// a ?? b ?? c：优先级最低，右结合
Variant Parser::parseCoalesce()
{
    Variant val = parseTernary();
    // 定义了 operator?? 就完全交给用户：两边都求值（不再短路），重载没接住才退回内置语义
    if (current.type == TOK_NULLCOALESCE && g_exec && hasUserOp("??"))
    {
        while (current.type == TOK_NULLCOALESCE)
        {
            advance();
            Variant rhs = parseCoalesce();
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "??", ov)) { val = ov; continue; }
            bool isnull = (val.tag == Variant::TAG_NULL) ||
                          (val.tag == Variant::TAG_PTR && std::get<PtrT>(val.data).isNull);
            if (isnull) val = rhs;
        }
        return val;
    }
    while (current.type == TOK_NULLCOALESCE)
    {
        advance();
        bool outer = g_exec;
        bool isNull = (val.tag == Variant::TAG_NULL) ||
                      (val.tag == Variant::TAG_PTR && std::get<PtrT>(val.data).isNull);
        // 左边已经非 null，右边只解析不执行（副作用不跟着走）
        g_exec = outer && isNull;
        Variant rhs = parseCoalesce();
        g_exec = outer;
        if (isNull) val = rhs;
    }
    return val;
}

Variant Parser::parseExpr(bool allowRange)
{
    Variant v = parseCoalesce();
    // 用户自定义运算符：优先级最低、左结合（a %% b %% c 按 (a %% b) %% c 算）
    while (current.type == TOK_USEROP)
    {
        std::string sym = current.strVal;
        advance();
        Variant r = parseCoalesce();
        if (!g_exec) continue;
        std::vector<Variant> args{v, r};
        Variant out;
        if (tryUserOp(sym, args, out)) v = out;
        else
        {
            perr("no operator %s matches these operands\n", sym.c_str());
            v = Variant::makeNullPtr();
        }
    }
    // 管道：x |> f |> g(a) 相当于 g(f(x), a)
    while (current.type == TOK_PIPE)
    {
        advance();
        // 右侧允许裸函数名：标识符，以及 str/int/float/chr 这几个「关键字形式的内置转换」
        std::string pnm;
        bool castPipe = false;
        if (current.type == TOK_IDENT) pnm = current.strVal;
        else if (current.type == TOK_STR) { pnm = "str"; castPipe = true; }
        else if (current.type == TOK_INT) { pnm = "int"; castPipe = true; }
        else if (current.type == TOK_FLOAT) { pnm = "float"; castPipe = true; }
        else if (current.type == TOK_CHR) { pnm = "chr"; castPipe = true; }
        else
        {
            perr("|> needs a function name on the right\n");
            break;
        }
        advance();
        std::vector<Variant> pargs;
        pargs.push_back(v);
        if (current.type == TOK_LPAREN)
        {
            advance();
            if (current.type != TOK_RPAREN)
            {
                pushArg(pargs);
                while (current.type == TOK_COMMA)
                {
                    advance();
                    if (current.type == TOK_RPAREN) break;
                    pushArg(pargs);
                }
            }
            if (current.type == TOK_RPAREN) advance();
            else perr("|> call missing )\n");
        }
        if (!g_exec) { v = Variant(0LL); continue; }
        bool pfound = false;
        Variant pr;
        size_t pfn = findFuncIndexCtx(pnm);
        bool userBody = (pfn != funcs.size() && !funcs[pfn].body.empty());
        // 顺序：用户自己写的函数（有函数体，含覆盖内置名的）→ 左边值上的方法 →
        // 内置函数 / 函数表里的重载 → 函数值变量。
        // 方法排在内置前面是因为内置也注册在 funcs 里：`xs |> sum` 该按数组方法算，
        // 而不是拿内置 sum 去凑（对象上叫 sum 的方法同理）。
        if (userBody) pr = callFuncByName(pnm, pargs, pfound);
        // str/int/float/chr 在右边时只可能是在调转换函数，别去左边值上找同名方法
        // （`"42" |> int` 以前会报 unknown string method .int）
        if (!pfound && g_exec && !castPipe)
        {
            std::vector<Variant> margs(pargs.begin() + 1, pargs.end());
            Variant recv = v;
            bool mok = false;
            Variant mr;
            if (v.tag == Variant::TAG_ARRAY) mr = applyArrayMethod(pnm, &recv, margs, mok);
            else if (v.tag == Variant::TAG_STR) mr = applyStrMethod(pnm, &recv, margs, mok);
            else if (v.tag == Variant::TAG_DICT) mr = applyDictMethod(pnm, &recv, margs, mok);
            else if (v.tag == Variant::TAG_SET) mr = applySetMethod(pnm, &recv, margs, mok);
            else if (v.tag == Variant::TAG_OBJ)
            {
                bool ofound = false;
                mr = callMethodOn(objRef(v).type, pnm, &recv, margs, ofound);
                mok = ofound;
            }
            if (mok) { pr = mr; pfound = true; }
        }
        if (!pfound && pfn != funcs.size()) pr = callFuncByName(pnm, pargs, pfound);
        if (!pfound && (isBuiltinName(pnm) || isCastName(pnm)))
        {
            pr = callBuiltin(pnm, pargs);
            pfound = true;
        }
        if (!pfound)
        {
            Variant *pfs = findVarRef(pnm);
            if (pfs && pfs->tag == Variant::TAG_FUNC) pr = invokeFuncValueArgs(*pfs, pargs, pfound);
        }
        if (!pfound)
        {
            perr("%s is not a function or method (|>)\n", pnm.c_str());
            v = Variant::makeNull();
            continue;
        }
        v = pr;
    }
    // 区间当值：a..b（右开）/ a..=b（右闭）；可带步长 a..b:2 / a..b step 2
    // 区间在这里当场展开成数组，凡是能收数组的地方都能用（print / 赋值 / 实参 / for in）
    while (allowRange && (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ))
    {
        bool inclR = (current.type == TOK_DOTDOTEQ);
        advance();
        Variant hiR = parseCoalesce();
        long long stepR = 0;
        bool hasStepR = false;
        if (current.type == TOK_IDENT && current.strVal == "step")
        {
            advance();
            hasStepR = true;
            stepR = (long long)toInt(parseCoalesce());
        }
        else if (current.type == TOK_COLON)
        {
            // 冒号步长只认「: 数字」，否则把 : 留给调用方（for 体 / case 标签）
            Lexer::Snap snR = lex.snapshot();
            Token tokR = current;
            markRecord();
            advance();
            if (current.type == TOK_NUMBER || current.type == TOK_MINUS)
            {
                hasStepR = true;
                stepR = (long long)toInt(parseCoalesce());
                if (!recStack.empty()) recStack.pop_back();   // 提交：保留已录制的 token，只丢掉回滚点
            }
            else
            {
                lex.restore(snR);
                current = tokR;
                rollbackRecord();
            }
        }
        if (!g_exec) { v = Variant(ArrayT()); continue; }
        long long sR = (long long)toInt(v);
        long long eR = (long long)toInt(hiR);
        long long stp = (hasStepR && stepR != 0) ? stepR : ((sR <= eR) ? 1 : -1);
        if (stp == 0) stp = 1;
        if (inclR) eR += (stp > 0 ? 1 : -1);
        long long span = (stp > 0) ? (eR - sR) : (sR - eR);
        long long nR = (span <= 0) ? 0 : ((span + (stp > 0 ? stp : -stp) - 1) / (stp > 0 ? stp : -stp));
        if (nR > 2000000)
        {
            perr("range too large (%lld)\n", nR);
            nR = 0;
        }
        ArrayT seqR;
        seqR.reserve((size_t)nR);
        for (long long kR = 0; kR < nR; ++kR) seqR.push_back(Variant(sR + kR * stp));
        v = Variant(seqR);
    }
    return v;
}

// 尝试按「赋值」解析：
//   a = ... / a[0] = ... / a += b / a -= b / a *= b / a /= b / a %= b / a++（只支持后缀）
// 不是赋值返回 false，调用方回滚词法位置
// a, b = 1, 2 / a, b = b, a：多重赋值（先算完右边再统一写）
bool Parser::tryMultiAssign()
{
    // 探测：IDENT (, IDENT)+ '='    或者括号形式 '( IDENT , ... ) ='
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        bool ok = false;
        if (current.type == TOK_LPAREN)
        {
            // 表达式里没有逗号序列，'(' 后面 名字 ',' 只可能是多重赋值
            advance();
            if (current.type == TOK_IDENT)
            {
                advance();
                ok = (current.type == TOK_COMMA);
            }
        }
        else
        {
            int cnt = 0;
            while (current.type == TOK_IDENT)
            {
                cnt++;
                advance();
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
            ok = (cnt >= 2 && current.type == TOK_EQ);
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        if (!ok) return false;
    }

    std::vector<std::string> names;
    std::vector<Variant> defaults;   // 括号形式下每个名字可带默认值
    std::vector<bool> hasDef;
    bool parenForm = false;
    if (current.type == TOK_LPAREN)
    {
        parenForm = true;
        advance();
    }
    while (true)
    {
        if (current.type != TOK_IDENT)
        {
            perr("multi-assign needs a variable name\n");
            g_voidCall = true;
            return true;
        }
        names.push_back(current.strVal);
        advance();
        Variant dv = Variant::makeNull();
        bool hd = false;
        if (parenForm && current.type == TOK_EQ)
        {
            advance();
            dv = parseExpr(false);
            hd = true;
        }
        defaults.push_back(dv);
        hasDef.push_back(hd);
        if (current.type == TOK_COMMA) { advance(); continue; }
        break;
    }
    if (parenForm)
    {
        if (current.type != TOK_RPAREN)
        {
            perr("multi-assign needs ')' before '='\n");
            g_voidCall = true;
            return true;
        }
        advance();
    }
    if (current.type != TOK_EQ)
    {
        perr("multi-assign needs '='\n");
        g_voidCall = true;
        return true;
    }
    advance();   // 吃掉 =

    std::vector<Variant> vals;
    vals.push_back(parseExpr());
    while (current.type == TOK_COMMA)
    {
        advance();
        vals.push_back(parseExpr());
    }
    if (!g_exec) return true;

    // 右边只有一个数组、左边多个名字 → 按位置解构：x, y = pair()
    std::vector<Variant> finalVals;
    if (names.size() > 1 && vals.size() == 1 && vals[0].tag == Variant::TAG_ARRAY)
    {
        ArrayT &da = arrOf(vals[0]);
        for (size_t k = 0; k < names.size(); k++)
        {
            if (k < da.size())
            {
                finalVals.push_back(da[k]);
                continue;
            }
            // 元素不够：有默认值的用默认值，没默认值的照原样报错
            if (k < hasDef.size() && hasDef[k])
            {
                finalVals.push_back(defaults[k]);
                continue;
            }
            perr("multi-assign needs %d values, got %d\n", (int)names.size(), (int)da.size());
            g_voidCall = true;
            return true;
        }
    }
    else
    {
        if (vals.size() > names.size())
        {
            perr("multi-assign has %d names but %d values\n", (int)names.size(), (int)vals.size());
            g_voidCall = true;
            return true;
        }
        finalVals = vals;   // 值给少了就只赋前几个，剩下的保持原值（不清零）
    }

    for (size_t i = 0; i < finalVals.size() && i < names.size(); i++)
    {
        Variant v = finalVals[i];
        Variant *slot = getVar(names[i]);
        if (!slot) continue;
        Var *entry = findVarEntry(names[i]);
        if (entry && entry->isConst)
        {
            perr("%s is const\n", names[i].c_str());
            continue;
        }
        *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(v) : v;
    }
    g_voidCall = true;
    return true;
}

bool Parser::tryAssign()
{
    std::string name = current.strVal;
    advance();

    std::vector<Variant> path;
    std::vector<std::vector<Variant>> lvl;   // 每一级的参数组：多参下标 m["a", 0] 就是 2 个
    std::vector<bool> safeLvl;               // 这一级用的是 ?. / ?[
    bool anySafe = false;
    while (current.type == TOK_LBRACK || current.type == TOK_DOT || current.type == TOK_SAFEDOT)
    {
        if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            bool isSafe = (current.type == TOK_SAFEDOT);
            if (isSafe) anySafe = true;
            // p.x = 5 / p?.x = 5：字段/键当成一级下标
            advance();
            if (current.type != TOK_IDENT)
            {
                perr("need a field name after '.'\n");
                return true;
            }
            path.push_back(Variant(current.strVal));
            lvl.push_back({Variant(current.strVal)});
            safeLvl.push_back(isSafe);
            advance();
            continue;
        }
        advance();
        if (current.type == TOK_COLON)
        {
            perr("cannot assign to a slice\n");
            return true;
        }
        Variant idxV = parseExpr();
        std::vector<Variant> grp{idxV};
        while (current.type == TOK_COMMA)
        {
            advance();
            grp.push_back(parseExpr());
        }
        if (current.type != TOK_RBRACK)
        {
            perr("missing ]\n");
            return true;
        }
        advance();
        if (grp.size() == 1) path.push_back(idxV);
        else path.push_back(Variant::makeNull());   // 多参级：单值没意义，真正用的是 lvl 里那组参数
        lvl.push_back(std::move(grp));
        safeLvl.push_back(false);
    }

    TokenType op = current.type;
    bool isInc = (op == TOK_PLUSPLUS || op == TOK_MINUSMINUS);
    bool plus = (op == TOK_PLUSPLUS);
    bool isCompound = (op == TOK_PLUS_EQ || op == TOK_MINUS_EQ || op == TOK_STAR_EQ ||
                       op == TOK_SLASH_EQ || op == TOK_PERCENT_EQ || op == TOK_NCASSIGN ||
                       op == TOK_SHL_EQ || op == TOK_SHR_EQ || op == TOK_BITAND_EQ ||
                       op == TOK_BITOR_EQ || op == TOK_XOR_EQ);
    if (op != TOK_EQ && !isCompound && !isInc)
        return false;

    // m.Point.made = 8：模块别名前缀先折成真类名，后面按「类名.静态字段」处理
    if (!g_modClasses.empty() && path.size() >= 2 && g_modClasses.count(name))
    {
        const StructDef *sd0 = findStruct(name + "." + toStr(path[0]));
        if (sd0 && g_statics.find(sd0->name + "." + toStr(path[1])) != g_statics.end())
        {
            name = sd0->name;
            path.erase(path.begin());
            lvl.erase(lvl.begin());
        }
    }

    advance();   // 吃掉运算符

    Variant rhs(0LL);
    if (!isInc) rhs = parseExpr();   // a++ 不带右操作数

    // 类名.静态字段 = x / Counter.count++
    if (findStruct(name) && path.size() == 1)
    {
        std::string key = name + "." + toStr(path[0]);
        auto it = g_statics.find(key);
        if (it != g_statics.end())
        {
            Variant cur = it->second;
            if (isInc)
                it->second = plus ? opAdd(cur, Variant(1LL)) : opSub(cur, Variant(1LL));
            else if (isCompound)
            {
                if (op == TOK_PLUS_EQ)         it->second = opAdd(cur, rhs);
                else if (op == TOK_MINUS_EQ)   it->second = opSub(cur, rhs);
                else if (op == TOK_STAR_EQ)    it->second = opMul(cur, rhs);
                else if (op == TOK_SLASH_EQ)   it->second = opDiv(cur, rhs);
                else if (op == TOK_NCASSIGN)   it->second = (cur.tag == Variant::TAG_NULL) ? rhs : cur;
                else if (op == TOK_SHL_EQ)     it->second = shiftCalc(cur, toInt(rhs), true);
                else if (op == TOK_SHR_EQ)     it->second = shiftCalc(cur, toInt(rhs), false);
                else if (op == TOK_BITAND_EQ)  it->second = bitCalc(cur, rhs, '&');
                else if (op == TOK_BITOR_EQ)   it->second = bitCalc(cur, rhs, '|');
                else if (op == TOK_XOR_EQ)     it->second = bitCalc(cur, rhs, '^');
                else                           it->second = opMod(cur, rhs);
            }
            else it->second = rhs;
            g_voidCall = true;
            return true;
        }
    }

    // 定位左值：前面几级必须是数组，最后一级可以是数组元素或字符串里的字符
    Variant *slot = getVar(name);
    if (!slot) return true;

    std::vector<Variant> keepAlive;   // 中间层 operator[] 返回的 ptr：留着，别让 holder 提前释放
    if (!path.empty() && safeLvl[0] && slot->tag == Variant::TAG_NULL)
    {
        g_voidCall = true;   // x?.v = 5 里 x 是 null：整条赋值跳过
        return true;
    }
    for (int k = 0; k + 1 < (int)path.size(); k++)
    {
        if (k < (int)safeLvl.size() && safeLvl[k] && slot->tag == Variant::TAG_NULL)
        {
            g_voidCall = true;   // x?.v = 5 里 x 是 null：整条赋值跳过
            return true;
        }
        if (lvl[k].size() != 1)
        {
            if (g_exec) perr("%s: multi-arg subscript can only be the last level\n", name.c_str());
            return true;
        }
        Variant *nx = elemRef(slot, path[k], false);
        if (!nx && g_exec)
        {
            // 这一级不是数组/字典/字段，但对象自己定义了 func [] → 用读版本钻进去
            std::vector<Variant> ra{path[k]};
            Variant r;
            if (trySubscriptCall("[]", *slot, ra, r))
            {
                if (r.tag == Variant::TAG_PTR)
                {
                    keepAlive.push_back(r);
                    nx = ptrSlot(std::get<PtrT>(keepAlive.back().data), false);
                }
                else
                {
                    perr("%s: chained write needs the read form of operator[] to return ptr\n", name.c_str());
                    return true;
                }
            }
        }
        if (!nx)
        {
            if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path[k]).c_str());
            return true;
        }
        slot = nx;
    }

    // 算出要写进去的值
    bool objNoField = false;
    if (!path.empty() && slot->tag == Variant::TAG_OBJ)
    {
        if (lvl.back().size() != 1) objNoField = true;
        else objNoField = (objRef(slot).fields.find(toStr(path.back())) ==
                           objRef(slot).fields.end());
    }
    Variant cur(0LL);
    Variant curPtr;               // operator[] 返回 ptr 时留着，写回直接写指针目标
    bool gotCur = false;
    // v[0] += 1：先问一遍读取重载，别拿内建元素的值
    if (!path.empty() && g_exec)
    {
        std::vector<Variant> ra = lvl.back();
        Variant r;
        if (trySubscriptCall("[]", *slot, ra, r))
        {
            gotCur = true;
            if (r.tag == Variant::TAG_PTR) { curPtr = r; cur = ptrRead(r, false); }
            else cur = r;
        }
    }
    if (!gotCur) cur = path.empty() ? *slot
                    : (lvl.back().size() == 1 ? elemCopyKey(slot, path.back(), name, true) : Variant(0LL));
    // o.y++ / o.y += 1：字段不存在但有 getter 就先取 getter 的值
    if (objNoField && g_exec)
    {
        std::string ocls = objRef(slot).type;
        std::string fn = toStr(path.back());
        std::string own;
        std::vector<Variant> noArgs0;
        const MethodDef *pm = findMethodOverload(ocls, fn, noArgs0, &own);
        if (pm && pm->isGetter)
        {
            std::vector<Variant> noArgs;
            bool okm = false;
            cur = callMethodOn(ocls, fn, slot, noArgs, okm);
            g_methodCall = true;
        }
    }
    Variant newVal(0LL);
    if (isInc)                        newVal = plus ? opAdd(cur, Variant(1LL)) : opSub(cur, Variant(1LL));
    else if (op == TOK_EQ)            newVal = rhs;
    else if (op == TOK_PLUS_EQ)       newVal = opAdd(cur, rhs);
    else if (op == TOK_MINUS_EQ)      newVal = opSub(cur, rhs);
    else if (op == TOK_STAR_EQ)       newVal = opMul(cur, rhs);
    else if (op == TOK_SLASH_EQ)      newVal = opDiv(cur, rhs);
    else if (op == TOK_NCASSIGN)      newVal = (cur.tag == Variant::TAG_NULL) ? rhs : cur;
    else if (op == TOK_SHL_EQ)        newVal = shiftCalc(cur, toInt(rhs), true);
    else if (op == TOK_SHR_EQ)        newVal = shiftCalc(cur, toInt(rhs), false);
    else if (op == TOK_BITAND_EQ)     newVal = bitCalc(cur, rhs, '&');
    else if (op == TOK_BITOR_EQ)      newVal = bitCalc(cur, rhs, '|');
    else if (op == TOK_XOR_EQ)        newVal = bitCalc(cur, rhs, '^');
    else                              newVal = opMod(cur, rhs);

    if (!g_exec) return true;   // 只解析不执行

    if (path.empty())
    {
        Var *entry = findVarEntry(name);
        if (entry && entry->isConst)
        {
            perr("%s is const\n", name.c_str());
            return true;
        }
        *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(newVal) : newVal;
        return true;
    }
    // func [](idx, v) / operator[](_ a, idx, v)：自定义下标写回（参数多一个就是写）
    // 放在字段/setter 之前：v[0] = x 里 obj 本来就没有名为 "0" 的字段
    if (g_exec)
    {
        std::vector<Variant> sa = lvl.back();
        sa.push_back(newVal);
        Variant sink;
        if (trySubscriptCall("[]", *slot, sa, sink))
        {
            g_voidCall = true;
            return true;
        }
    }
    // 读版本返回 ptr：它就是个可写槽，直接写指针目标
    if (g_exec && curPtr.tag == Variant::TAG_PTR)
    {
        if (ptrWrite(curPtr, newVal, true))
        {
            g_voidCall = true;
            return true;
        }
    }
    // func set y(v)：字段不存在但有 setter → 调到 setter，不建字段
    if (objNoField)
    {
        std::string ocls = objRef(slot).type;
        std::string fn = toStr(path.back());
        if (!fn.empty() && fn[0] != '@')
        {
            std::string own;
            std::vector<Variant> probe{newVal};
            const MethodDef *pm = findMethodOverload(ocls, fn, probe, &own);
            if (pm && pm->isSetter && pm->params.size() == 1)
            {
                std::vector<Variant> a{newVal};
                bool okm = false;
                callMethodOn(ocls, fn, slot, a, okm);
                g_voidCall = true;
                return true;
            }
        }
    }
    // 类只有读版本：写回是做不到的，别静默丢掉
    if (g_exec && objNoField && slot->tag == Variant::TAG_OBJ)
    {
        std::string ocls = objRef(slot).type;
        std::string own0;
        std::vector<Variant> probeR{path.back()};
        if (findMethodOverload(ocls, "[]", probeR, &own0))
        {
            perr("%s: operator[] has no write form, add func [](idx, value)\n", ocls.c_str());
            return true;
        }
    }
    if (lvl.back().size() != 1)
    {
        if (g_exec) perr("%s: multi-arg subscript has no operator[] write form\n", name.c_str());
        return true;
    }
    if (!elemWriteKey(slot, path.back(), newVal))
    {
        if (g_exec) perr("%s: cannot write index %s\n", name.c_str(), toStr(path.back()).c_str());
    }
    return true;
}

// *p = v / *p += v / *p++ ：通过指针改值（当前 token 是 '*'）
bool Parser::tryDerefAssign()
{
    advance();   // 吃掉 '*'
    if (current.type != TOK_IDENT) return false;
    std::string nm = current.strVal;
    advance();

    TokenType op = current.type;
    bool isInc = (op == TOK_PLUSPLUS || op == TOK_MINUSMINUS);
    bool plus = (op == TOK_PLUSPLUS);
    bool isCompound = (op == TOK_PLUS_EQ || op == TOK_MINUS_EQ || op == TOK_STAR_EQ ||
                       op == TOK_SLASH_EQ || op == TOK_PERCENT_EQ || op == TOK_NCASSIGN ||
                       op == TOK_SHL_EQ || op == TOK_SHR_EQ || op == TOK_BITAND_EQ ||
                       op == TOK_BITOR_EQ || op == TOK_XOR_EQ);
    if (op != TOK_EQ && !isCompound && !isInc) return false;

    advance();   // 吃掉运算符

    Variant rhs(0LL);
    if (!isInc) rhs = parseExpr();
    if (!g_exec) return true;   // 只解析不执行的分支

    Variant *pslot = findVarRef(nm);
    if (!pslot)
    {
        perr("undefined var %s\n", nm.c_str());
        return true;
    }
    Variant pv = *pslot;
    if (pv.tag != Variant::TAG_PTR)
    {
        perr("*%s: not a pointer\n", nm.c_str());
        return true;
    }

    Variant cur = ptrRead(pv, true);
    Variant newVal(0LL);
    if (isInc)                        newVal = plus ? opAdd(cur, Variant(1LL)) : opSub(cur, Variant(1LL));
    else if (op == TOK_EQ)            newVal = rhs;
    else if (op == TOK_PLUS_EQ)       newVal = opAdd(cur, rhs);
    else if (op == TOK_MINUS_EQ)      newVal = opSub(cur, rhs);
    else if (op == TOK_STAR_EQ)       newVal = opMul(cur, rhs);
    else if (op == TOK_SLASH_EQ)      newVal = opDiv(cur, rhs);
    else if (op == TOK_NCASSIGN)      newVal = (cur.tag == Variant::TAG_NULL) ? rhs : cur;
    else if (op == TOK_SHL_EQ)        newVal = shiftCalc(cur, toInt(rhs), true);
    else if (op == TOK_SHR_EQ)        newVal = shiftCalc(cur, toInt(rhs), false);
    else if (op == TOK_BITAND_EQ)     newVal = bitCalc(cur, rhs, '&');
    else if (op == TOK_BITOR_EQ)      newVal = bitCalc(cur, rhs, '|');
    else if (op == TOK_XOR_EQ)        newVal = bitCalc(cur, rhs, '^');
    else                              newVal = opMod(cur, rhs);

    ptrWrite(pv, newVal, true);
    return true;
}

void Parser::skipSeparators()
{
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        advance();
}

void Parser::skipNewlines()
{
    while (current.type == TOK_NEWLINE)
        advance();
}

// ':' 后面的语句块：缩进块 或 同行单条语句
void Parser::parseSuite(bool exec)
{
    bool outer = g_exec;

    if (current.type == TOK_NEWLINE)
    {
        advance();
        if (current.type != TOK_INDENT)
        {
            int nc = g_lineIndent;
            if (nc <= g_colonIndent)
                perr("expected an indented block after ':' (next line indent %d, same as or shallower than %d; Tab counts as 4 spaces)\n", nc, g_colonIndent);
            else
                perr("expected an indented block after ':'\n");
            return;
        }
        advance();

        g_exec = outer && exec;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            // break/continue 之后剩下的语句只解析、不执行
            g_exec = outer && exec && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
        return;
    }

    // 同行单条语句：if cond: stmt
    g_exec = outer && exec;
    parseStmt();
    g_exec = outer;
    // 行尾的 NEWLINE 故意不吃，留给外层（parseProgram / elif 链）去跳
}

// '{' 后面的语句块（C 风格）
void Parser::parseBraceSuite(bool exec)
{
    advance();   // 吃掉 '{'
    parseBraceBody(exec);
}

// 已经吃掉 '{'，这里跑到配对的 '}'（含吃掉 '}'）
void Parser::parseBraceBody(bool exec, bool newScope)
{
    bool outer = g_exec;

    if (newScope)
    {
        frames.push_back({});        // {} 块自己一层作用域：块里新声明的变量出块就没了
        frameLevel.push_back(true);
    }

    g_exec = outer && exec;
    while (current.type != TOK_EOF && current.type != TOK_RBRACE)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            advance();
            continue;
        }
        // break/continue 之后剩下的语句只解析、不执行
        g_exec = outer && exec && g_flow == FLOW_NORMAL;
        parseStmt();
    }
    if (current.type == TOK_RBRACE) advance();
    if (newScope)
    {
        frames.pop_back();
        frameLevel.pop_back();
    }
    g_exec = outer;
}

// 循环后面的可选 else：while cond { ... } else { ... }
// 有的话把块体 token 录进 elseToks（只解析不执行），返回 true
bool Parser::parseLoopElse(std::vector<Token> &elseToks)
{
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_ELSE)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    advance();   // 吃掉 else

    // 先把块的开头（':' / '{'）吃掉，再开始录 —— 否则分隔符会被录进块体
    int mode;   // 0 = ':'，1 = '{'，2 = 直接换行进缩进块
    if (current.type == TOK_COLON) { advance(); mode = 0; }
    else if (current.type == TOK_LBRACE) { advance(); mode = 1; }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT) mode = 2;
    else
    {
        perr("need ':' or '{' after loop else\n");
        return true;
    }

    bool savedRec = lex.recording;
    bool savedExec = g_exec;
    lex.recFrames.push_back(&elseToks);
    lex.recording = true;
    g_exec = false;              // 先只录不跑，循环结束后再决定要不要执行

    if (mode == 1)
    {
        parseBraceBody(false);
    }
    else if (mode == 0)
    {
        parseSuite(false);
    }
    else
    {
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
    }

    g_exec = savedExec;
    lex.recording = savedRec;
    lex.recFrames.pop_back();
    return true;
}

// 把录好的一段 token 当成语句块重放执行（while 第 2 轮往后用）
// 抽成自由函数，生成器 fiber 里也要用（那里没有 Parser 实例）
void execTokenBlockFree(const std::vector<Token> &toks)
{
    Lexer sub("");
    sub.replayMode = true;
    sub.replaySrc = &toks;
    Parser p(sub);

    // 这一层块登记进块栈（goto 从内往外找标签用）
    GotoBlock blk;
    blk.id = ++g_gotoSeq;
    blk.replay = true;
    blk.funcDepth = g_funcDepth;
    blk.lex = nullptr;
    scanBlockLabels(toks, blk.labels);
    unsigned long long myId = blk.id;
    g_gotoBlocks.push_back(blk);

    while (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI || p.current.type == TOK_INDENT)
        p.advance();

    bool savedExec = g_exec;
    while (true)
    {
        // goto 的检测必须排在「块结束」判断之前：goto 正好是最后一条语句时，
        // current 已经是 EOF / '}'，先判结束就把这次跳转吞了
        if (g_flow == FLOW_GOTO)
        {
            if (g_gotoTargetBlock == myId)
            {
                // 落到本块：把执行位置拨回标签处，接着往下跑
                g_flow = FLOW_NORMAL;
                p.lex.replayIdx = g_gotoTargetPos;
                p.current = p.lex.nextToken();
                if (getenv("ESC_GOTO_DEBUG"))
                    fprintf(stderr, "[goto] land(free) block #%llu -> idx %zu\n", (unsigned long long)myId, g_gotoTargetPos);
                continue;
            }
            break;   // 跳往外层块，本块立刻收手（token 不用再走）
        }
        if (p.current.type == TOK_EOF || p.current.type == TOK_DEDENT ||
            p.current.type == TOK_RBRACE)
            break;
        if (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI)
        {
            p.advance();
            continue;
        }
        g_exec = savedExec && g_flow == FLOW_NORMAL;
        size_t before = p.lex.replayIdx;
        p.parseStmt();
        if (p.lex.replayIdx == before) break;   // 解析卡住不前进，直接收手，别死循环
    }
    g_exec = savedExec;
    if (!g_gotoBlocks.empty() && g_gotoBlocks.back().id == myId) g_gotoBlocks.pop_back();
    if (p.current.type == TOK_RBRACE) p.advance();
}

// ---------------------------------------------------------------
// 循环体「一条简单语句」的预编译执行
//   慢路径每轮把 body 的 token 重新走一遍 词法→语法→求值，一条
//   `s = s + i % 7` 就是 4.5µs。这里在进循环前把这种语句编译成
//   一串后缀（RPN」）操作，之后每轮只做「读变量 → opAdd/opMul → 写回」。
//   只认三类形态，认不出或多于一条语句就整块退回原路径：
//     1) IDENT = 由 IDENT / 数字 用 + - * / % 连起来的表达式
//     2) IDENT.push(由数字 / IDENT 组成的单值表达式)
//   判定「能不能直接写回」也严格：新值与目标原值的类型必须一致且都是
//   普通 int/float，否则当轮退回慢路径（慢路径会做声明类型检查）。
// ---------------------------------------------------------------
