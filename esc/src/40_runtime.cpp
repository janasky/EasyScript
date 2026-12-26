struct FastPlanOp
{
    int kind = 0;          // 0=读变量 1=常量 2=运算符
    std::string name;      // kind 0
    Variant cst;           // kind 1
    TokenType op = TOK_PLUS;   // kind 2
};

struct FastBodyPlan
{
    bool ok = false;
    int kind = 0;                    // 1 = IDENT = expr；2 = IDENT.push(expr)
    std::string target;
    std::vector<FastPlanOp> ops;
};

static bool fpSkipStruct(const Token &t)
{
    return t.type == TOK_NEWLINE || t.type == TOK_SEMI || t.type == TOK_INDENT ||
           t.type == TOK_DEDENT || t.type == TOK_LBRACE || t.type == TOK_RBRACE;
}

static bool fpAtom(const std::vector<const Token *> &ts, size_t &i, std::vector<FastPlanOp> &out)
{
    if (i >= ts.size()) return false;
    const Token &t = *ts[i];
    if (t.type == TOK_IDENT)
    {
        FastPlanOp o;
        o.kind = 0;
        o.name = t.strVal;
        out.push_back(o);
        i++;
        return true;
    }
    if (t.type == TOK_NUMBER)
    {
        FastPlanOp o;
        o.kind = 1;
        o.cst = t.hasInt ? Variant(t.intVal) : Variant(t.numberVal);
        out.push_back(o);
        i++;
        return true;
    }
    return false;
}

static bool fpMulLevel(const std::vector<const Token *> &ts, size_t &i, std::vector<FastPlanOp> &out)
{
    if (!fpAtom(ts, i, out)) return false;
    while (i < ts.size())
    {
        TokenType op = ts[i]->type;
        if (op != TOK_STAR && op != TOK_SLASH && op != TOK_PERCENT) break;
        i++;
        if (!fpAtom(ts, i, out)) return false;
        FastPlanOp o;
        o.kind = 2;
        o.op = op;
        out.push_back(o);
    }
    return true;
}

static bool fpAddLevel(const std::vector<const Token *> &ts, size_t &i, std::vector<FastPlanOp> &out)
{
    if (!fpMulLevel(ts, i, out)) return false;
    while (i < ts.size())
    {
        TokenType op = ts[i]->type;
        if (op != TOK_PLUS && op != TOK_MINUS) break;
        i++;
        if (!fpMulLevel(ts, i, out)) return false;
        FastPlanOp o;
        o.kind = 2;
        o.op = op;
        out.push_back(o);
    }
    return true;
}

static FastBodyPlan analyzeFastBody(const std::vector<Token> &toks)
{
    FastBodyPlan plan;
    std::vector<const Token *> ts;
    ts.reserve(toks.size());
    for (auto &t : toks)
        if (!fpSkipStruct(t)) ts.push_back(&t);
    if (ts.size() < 3) return plan;

    // 形态二：NAME . push ( expr )
    if (ts.size() >= 6 && ts[0]->type == TOK_IDENT && ts[1]->type == TOK_DOT &&
        ts[2]->type == TOK_IDENT && ts[2]->strVal == "push" && ts[3]->type == TOK_LPAREN)
    {
        size_t i = 4;
        std::vector<FastPlanOp> ops;
        if (!fpAddLevel(ts, i, ops)) return plan;
        if (i + 1 != ts.size() || ts[i]->type != TOK_RPAREN) return plan;
        plan.ok = true;
        plan.kind = 2;
        plan.target = ts[0]->strVal;
        plan.ops = std::move(ops);
        return plan;
    }

    // 形态一：NAME = expr
    if (ts[1]->type != TOK_EQ) return plan;
    size_t i = 2;
    std::vector<FastPlanOp> ops;
    if (!fpAddLevel(ts, i, ops)) return plan;
    if (i != ts.size()) return plan;     // 后面还有 token（多条语句 / 多余符号）就不认
    plan.ok = true;
    plan.kind = 1;
    plan.target = ts[0]->strVal;
    plan.ops = std::move(ops);
    return plan;
}

// 按后缀指令求值；失败返回 false（调用方退回慢路径）
static bool evalFastOps(const std::vector<FastPlanOp> &ops, std::vector<Variant> &st)
{
    st.clear();
    st.reserve(ops.size());
    for (auto &o : ops)
    {
        if (o.kind == 1)
        {
            st.push_back(o.cst);
            continue;
        }
        if (o.kind == 0)
        {
            Var *e = findVarEntry(o.name);
            if (!e) return false;
            st.push_back(varValue(*e));
            continue;
        }
        if (st.size() < 2) return false;
        Variant b = std::move(st.back());
        st.pop_back();
        Variant a = std::move(st.back());
        st.pop_back();
        Variant r;
        switch (o.op)
        {
            case TOK_PLUS:    r = opAdd(a, b); break;
            case TOK_MINUS:   r = opSub(a, b); break;
            case TOK_STAR:    r = opMul(a, b); break;
            case TOK_SLASH:   r = opDiv(a, b); break;
            default:          r = opMod(a, b); break;
        }
        st.push_back(std::move(r));
    }
    return st.size() == 1;
}

static bool execFastBody(const FastBodyPlan &plan)
{
    if (!plan.ok) return false;
    std::vector<Variant> st;
    if (!evalFastOps(plan.ops, st)) return false;

    Var *e = findVarEntry(plan.target);
    if (!e || e->isConst) return false;

    if (plan.kind == 2)
    {
        Variant *slot = varSlot(*e);
        if (slot->tag != Variant::TAG_ARRAY) return false;
        arrOf(*slot).push_back(std::move(st[0]));
        return true;
    }

    // 赋值：只有「新值与旧值同类、且都是普通 int/float」才直接写回，
    // 其余（跨类型、big、decimal、对象…）交给慢路径做声明类型检查
    Variant *slot = varSlot(*e);
    if (slot->tag != st[0].tag) return false;
    if (slot->tag != Variant::TAG_INT && slot->tag != Variant::TAG_FLOAT) return false;
    *slot = std::move(st[0]);
    return true;
}

void Parser::execTokenBlock(const std::vector<Token> &toks)
{
    execTokenBlockFree(toks);
}

// ---------- 函数体「只有一个 return 表达式」的快路径 ----------
// 函数调用一次要 bindFrame + 逐 token 走 execTokenBlock，`func add(a, b) { return a + b }`
// 这种最常见的形态每调用一次都在重走一遍解析。这里把它的 body 预编译成后缀指令，
// 调用时直接用实参算：不建帧、不进 token 循环。任何一条不满足就退回慢路径，语义不变。
struct FastRetPlan
{
    bool ok = false;
    TokenType retType = TOK_IDENT;   // 声明的返回类型，算完再按它转一次（和慢路径一致）
    bool retAsBool = false;          // 返回类型写的是 bool
    std::vector<FastPlanOp> ops;
    std::vector<int> argIdx;         // ops 里每个「读变量」对应的实参下标，按出现顺序
    std::vector<TokenType> argDecl;  // 对应实参的声明类型：进快路径前先按声明转，和建帧一致
};

// fidx -> 计划（函数重定义时清空）。
// 每线程一份：这份缓存只由 FuncDef 内容决定，是纯函数结果，各线程各算一份完全等价；
// 共享一份的话，worker 和主线程同时 emplace 就是这个 unordered_map 的堆损坏。
static thread_local std::unordered_map<size_t, FastRetPlan> g_retPlans;

static FastRetPlan analyzeReturnBody(const FuncDef &def)
{
    FastRetPlan plan;
    if (def.varargs) return plan;
    if (def.params.empty()) return plan;
    if (!def.defers.empty() || !def.statics.empty()) return plan;
    if (!def.captured.empty() || !def.capBox.empty()) return plan;
    for (char b : def.byRef) if (b) return plan;                    // 引用参数要写回帧
    for (bool hd : def.hasDefault) if (hd) return plan;             // 默认值要在帧里算
    if (!def.hasDefault.empty() && def.hasDefault.size() != def.params.size()) return plan;
    if (!def.retTypeName.empty() && def.retTypeName != "bool" &&
        def.retTypeName != "int" && def.retTypeName != "float") return plan;
    if (def.retType != TOK_IDENT && def.retType != TOK_VOID &&
        def.retType != TOK_INT && def.retType != TOK_FLOAT) return plan;
    for (auto &tn : def.paramTypeName)
        if (!tn.empty() && tn != "int" && tn != "float" && tn != "number") return plan;

    std::vector<const Token *> ts;
    ts.reserve(def.body.size());
    for (auto &t : def.body)
        if (!fpSkipStruct(t)) ts.push_back(&t);
    if (ts.size() < 4) return plan;
    if (!(ts[0]->type == TOK_RETURN || (ts[0]->type == TOK_IDENT && ts[0]->strVal == "return"))) return plan;

    size_t i = 1;
    std::vector<FastPlanOp> ops;
    if (!fpAddLevel(ts, i, ops)) return plan;
    if (i != ts.size()) return plan;

    std::vector<int> idx;
    std::vector<TokenType> decls;
    for (auto &o : ops)
    {
        if (o.kind != 0) continue;
        int k = -1;
        for (size_t j = 0; j < def.params.size(); j++)
            if (def.params[j].second == o.name) { k = (int)j; break; }
        if (k < 0) return plan;
        idx.push_back(k);
        std::string tn = (k < (int)def.paramTypeName.size()) ? def.paramTypeName[k] : std::string();
        decls.push_back(tn == "int" ? TOK_INT : (tn == "float" ? TOK_FLOAT : TOK_IDENT));
    }
    // 用户若给 + - * / % 写过顶层 operator 重载（int/float 也可能被接管），快路径一律让位
    for (auto &o : ops)
    {
        if (o.kind != 2) continue;
        std::string sym = o.op == TOK_PLUS ? "+" : o.op == TOK_MINUS ? "-" :
                          o.op == TOK_STAR ? "*" : o.op == TOK_SLASH ? "/" : "%";
        if (g_userOps.find(sym + "#2") != g_userOps.end()) return plan;
    }

    plan.ok = true;
    plan.ops = std::move(ops);
    plan.argIdx = std::move(idx);
    plan.argDecl = std::move(decls);
    plan.retType = def.retType;
    plan.retAsBool = (def.retTypeName == "bool");
    return plan;
}

static const FastRetPlan &retPlanFor(size_t fidx, const FuncDef &def)
{
    auto it = g_retPlans.find(fidx);
    if (it != g_retPlans.end()) return it->second;
    return g_retPlans.emplace(fidx, analyzeReturnBody(def)).first->second;
}

// 直接用实参算结果；类型只认普通 int/float，其它一律失败让慢路径接手
// 栈用定长数组（表达式深度不会过 8），不建帧、不分配 vector，单次调用只剩几条指令
static bool evalFastRet(const FastRetPlan &plan, const std::vector<Variant> &args, Variant &out)
{
    if (!plan.ok) return false;
    if (plan.ops.size() > 16) return false;
    Variant st[16];
    size_t sp = 0;
    size_t ai = 0;
    for (auto &o : plan.ops)
    {
        if (o.kind == 1) { st[sp++] = o.cst; continue; }
        if (o.kind == 0)
        {
            if (ai >= plan.argIdx.size()) return false;
            int k = plan.argIdx[ai++];
            if (k < 0 || k >= (int)args.size()) return false;
            const Variant &v = args[k];
            if (v.tag != Variant::TAG_INT && v.tag != Variant::TAG_FLOAT) return false;
            TokenType dt = (ai - 1 < plan.argDecl.size()) ? plan.argDecl[ai - 1] : TOK_IDENT;
            if (dt == TOK_INT && v.tag != Variant::TAG_INT) st[sp++] = asIntSlot(v);
            else if (dt == TOK_FLOAT && v.tag != Variant::TAG_FLOAT) st[sp++] = Variant(toDouble(v));
            else st[sp++] = v;
            continue;
        }
        if (sp < 2) return false;
        Variant b = std::move(st[--sp]);
        Variant a = std::move(st[--sp]);
        // 除零/取模零要按原路径报错并中断，这里直接放手让慢路径去报（别在快路径里 perr 半截）
        if ((o.op == TOK_SLASH || o.op == TOK_PERCENT) && toDouble(b) == 0.0) return false;
        Variant r;
        switch (o.op)
        {
            case TOK_PLUS:  r = opAdd(a, b); break;
            case TOK_MINUS: r = opSub(a, b); break;
            case TOK_STAR:  r = opMul(a, b); break;
            case TOK_SLASH: r = opDiv(a, b); break;
            default:        r = opMod(a, b); break;
        }
        st[sp++] = std::move(r);
    }
    if (sp != 1) return false;
    if (st[0].tag != Variant::TAG_INT && st[0].tag != Variant::TAG_FLOAT) return false;
    Variant r = std::move(st[0]);
    if (plan.retType == TOK_INT || plan.retType == TOK_FLOAT || plan.retAsBool)
        r = convByDecl(plan.retType == TOK_IDENT ? TOK_INT : plan.retType, r, false, plan.retAsBool);
    out = std::move(r);
    return true;
}

// 快路径自己记一次 profile（不建帧就没有 ProfTimer 的结点，这里补上同样的账）
static inline void profAddFast(const std::string &k, long long t0)
{
    double total = (double)(profNowNs() - t0);
    {
        std::lock_guard<std::mutex> plk(g_profMutex);
        ProfEntry &e = g_prof[k];
        e.calls++;
        e.ns += total;
        e.selfNs += total;
    }
    if (!g_profStack.empty()) g_profStack.back().childNs += total;
}

// 调用路径共用：命中就返回 true（结果已放进 out），否则 false 走原逻辑
static bool tryFastReturn(size_t fidx, const FuncDef &def, std::vector<Variant> &args, Variant &out)
{
    // 调试会话必须能停进函数体，快路径跳过了语句循环 → 断点/单步全失效；--trace 同理
    if (g_debugMode || g_trace) return false;
    const FastRetPlan &plan = retPlanFor(fidx, def);
    if (!plan.ok) return false;
    long long t0 = g_profMode ? profNowNs() : 0;
    if (!evalFastRet(plan, args, out)) return false;
    if (g_profMode) profAddFast(def.name, t0);
    return true;
}

// ---------- 生成器 fiber ----------
// 生成器函数体在它自己的 fiber 上跑：yield 时切回调用方，下次 next 再切回来。
// C++ 调用栈由 fiber 自己保留，所以「停在 yield 处、下次接着跑」不用手工状态机。
static void ESC_STDCALL genFiberProc(void *p)
{
    GenState *g = (GenState *)p;

    // 这时 frames 已经是生成器自己的上下文（genNext 装好的）
    frames.push_back(g->frame);
    frameLevel.push_back(false);
    g_flow = FLOW_NORMAL;
    g_exec = true;
    g_funcDepth++;
    g_curRetVoid = g->retVoid;
    g_callStack.push_back({g->fname, g->callLine});
    g_modScope.push_back(g->modScopeVal);
    g_modCtx.push_back(g->modKey);

    g_deferFrames.push_back({});
    // 生成器里没接住的错误不能穿过 fiber 边界（会 terminate），在这儿兜住报出来
    try
    {
        execTokenBlockFree(g->body);
        std::vector<std::vector<Token>> defs = g->defers;
        if (!g_deferFrames.empty())
        {
            for (auto &d : g_deferFrames.back()) defs.push_back(d);
            g_deferFrames.pop_back();
        }
        for (int i = (int)defs.size() - 1; i >= 0; i--)
        {
            Variant savedRet = g_retVal;
            FlowState savedFl = g_flow;
            bool se = g_exec;
            g_exec = true;
            g_flow = FLOW_NORMAL;
            execTokenBlockFree(defs[i]);
            if (g_flow != FLOW_RETURN) g_flow = savedFl;
            g_retVal = savedRet;
            g_exec = se;
        }
    }
    catch (EvalError &e)
    {
        // 别在这儿报：交给调用方的 next() 去报或者去 catch（fiber 里不能再抛出去）
        g->hasError = true;
        g->errVal = e.fromThrow ? g_throwVal : Variant(e.msg);
        if (!g_deferFrames.empty()) g_deferFrames.pop_back();
        g_flow = FLOW_NORMAL;
    }
    catch (...)
    {
        g->hasError = true;
        g->errVal = Variant("error inside generator " + g->fname);
        if (!g_deferFrames.empty()) g_deferFrames.pop_back();
        g_flow = FLOW_NORMAL;
    }

    g_flow = FLOW_NORMAL;
    if (!g_modCtx.empty()) g_modCtx.pop_back();
    if (!g_modScope.empty()) g_modScope.pop_back();
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    g->done = true;
    g->hasValue = false;
    escFiberSwitch(g->mainFiber);       // 回调用方；这句之后本 fiber 就结束了
    for (;;) escFiberSwitch(g->mainFiber);
}

// 取生成器的下一个值：真 = 有值（放在 g->value），假 = 生成器结束了
static bool genNext(std::shared_ptr<GenState> gsp)
{
    GenState *g = gsp.get();
    if (!g || g->done) return false;

    if (!g->genFiber)
    {
        if (!g_curFiberHandle) g_curFiberHandle = escFiberNewThread();
        if (!g_curFiberHandle)
        {
#ifdef ESC_WASM
            // 浏览器里没有协程上下文（wasm 没有 ucontext / Fiber），生成器只能报不可用。
            // 报错里直接给替代写法，省得用户以为是语法写错了。
            perr("generators need a fiber to switch stacks, and wasm has none; "
                 "collect the values into an array instead (or run this natively)\n");
#else
            perr("cannot switch this thread to a fiber, generator unavailable\n");
#endif
            g->done = true;
            return false;
        }
        g->mainFiber = g_curFiberHandle;
        g->genFiber = escFiberCreate(4 * 1024 * 1024, genFiberProc, g);
        if (!g->genFiber)
        {
            perr("cannot create generator fiber\n");
            g->done = true;
            return false;
        }
    }

    g->hasValue = false;

    // 调用方上下文：整体挪出来（vector move 不搬元素，指针型变量不会失效）
    std::vector<std::vector<Var>> mFrames = std::move(frames); frames.clear();
    std::vector<bool> mLevel = std::move(frameLevel); frameLevel.clear();
    FlowState mFlow = g_flow;
    Variant mRet = g_retVal;
    bool mExec = g_exec;
    std::vector<CallFrameInfo> mStack = std::move(g_callStack); g_callStack.clear();
    std::vector<std::shared_ptr<DictT>> mScope = std::move(g_modScope); g_modScope.clear();
    std::vector<std::string> mCtx = std::move(g_modCtx); g_modCtx.clear();
    std::vector<std::vector<std::vector<Token>>> mDefers = std::move(g_deferFrames); g_deferFrames.clear();
    bool mRetVoid = g_curRetVoid;
    int mDepth = g_funcDepth;
    bool mVoidCall = g_voidCall, mMethodCall = g_methodCall;
    std::string mClass = g_curClass;
    GenState *mGen = g_curGen;
    std::string mErrStack = g_lastErrStack;
    int mErrLine = g_lastErrLine;

    // 生成器上下文：装回去
    frames = std::move(g->frames); g->frames.clear();
    frameLevel = std::move(g->frameLevel); g->frameLevel.clear();
    g_flow = g->flow;
    g_retVal = g->retVal;
    g_exec = g->exec;
    g_callStack = std::move(g->callStack); g->callStack.clear();
    g_modScope = std::move(g->modScope); g->modScope.clear();
    g_modCtx = std::move(g->modCtx); g->modCtx.clear();
    g_deferFrames = std::move(g->deferFrames); g->deferFrames.clear();
    g_curRetVoid = g->curRetVoid;
    g_funcDepth = g->funcDepth;
    g_voidCall = g->voidCall;
    g_methodCall = g->methodCall;
    g_curClass = g->curClass;
    g_curGen = g;

    void *prevFiber = g_curFiberHandle;
    g_curFiberHandle = g->genFiber;
    escFiberSwitch(g->genFiber);
    g_curFiberHandle = prevFiber;

    // 生成器上下文：收回来
    g->frames = std::move(frames); frames.clear();
    g->frameLevel = std::move(frameLevel); frameLevel.clear();
    g->flow = g_flow;
    g->retVal = g_retVal;
    g->exec = g_exec;
    g->callStack = std::move(g_callStack); g_callStack.clear();
    g->modScope = std::move(g_modScope); g_modScope.clear();
    g->modCtx = std::move(g_modCtx); g_modCtx.clear();
    g->deferFrames = std::move(g_deferFrames); g_deferFrames.clear();
    g->curRetVoid = g_curRetVoid;
    g->funcDepth = g_funcDepth;
    g->voidCall = g_voidCall;
    g->methodCall = g_methodCall;
    g->curClass = g_curClass;

    // 方法生成器：yield 之间改过的字段要立刻同步回调用方的对象
    // （和普通方法调用末尾的 *selfSlot = self 是一回事；对象在生成器存活期间不能销毁）
    if (g->selfSlot && !g->frames.empty() && !g->frames.back().empty())
    {
        Variant tv = varValue(g->frames.back()[0]);
        if (tv.tag == Variant::TAG_OBJ) *g->selfSlot = tv;
    }

    // 调用方上下文：还回去
    frames = std::move(mFrames);
    frameLevel = std::move(mLevel);
    g_flow = mFlow;
    g_retVal = mRet;
    g_exec = mExec;
    g_callStack = std::move(mStack);
    g_modScope = std::move(mScope);
    g_modCtx = std::move(mCtx);
    g_deferFrames = std::move(mDefers);
    g_curRetVoid = mRetVoid;
    g_funcDepth = mDepth;
    g_voidCall = mVoidCall;
    g_methodCall = mMethodCall;
    g_curClass = mClass;
    g_curGen = mGen;
    g_lastErrStack = mErrStack;
    g_lastErrLine = mErrLine;

    // 生成器里炸了：在调用方这边报出去（在 try 里就当 throw 交给 catch）
    if (g->hasError)
    {
        g->hasError = false;
        std::string what = toStr(g->errVal);
        if (g_throwErrors)
        {
            g_throwVal = g->errVal;
            EvalError te;
            te.fromThrow = true;
            te.msg = what;
            te.line = g->callLine;
            throw te;
        }
        perr("uncaught error in generator %s: %s\n", g->fname.c_str(), what.c_str());
    }

    return g->hasValue;
}

void Parser::execTokenBlockWith(Lexer &sub)
{
    Parser p(sub);
    // 跳过块的入口：NEWLINE / ';'，以及块体自身的那个 INDENT（只跳最外层一个）
    while (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI || p.current.type == TOK_INDENT)
        p.advance();

    // 块栈登记：热循环复用同一个 Lexer，块身份就用它的地址
    GotoBlock blk;
    blk.id = ++g_gotoSeq;
    blk.replay = true;
    blk.funcDepth = g_funcDepth;
    blk.lex = &sub;
    if (sub.replaySrc) scanBlockLabels(*sub.replaySrc, blk.labels);
    unsigned long long myId = blk.id;
    g_gotoBlocks.push_back(blk);

    bool savedExec = g_exec;
    while (true)
    {
        // goto 检测排在块结束判断之前（goto 是最后一条语句时 current 已是 EOF / '}'）
        if (g_flow == FLOW_GOTO)
        {
            if (g_gotoTargetBlock == myId)
            {
                g_flow = FLOW_NORMAL;
                p.lex.replayIdx = g_gotoTargetPos;
                p.current = p.lex.nextToken();
                if (getenv("ESC_GOTO_DEBUG"))
                    fprintf(stderr, "[goto] land block #%llu -> idx %zu\n", (unsigned long long)myId, g_gotoTargetPos);
                continue;
            }
            break;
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

// 把一段 token 当表达式求值（默认参数这种「延迟求值」用）
Variant evalTokenExpr(const std::vector<Token> &toks, bool &ok)
{
    ok = false;
    if (toks.empty()) return Variant(0LL);
    Lexer sub("");
    sub.replayMode = true;
    sub.replaySrc = &toks;
    Parser p(sub);
    while (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI || p.current.type == TOK_EOF)
    {
        if (p.current.type == TOK_EOF) break;
        p.advance();
    }
    Variant v = p.parseExpr();
    ok = true;
    return v;
}

// 执行函数体，之后按 LIFO 把 defer 的块跑掉
void runWithDefers(Parser &runner, const std::vector<Token> &body,
                   const std::vector<std::vector<Token>> &defers = {},
                   const std::vector<StaticVar> &statics = {})
{
    // static 局部：从全局表注入本帧，函数结束再写回
    size_t injected = 0;
    if (!frames.empty())
    {
        for (auto &sv : statics)
        {
            Variant v(0LL);
            auto it = g_funcStatics.find(sv.key);
            if (it != g_funcStatics.end()) v = it->second;
            else if (!sv.defToks.empty())
            {
                bool okd = false;
                v = evalTokenExpr(sv.defToks, okd);
            }
            frames.back().push_back(makeVar(sv.name, typedByDecl(sv.type, v)));
            injected++;
        }
    }

    g_deferFrames.push_back({});
    runner.execTokenBlock(body);
    std::vector<std::vector<Token>> defs = defers;
    if (!g_deferFrames.empty())
    {
        for (auto &d : g_deferFrames.back()) defs.push_back(d);
        g_deferFrames.pop_back();
    }
    for (int i = (int)defs.size() - 1; i >= 0; i--)
    {
        Variant savedRet = g_retVal;
        FlowState savedFl = g_flow;
        bool savedExec = g_exec;
        g_exec = true;
        g_flow = FLOW_NORMAL;
        runner.execTokenBlock(defs[i]);
        if (g_flow != FLOW_RETURN) g_flow = savedFl;
        g_retVal = savedRet;
        g_exec = savedExec;
    }

    // static 局部：把这一帧里改过的值写回全局表，再把注入的变量摘掉
    if (injected > 0 && !frames.empty())
    {
        size_t base = frames.back().size() - injected;
        for (size_t i = 0; i < injected; i++)
            g_funcStatics[statics[i].key] = varValue(frames.back()[base + i]);
        frames.back().resize(base);
    }
}

// 带标签的 break/continue 要不要往外层交
bool flowPassesOut(const std::string &myLabel)
{
    return !g_breakLabel.empty() && g_breakLabel != myLabel;
}

void Parser::parseWhile()
{
    // until cond { } 就是 while !cond：只在两处求值点取反，其余逻辑完全复用
    const bool negate = (current.type == TOK_UNTIL);
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // 吃掉 while / until

    // while var v = expr { }：每轮重新求值，拿到 null 就停，不是 null 就把值绑给 v
    // （if var / if let 那套的循环版；body 里直接能用 v，不用自己在末尾再取一次）
    bool isLet = false;
    std::string letName;
    if (current.type == TOK_LET || current.type == TOK_VAR)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("need a name after while var\n");
            return;
        }
        letName = current.strVal;
        advance();
        if (current.type != TOK_EQ)
        {
            perr("need '=' after while var name\n");
            return;
        }
        advance();
        isLet = true;
    }

    // ---------- 条件：解析一次，同时把 token 录下来，之后每轮重放重算 ----------
    std::vector<Token> condToks;

    bool savedRec = lex.recording;
    lex.recFrames.push_back(&condToks);
    lex.recording = true;
    Variant cond = parseExpr();
    lex.recFrames.pop_back();
    lex.recording = savedRec;

    bool brace;
    if (current.type == TOK_COLON) brace = false;
    else if (current.type == TOK_LBRACE) brace = true;
    else
    {
        perr("need ':' or '{' after %s condition\n", negate ? "until" : "while");
        return;
    }

    // var 绑定的真值就是「不是 null」，不然 isTruthy(0) 也会停
    auto condOk = [&](const Variant &c) {
        if (isLet) return negate ? (c.tag == Variant::TAG_NULL) : (c.tag != Variant::TAG_NULL);
        return negate ? !isTruthy(c) : isTruthy(c);
    };
    bool runFirst = outer && condOk(cond);

    // ':' / '{' 不属于循环体，先换掉再开始录
    advance();

    // ---------- 循环体：先走一遍（要不要真执行由条件决定），同时录下来 ----------
    g_loopDepth++;   // 这一遍解析期间，循环体里的 break/continue 是合法的
    std::vector<Token> bodyToks;
    bool savedRec2 = lex.recording;
    bool savedExecBody = g_exec;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    // 只录不执行：第一轮也交给重放（和后面每轮走同一条路径），
    // 这样 body 里的 label / goto 才有块可落，不会漏到外层去
    g_exec = false;
    bool savedRecOnly = g_recOnly;
    g_recOnly = true;      // 粘住：这一遍里被调用到的用户函数也不能顺手把副作用做了
    if (brace) parseBraceBody(false);
    else parseSuite(false);
    g_recOnly = savedRecOnly;
    g_exec = savedExecBody;
    lex.recFrames.pop_back();
    lex.recording = savedRec2;
    g_loopDepth--;

    // ---------- 可选的 else（正常走完、没 break 才执行）----------
    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;   // 在没执行的分支里，只解析一遍就够了

    // 第一轮：和后面每轮一样走重放
    if (runFirst && g_flow == FLOW_NORMAL)
    {
        if (isLet && g_exec) declareLocal(letName, cond);   // body 里要用 v
        g_loopDepth++;          // 重放时 break/continue 仍然要在循环里
        execTokenBlock(bodyToks);
        g_loopDepth--;
        if (g_flow == FLOW_RETURN) return;
        if (g_flow == FLOW_GOTO) return;          // 跳往外层块，flow 原样上交
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) return;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            return;          // break 出来的，不跑 else
        }
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
    }

    // ---------- 之后每轮：重算条件 → 重放循环体 ----------
    bool broke = false;
    g_loopDepth++;
    while (true)
    {
        Lexer clex("");
        clex.replayMode = true;
        clex.replayTokens = condToks;
        Parser cp(clex);
        {
            Variant cvR = cp.parseExpr();
            if (!condOk(cvR)) break;
            if (isLet && g_exec) declareLocal(letName, cvR);   // 每轮换新值
        }

        execTokenBlock(bodyToks);

        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_GOTO) { g_loopDepth--; return; }   // 跳到本块外面去了，交给外层
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;   // 直接下轮重算条件
        }
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL)
        execTokenBlock(elseToks);
}


// repeat n { ... }：循环体跑 n 次
void Parser::parseRepeat()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // repeat

    long long n = toInt(parseExpr());
    bool brace;
    if (current.type == TOK_COLON)
    {
        advance();
        brace = (current.type == TOK_LBRACE);   // repeat 3: { ... } 也认
        if (brace) advance();
    }
    else if (current.type == TOK_LBRACE) { brace = true; advance(); }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT) brace = false;   // repeat n 换行 + 缩进体
    else
    {
        perr("need ':' or '{' after repeat count\n");
        return;
    }

    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(outer && n > 0);
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT)
    {
        // 缩进块形式：repeat 3 换行 + 缩进体
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        bool run1 = outer && n > 0;
        g_exec = run1;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            g_exec = run1 && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
    }
    else
    {
        // 单行形式：repeat 3: stmt。多行体请用 { }，别写成缩进续行（会被漏掉）
        bool run1 = outer && n > 0;
        g_exec = run1;
        parseStmt();
        g_exec = outer;
        int nextIndent = -1;
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            Lexer::Snap s1 = lex.snapshot();
            Token t1 = current;
            markRecord();
            advance();
            nextIndent = g_lineIndent;
            lex.restore(s1);
            current = t1;
            rollbackRecord();
        }
        if (nextIndent > g_colonIndent)
        {
            lex.recFrames.pop_back();
            lex.recording = savedRec;
            g_loopDepth--;
            perr("only one statement after 'repeat :', use { } for a multi-line body\n");
            return;
        }
    }
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_loopDepth--;

    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;
    if (g_flow == FLOW_RETURN) return;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;
    }
    g_flow = FLOW_NORMAL;

    bool broke = false;
    g_loopDepth++;
    for (long long i = 1; i < n; i++)
    {
        execTokenBlock(bodyToks);
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
        }
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL) execTokenBlock(elseToks);
}

// loop { ... }：一直转，靠 break 退出
void Parser::parseLoop()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // loop

    bool brace;
    if (current.type == TOK_COLON)
    {
        advance();
        brace = (current.type == TOK_LBRACE);   // loop: { ... } 也认
        if (brace) advance();
    }
    else if (current.type == TOK_LBRACE) { brace = true; advance(); }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT) brace = false;   // loop 换行 + 缩进体
    else
    {
        perr("need ':' or '{' after loop\n");
        return;
    }

    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(outer);
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT)
    {
        // 缩进块形式：loop 换行 + 缩进体
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        g_exec = outer;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            g_exec = outer && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
    }
    else
    {
        // 单行形式：loop: stmt。多行体请用 { }，别写成缩进续行（会被漏掉）
        g_exec = outer;
        parseStmt();
        g_exec = outer;
        int nextIndent = -1;
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            Lexer::Snap s1 = lex.snapshot();
            Token t1 = current;
            markRecord();
            advance();
            nextIndent = g_lineIndent;
            lex.restore(s1);
            current = t1;
            rollbackRecord();
        }
        if (nextIndent > g_colonIndent)
        {
            lex.recFrames.pop_back();
            lex.recording = savedRec;
            g_loopDepth--;
            perr("only one statement after 'loop :', use { } for a multi-line body\n");
            return;
        }
    }
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_loopDepth--;

    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;
    if (g_flow == FLOW_RETURN) return;
    bool broke = false;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        broke = true;
    }
    if (g_flow == FLOW_CONTINUE) g_flow = FLOW_NORMAL;
    g_flow = FLOW_NORMAL;

    g_loopDepth++;
    while (!broke)
    {
        execTokenBlock(bodyToks);
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
        }
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL) execTokenBlock(elseToks);
}

// do { body } while cond  /  do: stmt while cond  /  缩进块 do <换行> 体
void Parser::parseDo()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // 吃掉 do

    int mode;   // 1 = 花括号，0 = ':' 单行/缩进，2 = 直接换行进缩进块
    if (current.type == TOK_COLON)
    {
        advance();
        mode = 0;
    }
    else if (current.type == TOK_LBRACE)
    {
        advance();
        mode = 1;
    }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT)
    {
        mode = 2;
    }
    else
    {
        perr("need ':' / '{' / 缩进块 after do\n");
        return;
    }

    // ---------- 循环体：先执行一遍（do-while 无条件先跑），同时录下来 ----------
    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (mode == 1) parseBraceBody(outer);
    else if (mode == 2)
    {
        // 缩进块：跳过行首换行/INDENT，一直读到 DEDENT
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        g_exec = outer;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            g_exec = outer && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
    }
    else parseSuite(outer);
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_loopDepth--;

    // ---------- while 后面的条件 ----------
    if (current.type != TOK_WHILE)
    {
        perr("need 'while cond' after do block\n");
        return;
    }
    advance();

    std::vector<Token> condToks;
    bool savedRec2 = lex.recording;
    lex.recFrames.push_back(&condToks);
    lex.recording = true;
    Variant cond = parseExpr();
    lex.recFrames.pop_back();
    lex.recording = savedRec2;

    if (!outer) return;   // 没执行的分支里，只解析一遍

    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;
    }
    if (g_flow == FLOW_RETURN) return;
    g_flow = FLOW_NORMAL;

    // ---------- 之后每轮：重算条件 → 真就重放循环体 ----------
    g_loopDepth++;
    while (isTruthy(cond))
    {
        execTokenBlock(bodyToks);
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            break;
        }
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
        }
        g_flow = FLOW_NORMAL;   // continue 也落到这里：直接去重算条件

        Lexer clex("");
        clex.replayMode = true;
        clex.replayTokens = condToks;
        Parser cp(clex);
        cond = cp.parseExpr();
    }
    g_loopDepth--;
}

// switch expr { case 1: ... case 2, 3: ... default: ... }，贯通执行，break 跳出
void Parser::parseSwitch()
{
    bool outer = g_exec;
    advance();   // 吃掉 switch

    bool paren = false;
    if (current.type == TOK_LPAREN) { paren = true; advance(); }

    Variant sw = parseExpr();

    if (paren)
    {
        if (current.type == TOK_RPAREN) advance();
        else perr("switch missing )\n");
    }
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after switch expression\n");
        return;
    }
    advance();

    g_switchDepth++;
    bool matched = false;   // 已命中某个 case，后面贯通执行直到 break
    bool broken = false;    // 撞到 break 了，后面的分支全都不执行
    bool anyHit = false;    // 有 case 命中过（default 只在没命中时兜底）

    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            advance();
            continue;
        }

        size_t bindBase = 0;
        bool bound = false;

        // ---------- 标签 ----------
        if (current.type == TOK_CASE)
        {
            advance();
            bool hit = false;
            std::string bindName;   // case is Circle c: 里的 c
            // case _: 通配，等价 default（前面没有 case 命中才生效）
            if (current.type == TOK_IDENT && current.strVal == "_")
            {
                advance();
                if (!anyHit) hit = true;
            }
            else if (current.type == TOK_IS)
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
                    pt = scanClassPath();
                    if (pt.empty() && current.type == TOK_IDENT)
                    {
                        pt = current.strVal;
                        advance();
                    }
                }
                if (!pt.empty() && current.type == TOK_LT) pt += eatTypeArgsSuffix();
                if (current.type == TOK_IDENT) { bindName = current.strVal; advance(); }
                if (!broken && outer && typePatternHit(sw, pt)) hit = true;
            }
            else if (current.type == TOK_IDENT && current.strVal == "when")
            {
                // case when 条件: —— case 后直接 when，当纯条件分支使
                hit = true;
            }
            else while (true)
            {
                Variant cv = parseExpr(false);
                if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
                {
                    // 区间标签：case 1..5: / case 0..=9:（1..5 含 1 不含 5）
                    bool incl = (current.type == TOK_DOTDOTEQ);
                    advance();
                    Variant hi = parseExpr(false);
                    if (!hit && !broken && outer)
                    {
                        double lo = toDouble(cv), h = toDouble(hi), sv = toDouble(sw);
                        if (sv >= lo && (incl ? sv <= h : sv < h)) hit = true;
                    }
                }
                else if (!hit && !broken && outer && eqVariant(sw, cv)) hit = true;
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
            // case n when n > 3：守卫，条件为假就当没命中
            if (current.type == TOK_IDENT && current.strVal == "when")
            {
                advance();
                bool savedWG = g_exec;
                g_exec = outer && !broken;
                Variant gvW = parseExpr();
                g_exec = savedWG;
                if (!isTruthy(gvW)) hit = false;
            }
            if (current.type != TOK_COLON && current.type != TOK_FATARROW)
            {
                perr("need ':' after case\n");
                break;
            }
            advance();
            if (hit)
            {
                matched = true;
                anyHit = true;
            }
            // 类型模式的绑定名：只在本分支体里可见，体执行完弹掉
            if (matched && !broken && !bindName.empty())
            {
                bindBase = scope.size();
                Var bv;
                bv.name = bindName;
                bv.val = sw;
                scope.push_back(bv);
                bound = true;
            }
        }
        else if (current.type == TOK_DEFAULT || current.type == TOK_ELSE)
        {
            advance();
            if (current.type != TOK_COLON && current.type != TOK_FATARROW)
            {
                perr("need ':' after default\n");
                break;
            }
            advance();
            // 兜底：一个 case 都没命中才进 default（fallthrough 掉进来的另说）
            if (!broken && !anyHit) matched = true;
        }
        else if (current.type == TOK_IDENT && current.strVal == "when")
        {
            // 裸 when：不写 case，纯按条件选（等价 default + 守卫）
            advance();
            bool savedNW = g_exec;
            g_exec = outer && !broken;
            Variant gvN = parseExpr();
            g_exec = savedNW;
            if (current.type != TOK_COLON)
            {
                perr("need ':' after when\n");
                break;
            }
            advance();
            if (!broken && isTruthy(gvN))
            {
                matched = true;
                anyHit = true;
            }
        }

        // ---------- 语句体 ----------
        while (current.type != TOK_RBRACE && current.type != TOK_CASE &&
               current.type != TOK_DEFAULT && current.type != TOK_ELSE &&
               !(current.type == TOK_IDENT && current.strVal == "when") &&
               current.type != TOK_EOF)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            g_exec = outer && matched && g_flow == FLOW_NORMAL;
            parseStmt();
        }

        if (bound) scope.resize(bindBase);   // 分支体结束，绑定名出作用域

        // break 只跳出 switch：后面的分支只解析不执行
        if (g_flow == FLOW_BREAK)
        {
            g_flow = FLOW_NORMAL;
            matched = false;
            broken = true;
        }
        else if (g_fallThrough)
        {
            g_fallThrough = false;   // 写了 fallthrough：保持命中，接着执行下一个分支
        }
        else
        {
            matched = false;         // 默认不贯通（和 C 的 break 习惯对齐）
        }
    }

    if (current.type == TOK_RBRACE) advance();
    g_switchDepth--;
    g_exec = outer;
}

// 语句位置的 match：从 match 往后扫，顶层先遇到 '{' 才算 match 语句；
// 顶层先遇到 '=' / 换行 / ';' / 右括号（比如 match = 3、f(match)）就不算。
bool Parser::peekMatchStmt()
{
    Lexer::Snap s0 = lex.snapshot();
    Token t0 = current;
    std::vector<size_t> savedRec = recSizes;
    markRecord();
    advance();   // 吃掉 match
    int depth = 0;
    bool isMatch = false;
    while (current.type != TOK_EOF)
    {
        TokenType tt = current.type;
        if (tt == TOK_LPAREN || tt == TOK_LBRACK) depth++;
        else if (tt == TOK_RPAREN || tt == TOK_RBRACK)
        {
            if (depth == 0) break;
            depth--;
        }
        else if (tt == TOK_LBRACE)
        {
            if (depth == 0) { isMatch = true; break; }
            depth++;
        }
        else if (tt == TOK_RBRACE)
        {
            if (depth == 0) break;
            depth--;
        }
        else if (depth == 0 && (tt == TOK_NEWLINE || tt == TOK_SEMI || tt == TOK_EQ ||
                                tt == TOK_PLUS_EQ || tt == TOK_MINUS_EQ || tt == TOK_STAR_EQ ||
                                tt == TOK_SLASH_EQ || tt == TOK_PERCENT_EQ))
            break;
        advance();
    }
    lex.restore(s0);
    current = t0;
    rollbackRecord();
    recSizes = savedRec;
    return isMatch;
}

// match 表达式：
//   var r = match x {
//       1: "one"
//       2, 3: "few"
//       default: "many"
//   }
// 每个臂的冒号后面是一个表达式，整个 match 的值就是命中那臂的表达式值。
// 一个都不命中且没有 default 时给 null。臂之间用换行或 ';' 隔开，不贯通。
bool Parser::peekIsIf()
{
    Lexer::Snap s0 = lex.snapshot();
    Token t0 = current;
    std::vector<size_t> savedRec = recSizes;
    markRecord();
    advance();
    // 守卫关键字：if 或 when（match case v when cond 与 v if cond 等价）
    bool r = (current.type == TOK_IF || (current.type == TOK_IDENT && current.strVal == "when"));
    lex.restore(s0);
    current = t0;
    rollbackRecord();
    recSizes = savedRec;
    return r;
}

Variant Parser::parseMatch(bool stmtMode)
{
    bool outer = g_exec;
    advance();   // 吃掉 match

    bool paren = false;
    if (current.type == TOK_LPAREN) { paren = true; advance(); }
    Variant subject = parseExpr();
    if (paren && current.type == TOK_RPAREN) advance();

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after match expression\n");
        return Variant::makeNull();
    }
    advance();

    Variant result = Variant::makeNull();
    bool taken = false;    // 已经取到值了，后面的臂只解析不执行
    bool anyHit = false;   // 有臂命中过（default 只在没命中时兜底）

    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }

        bool hit = false;
        std::string bindName;          // n if n > 5：绑定的模式变量名
        std::vector<std::pair<std::string, Variant>> pbinds;   // {a, b} / {"k": v} 解构出来的绑定
        // case 前缀可选：match 里写 case 1: / case _: 与 switch 一套习惯
        if (current.type == TOK_CASE) advance();
        // 一个臂可以列多个模式，逗号分隔，任一命中即命中；解构模式也能混在列表里
        while (true)
        {
            bool single = false;          // default / 绑定这种独占一个臂的模式
            bool thisHit = false;         // 本模式是否命中
            std::vector<std::pair<std::string, Variant>> dBinds;
            if (current.type == TOK_DEFAULT || current.type == TOK_ELSE)
            {
                advance();
                thisHit = !anyHit;
                single = true;
            }
            else if (current.type == TOK_IDENT && current.strVal == "_")
            {
                // 通配模式 _：等价 default，但可以写在任意位置（前面有臂命中就跳过）
                advance();
                thisHit = !anyHit;
            }
            else if (current.type == TOK_IDENT && peekIsIf())
            {
                // 绑定 + 守卫：n if n > 5: "..."
                bindName = current.strVal;
                advance();          // 吃掉变量名
                advance();          // 吃掉 if
                frames.push_back({ makeVar(bindName, subject) });
                frameLevel.push_back(true);
                bool savedG = g_exec;
                g_exec = outer;
                Variant g = parseExpr();
                g_exec = savedG;
                frames.pop_back();
                frameLevel.pop_back();
                thisHit = !outer || isTruthy(g);      // 只解析的时候当作命中，保证臂体也被扫一遍
                single = true;
            }
            else if (current.type == TOK_LBRACE)
            {
                // 解构模式：{a, b} 数组按位置 / 对象按字段名；{"k": v} 字典按键名
                advance();
                std::vector<std::pair<std::string, std::string>> pat;   // (键, 绑定名)，键空 = 按位置 / 字段名
                bool bad = false;
                while (current.type != TOK_RBRACE && current.type != TOK_EOF)
                {
                    if (current.type == TOK_NEWLINE || current.type == TOK_COMMA) { advance(); continue; }
                    std::string key;
                    if (current.type == TOK_STRING || current.type == TOK_RSTRING)
                    {
                        key = current.strVal;
                        advance();
                        if (current.type != TOK_COLON) { bad = true; break; }
                        advance();
                    }
                    if (current.type != TOK_IDENT) { bad = true; break; }
                    pat.push_back({key, current.strVal});
                    advance();
                }
                if (current.type == TOK_RBRACE) advance();
                else { perr("need '}' in match pattern\n"); return Variant::makeNull(); }
                std::vector<Variant> vals;
                bool ok;
                if (pat.empty())
                {
                    // {} 当模式：匹配空数组 / 空字典
                    ok = (subject.tag == Variant::TAG_ARRAY && arrOf(subject).empty()) ||
                         (subject.tag == Variant::TAG_DICT && dictOf(subject).empty());
                }
                else ok = true;
                for (size_t k = 0; ok && k < pat.size(); k++)
                {
                    Variant one(0LL);
                    if (subject.tag == Variant::TAG_ARRAY)
                    {
                        if (!pat[k].first.empty()) { ok = false; break; }
                        ArrayT &a = arrOf(subject);
                        if (k >= a.size()) { ok = false; break; }
                        one = a[k];
                    }
                    else if (subject.tag == Variant::TAG_DICT)
                    {
                        std::string kk = pat[k].first.empty() ? pat[k].second : pat[k].first;
                        DictT &d = dictOf(subject);
                        auto it = d.find(kk);
                        if (it == d.end()) { ok = false; break; }
                        one = it->second;
                    }
                    else if (subject.tag == Variant::TAG_OBJ)
                    {
                        std::string kk = pat[k].first.empty() ? pat[k].second : pat[k].first;
                        Variant *fv = elemRef(&subject, Variant(kk), false);
                        if (!fv) { ok = false; break; }
                        one = *fv;
                    }
                    else { ok = false; break; }
                    vals.push_back(one);
                }
                if (bad) { perr("bad {} pattern in match\n"); return Variant::makeNull(); }
                if (!outer || !ok)
                {
                    // 只解析（预扫 / 录制）时结构还不确定，或结构不匹配：名字用占位值绑上，
                    // 免得守卫和臂体里报 undefined var（不匹配时 run 本来就是 false，不会真执行）
                    if (!outer) ok = true;
                    vals.assign(pat.size(), Variant(0LL));
                }
                thisHit = ok;
                for (size_t k = 0; k < pat.size(); k++) dBinds.push_back({pat[k].second, vals[k]});
                // 解构后面还能跟守卫：{a, b} if a > b: ...（when 同义）
                if (current.type == TOK_IF || (current.type == TOK_IDENT && current.strVal == "when"))
                {
                    advance();
                    std::vector<Var> gfr;
                    for (auto &b : dBinds) gfr.push_back(makeVar(b.first, b.second));
                    frames.push_back(gfr);
                    frameLevel.push_back(true);
                    bool savedG2 = g_exec;
                    g_exec = outer;
                    Variant g = parseExpr();
                    g_exec = savedG2;
                    frames.pop_back();
                    frameLevel.pop_back();
                    if (outer && !isTruthy(g)) thisHit = false;
                }
            }
            else
            {
                // 字面量 / 区间模式；多值交给外层逗号循环
                bool savedBar = stopAtBar;
                stopAtBar = true;                  // 让 `|` 当「或」分隔符，而不是位或
                Variant pv = parseExpr(false);
                if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
                {
                    // 区间模式：0..5 / 0..=5
                    bool incl = (current.type == TOK_DOTDOTEQ);
                    advance();
                    Variant hi = parseExpr(false);
                    stopAtBar = savedBar;
                    if (outer)
                    {
                        double lo = toDouble(pv), h = toDouble(hi), sv = toDouble(subject);
                        if (sv >= lo && (incl ? sv <= h : sv < h)) thisHit = true;
                    }
                }
                else
                {
                    stopAtBar = savedBar;
                    if (outer && eqVariant(subject, pv)) thisHit = true;
                }
            }
            // 字面量/区间模式后面也能跟守卫：1 when x > 3: ...
            if (current.type == TOK_IF || (current.type == TOK_IDENT && current.strVal == "when"))
            {
                advance();
                std::vector<Var> gfr;
                for (auto &b : dBinds) gfr.push_back(makeVar(b.first, b.second));
                if (!bindName.empty()) gfr.push_back(makeVar(bindName, subject));
                frames.push_back(gfr);
                frameLevel.push_back(true);
                bool savedG3 = g_exec;
                g_exec = outer;
                Variant g3 = parseExpr();
                g_exec = savedG3;
                frames.pop_back();
                frameLevel.pop_back();
                if (outer && !isTruthy(g3)) thisHit = false;
            }
            if (thisHit && !hit)
            {
                hit = true;
                if (!dBinds.empty()) pbinds = dBinds;   // 绑定只认命中的那个解构模式
            }
            // 1 | 2 | 3：模式之间用 | 连，任一命中即命中
            if (!single && current.type == TOK_BITOR) { advance(); continue; }
            if (!single && current.type == TOK_COMMA) { advance(); continue; }
            break;
        }

        if (current.type != TOK_COLON)
        {
            perr("need ':' after match pattern\n");
            break;
        }
        advance();

        bool run = outer && hit && !taken;
        bool savedExec = g_exec;
        g_exec = run;
        if (!bindName.empty()) { frames.push_back({ makeVar(bindName, subject) }); frameLevel.push_back(true); }
        else if (!pbinds.empty())
        {
            std::vector<Var> pfr;
            for (auto &b : pbinds) pfr.push_back(makeVar(b.first, b.second));
            frames.push_back(pfr);
            frameLevel.push_back(true);
        }

        Variant v = Variant::makeNull();
        if (current.type == TOK_LBRACE)
        {
            // 块体：{ var t = 5; t * 2 } —— 值取块内最后一条表达式语句
            advance();
            Variant cur = Variant::makeNull();
            Variant *savedPtr = g_blockValPtr;
            bool savedHas = g_blockHasVal;
            g_blockValPtr = &cur;
            g_blockHasVal = false;
            frames.push_back({});
            frameLevel.push_back(true);
            while (current.type != TOK_RBRACE && current.type != TOK_EOF)
            {
                if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
                parseStmt();
            }
            frames.pop_back();
            frameLevel.pop_back();
            if (current.type == TOK_RBRACE) advance();
            bool has = g_blockHasVal;
            g_blockValPtr = savedPtr;
            g_blockHasVal = savedHas;
            if (has) v = cur;
        }
        // 语句版 match 的臂体是语句（print / var / if ...），值丢给 null；
        // 表达式版的臂体仍是表达式，要写语句套 { }
        else if (stmtMode || current.type == TOK_PRINT)
        {
            parseStmt();
        }
        else v = parseExpr();

        if (!bindName.empty()) { frames.pop_back(); frameLevel.pop_back(); }
        else if (!pbinds.empty()) { frames.pop_back(); frameLevel.pop_back(); }
        g_exec = savedExec;
        if (run)
        {
            result = v;
            taken = true;
            anyHit = true;
        }

        if (current.type == TOK_COMMA || current.type == TOK_SEMI || current.type == TOK_NEWLINE)
            advance();
    }

    if (current.type == TOK_RBRACE) advance();
    g_exec = outer;
    return result;
}

// yield 值：塞进当前函数调用的收集缓冲区
void Parser::parseYield()
{
    advance();   // 吃掉 yield
    bool atEnd = (current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
                  current.type == TOK_RBRACE || current.type == TOK_EOF);
    Variant v = Variant::makeNull();
    if (!atEnd) v = parseExpr();
    if (!g_exec) return;

    // 生成器里：把值交给调用方，然后停在这——下次 next 从这里接着往下跑
    if (g_curGen)
    {
        g_curGen->value = v;
        g_curGen->hasValue = true;
        void *prevFiber = g_curFiberHandle;
        g_curFiberHandle = g_curGen->mainFiber;
        escFiberSwitch(g_curGen->mainFiber);
        g_curFiberHandle = prevFiber;
        return;
    }

    if (g_yieldStack.empty())
    {
        perr("yield can only be used inside a function\n");
        return;
    }
    g_yieldStack.back()->push_back(v);
}

// func name(a, b) -> type { ... }
// 第一遍：只线性扫 token，把每个 func 的「名字 + 参数 + 返回类型」登记进 funcs。
// 这样函数体里调用「本文件后面才定义的函数」也能解析到（前向引用 / 互相递归）。
// 真正的定义出现时会覆盖这条占位（parseFunc 里按名字回填）。
void Parser::prescanFuncs()
{
    if (prescanned) return;
    prescanned = true;

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();

    auto isTypeTok = [](TokenType t) {
        return t == TOK_LET || t == TOK_VAR || t == TOK_INT || t == TOK_FLOAT ||
               t == TOK_CHR || t == TOK_STR || t == TOK_ARRAY || t == TOK_DICT ||
               t == TOK_PTR || t == TOK_VOID;
    };

    while (current.type != TOK_EOF)
    {
        // impl T { func m() ... }：块里的 func 带一个隐式 self 形参，和这里的占位签名对不上，
        // 整块跳过，交给 parseFunc 真正解析时登记（否则会留下一条 params=0 的空壳抢在前面）
        if (current.type == TOK_IDENT && current.strVal == "impl")
        {
            advance();
            while (current.type != TOK_LBRACE && current.type != TOK_EOF) advance();
            int d = 0;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LBRACE) d++;
                else if (current.type == TOK_RBRACE) { d--; if (d == 0) { advance(); break; } }
                advance();
            }
            continue;
        }
        if (current.type != TOK_FUNC) { advance(); continue; }
        if (!funcStartsDef()) { advance(); continue; }   // funcref cb = f 不是函数定义，别登记
        advance();
        if (current.type != TOK_IDENT) continue;

        FuncDef fd;
        fd.name = current.strVal;
        advance();
        fd.typeParams = collectTypeParams(&fd.typeCons);   // func f<T>(...)：记下类型参数名

        bool bad = false;
        if (current.type == TOK_LPAREN)
        {
            advance();
            while (current.type != TOK_RPAREN && current.type != TOK_EOF && current.type != TOK_NEWLINE)
            {
                TokenType t = TOK_IDENT;
                std::string ptd;
                // func cb / func(int) -> int cb：func 是「函数值」类型，不是新函数定义的开始
                if (current.type == TOK_FUNC)
                {
                    t = TOK_FUNC;
                    ptd = "func";
                    advance();
                    if (current.type == TOK_LPAREN)   // func(int) -> bool cb：跳过签名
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
                            while (current.type != TOK_EOF && current.type != TOK_COMMA &&
                                   current.type != TOK_RPAREN && current.type != TOK_IDENT)
                                advance();
                        }
                    }
                }
                else if (isTypeTok(current.type)) { t = current.type; ptd = parseTypeDesc(); }
                else if (current.type == TOK_IDENT)
                {
                    // Point a / Box<int> a：前一个是类型名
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
                        ptd = current.strVal;
                        advance();
                        ptd += eatTypeArgsSuffix();
                        t = tokenTypeOfDesc(ptd);
                    }
                }
                if (current.type == TOK_ELLIPSIS) { fd.varargs = true; advance(); }   // ...xs
                if (current.type == TOK_BITAND) advance();      // int &v（引用参数，预扫只跳过）
                if (current.type != TOK_IDENT) { bad = true; break; }
                std::string pn = current.strVal;
                advance();
                if (current.type == TOK_EQ)
                {
                    advance();
                    int d = 0;   // 跳过默认值表达式，注意嵌套括号
                    while (current.type != TOK_EOF)
                    {
                        if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) d++;
                        else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                        {
                            if (d == 0) break;
                            d--;
                        }
                        else if (current.type == TOK_COMMA && d == 0) break;
                        advance();
                    }
                }
                fd.params.push_back({t, pn});
                fd.paramTypeName.push_back(ptd);
                fd.byRef.push_back(false);
                fd.hasDefault.push_back(false);
                fd.defaults.push_back(Variant(0LL));
                if (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; continue; }
                break;
            }
            if (bad) continue;
            if (current.type == TOK_RPAREN) advance();
        }
        if (current.type == TOK_ARROW)
        {
            advance();
            if (isTypeTok(current.type)) { fd.retType = current.type; advance(); }
        }

        std::string reg = (g_curModKey.empty() ? "" : g_curModKey + "#") + g_nsPrefix + fd.name;
        fd.name = reg;
        bool exists = false;
        for (auto &f : funcs)
            if (sameSig(f, fd)) { exists = true; break; }
        if (!exists) funcs.push_back(fd);
    }

    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
}

// 当前位置是 TOK_FUNC：是函数/方法定义，还是「函数值类型」的变量声明？
//   定义：func f( / func f<T>( / func get v() / func +(P o)
//   声明：funcref cb / funcref cb = f / func(int) -> int cb = f
bool Parser::funcStartsDef()
{
    if (current.type != TOK_FUNC) return false;
    {
        // func (重复类型 xs) 方法名 —— 扩展方法定义，不是函数值声明
        std::string et, en;
        if (extMethodAhead(et, en)) return true;
    }
    Lexer::Snap s = lex.snapshot();
    Token t = current;
    markRecord();
    advance();
    bool isDef = true;
    if (current.type == TOK_LPAREN)
    {
        // func ()(int x) -> int 是类内 operator() 定义；func (int) -> int cb = f 是函数值声明
        int d = 0;
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_LPAREN) d++;
            else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
            advance();
        }
        isDef = (current.type == TOK_LPAREN);
    }
    else if (current.type == TOK_IDENT)
    {
        advance();
        if (current.type == TOK_EQ || current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
            current.type == TOK_COMMA || current.type == TOK_RBRACE || current.type == TOK_EOF ||
            current.type == TOK_QUESTION || current.type == TOK_RPAREN)
            isDef = false;   // funcref cb / funcref cb = f / func cb)（参数位置）
    }
    lex.restore(s);
    current = t;
    rollbackRecord();
    return isDef;
}

// func (array<int> xs) total(...) / func (Point p) len(...)：扩展方法的前缀
// 判定条件：func ( <类型> <变量名> ) <方法名> —— lambda 的 ')' 后面跟的是 -> 或 {，不会误判
bool Parser::extMethodAhead(std::string &typeName, std::string &selfName)
{
    if (current.type != TOK_FUNC) return false;
    Lexer::Snap s = lex.snapshot();
    Token t = current;
    markRecord();
    advance();   // func
    bool ok = false;
    std::string ty, sn;
    if (current.type == TOK_LPAREN)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_STR || current.type == TOK_CHR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_FUNC)
        {
            ty = kwTokenName(current.type);
            advance();
            if (current.type == TOK_LT) ty += eatTypeArgsSuffix();
        }
        else if (current.type == TOK_IDENT)
        {
            ty = current.strVal;
            advance();
            if (current.type == TOK_LT) ty += eatTypeArgsSuffix();
            if (current.type == TOK_DOT) ty += scanClassPath();   // geo.Vec
        }
        if (!ty.empty() && current.type == TOK_IDENT)
        {
            sn = current.strVal;
            advance();
            if (current.type == TOK_RPAREN)
            {
                advance();
                ok = (current.type == TOK_IDENT);   // 括号后面是方法名
            }
        }
    }
    lex.restore(s);
    current = t;
    rollbackRecord();
    if (ok) { typeName = ty; selfName = sn; }
    return ok;
}

// 类型名归一：array<int> → array，Box<int> → Box。扩展方法按这个键查
static std::string extBaseType(const std::string &t)
{
    size_t p = t.find('<');
    return (p == std::string::npos) ? t : t.substr(0, p);
}

// 方法表里没有这个成员时，按下标 0 是「自己」去调扩展函数
// 写成自由函数是因为 applyArrayMethod / applyStrMethod / applyDictMethod 也都是自由函数
bool callExtFn(const std::string &tname, const std::string &meth, Variant *self,
               std::vector<Variant> &args, Variant &out)
{
    if (!self) return false;
    auto ti = g_extMethods.find(extBaseType(tname));
    if (ti == g_extMethods.end()) return false;
    auto mi = ti->second.find(meth);
    if (mi == ti->second.end()) return false;
    std::vector<Variant> a2;
    a2.reserve(args.size() + 1);
    a2.push_back(*self);
    for (size_t i = 0; i < args.size(); i++) a2.push_back(args[i]);
    bool found = false;
    out = callFuncByName(mi->second, a2, found);
    return found;
}

bool Parser::callExtMethod(const std::string &tname, const std::string &meth, Variant *self,
                           std::vector<Variant> &args, Variant &out)
{
    return callExtFn(tname, meth, self, args, out);
}

void Parser::parseFunc(std::string namePrefix)
{
    std::string extTy, extSn;
    bool isExt = false;
    if (!g_implSelf.empty())
    {
        // impl T { func m() ... }：和 func (T self) m() 走同一条注册路
        extTy = g_implSelf;
        extSn = "self";
        isExt = true;
    }
    if (!isExt) isExt = extMethodAhead(extTy, extSn);   // 先判形态：extMethodAhead 要求当前是 func
    advance();   // 吃掉 func
    if (isExt && current.type == TOK_LPAREN)
    {
        // 扩展方法：func (array<int> xs) total(...) —— 把 xs 当第 0 个形参
        advance();                                  // (
        advance();                                  // 类型（关键字或类名）
        if (current.type == TOK_LT) eatTypeArgsSuffix();
        advance();                                  // this 名
        advance();                                  // )
        extDeclType = extTy;
        extSelfName = extSn;
        extSelfPending = true;
    }
    else if (isExt)
    {
        // impl T { func m() ... }：self 的绑定已经由 extTy/extSn 给好，这里补上登记
        extDeclType = extTy;
        extSelfName = extSn;
        extSelfPending = true;
    }
    if (current.type != TOK_IDENT)
    {
        perr("need a func name after func\n");
        return;
    }

    FuncDef fd;
    fd.name = namePrefix + current.strVal;
    if (g_memoNext) { fd.memo = true; g_memoNext = false; }   // @memo 装饰
    if (g_asyncNext) { fd.isAsync = true; g_asyncNext = false; }   // async func
    if (g_deprNext)
    {
        g_deprNext = false;
        g_deprFuncs.insert(fd.name);                          // 调用点提醒用
        pwarn("%s is deprecated\n", fd.name.c_str());
    }
    advance();
    fd.typeParams = collectTypeParams(&fd.typeCons);   // func f<T>(...)：记下类型参数名

    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after func name\n");
        return;
    }
    advance();

    // 扩展方法的第一个形参就是前缀里写的那个「自己」
    if (extSelfPending)
    {
        fd.params.push_back({TOK_LET, extSelfName});
        fd.paramTypeName.push_back(extDeclType);
        fd.byRef.push_back(false);
        fd.paramNullable.push_back(0);
        fd.hasDefault.push_back(false);
        fd.defaults.push_back(Variant(0LL));
        fd.defaultToks.push_back({});
        fd.paramNames.push_back(extSelfName);
        extSelfPending = false;
    }

    // 参数：类型可写可不写
    while (current.type != TOK_RPAREN)
    {
        TokenType t = TOK_IDENT;
        std::string ptd;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_FUNC)   // func f：参数是函数值（回调）
        {
            t = current.type;
            ptd = parseTypeDesc();
        }
        else if (current.type == TOK_IDENT)
        {
            // Point a / geo.Vec v：两个标识符连写，前一个是类名（可以是带命名空间的全名）
            std::string cls = scanClassPath();
            if (!cls.empty()) ptd = cls;                       // 类名（可带命名空间全名）
            if (!ptd.empty() && current.type == TOK_LT) ptd += eatTypeArgsSuffix();   // Box<int> a / array<T> a
            if (ptd.empty())
            {
                Lexer::Snap s0 = lex.snapshot();
                Token t0 = current;
                markRecord();
                advance();
                bool twoIdents = (current.type == TOK_IDENT);
                lex.restore(s0);
                current = t0;
                rollbackRecord();
                if (twoIdents) { ptd = t0.strVal; advance(); }
            }
        }
        // 联合类型：int|str / Point|int|float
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
            ptd += "|" + uni;
        }
        bool paramByRef = false;
        if (current.type == TOK_ELLIPSIS) { fd.varargs = true; advance(); }   // int ...xs
        if (current.type == TOK_BITAND) { paramByRef = true; advance(); }   // int &v
        bool paramNull = false;
        if (current.type == TOK_QUESTION) { paramNull = true; advance(); }   // int? x：允许传 null
        // func f([a, b]) / func f({"k": v, n})：参数解构，展开成几个普通形参
        if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
        {
            DestrPat dp;
            if (!parseDestrPat(dp)) return;
            std::vector<std::string> names;
            collectDestrNames(dp, names);
            for (size_t ni = 0; ni < names.size(); ni++)
            {
                fd.params.push_back({TOK_LET, names[ni]});
                fd.paramTypeName.push_back("");
                fd.byRef.push_back(false);
                fd.paramNullable.push_back(0);
                fd.hasDefault.push_back(false);
                fd.defaults.push_back(Variant(0LL));
                fd.defaultToks.push_back({});
                fd.paramNames.push_back(names[ni]);
            }
            if (current.type == TOK_COMMA) advance();
            else break;
            continue;
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a param name\n");
            return;
        }
        std::string pname = current.strVal;
        advance();

        // int x = 5：默认参数（token 先录下来，调用时在帧里求值，所以能引用前面的参数）
        bool hasDef = false;
        Variant defV(0LL);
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
            // 再算一次「定义处能看到什么就算什么」的常量值，作为兜底
            if (dtoks.empty())
            {
                g_exec = true;
                defV = typedByDecl(t, parseExpr());
                g_exec = false;
            }
            hasDef = true;
        }

        fd.params.push_back({t, pname});
        fd.paramTypeName.push_back(ptd);
        fd.byRef.push_back(paramByRef);
        fd.paramNullable.push_back(paramNull ? 1 : 0);
        fd.hasDefault.push_back(hasDef);
        fd.defaults.push_back(defV);
        fd.defaultToks.push_back(dtoks);
        fd.paramNames.push_back(pname);
        if (current.type == TOK_COMMA) advance();
        else break;
    }
    if (current.type == TOK_RPAREN) advance();
    else perr("func params missing )\n");

    // -> 返回类型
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
        else if (current.type == TOK_LBRACE)    // -> {int, str}：多返回值，按数组返回
        {
            advance();
            int dpt = 1;
            while (current.type != TOK_EOF && dpt > 0)
            {
                if (current.type == TOK_LBRACE) dpt++;
                else if (current.type == TOK_RBRACE) dpt--;
                advance();
            }
            fd.retType = TOK_ARRAY;
            fd.retTypeName = "array";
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
            fd.retType = TOK_ARRAY;
            fd.retTypeName = "array";
        }
        else if (current.type == TOK_IDENT)     // -> Point / -> geo.Vec：返回一个类/结构体
        {
            std::string cls = scanClassPath();
            if (cls.empty()) { cls = current.strVal; advance(); }
            if (current.type == TOK_LT) cls += eatTypeArgsSuffix();   // -> Box<int>
            if (current.type == TOK_QUESTION) { fd.retNullable = true; advance(); }   // -> Point?
            fd.retTypeName = cls;
        }
        else
        {
            perr("need a type after ->\n");
            return;
        }
    }

    // 表达式体：func dbl(int x) -> int x * 2 等价于 { return x * 2 }
    // 录成「return + 表达式」两段 token，调用时的重放路径和普通函数体完全一致
    const bool exprBody = (current.type != TOK_LBRACE);
    if (!exprBody) advance();   // 吃掉 '{'

    // 先把名字登记进 funcs，再录函数体：这样体内的自递归调用能解析到
    // 模块里的函数用「模块key#函数名」注册，避免不同模块同名函数互相覆盖
    std::string plainName = fd.name;   // export 登记用原始名（不带模块前缀）
    std::string regName = (g_curModKey.empty() ? "" : g_curModKey + "#") + g_nsPrefix + fd.name;
    fd.name = regName;
    fd.modKey = g_curModKey;          // 运行时压模块上下文用（模块没 export 的类只有它能看见）
    if (g_nsDict)
    {
        fd.modScope = g_nsDict;    // 命名空间里的函数：裸名能看到同命名空间的常量和函数
        (*g_nsDict)[fd.name.substr(g_nsPrefix.size())] = Variant::makeFunc(regName);
    }
    size_t fdIdx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (sameSig(funcs[i], fd)) { fdIdx = i; break; }
    if (fdIdx == funcs.size()) { funcs.push_back(fd); fdIdx = funcs.size() - 1; }
    else { funcs[fdIdx] = fd; g_retPlans.erase(fdIdx); }   // 重定义：作废旧的 return 快路径计划
    noteExportName(plainName);
    if (!extDeclType.empty())
    {
        // 扩展方法登记到「类型 → 方法名 → 函数名」表，调用时兜底查
        g_extMethods[extBaseType(extDeclType)][plainName] = regName;
        extDeclType.clear();
    }

    // 函数体：只解析不执行，token 录下来，调用时重放
    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    g_curDefers = &fd.defers; g_curStatics = &fd.statics;
    g_exec = false;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_funcDepth++;          // 体内 return 合法
    g_loopDepth++;          // 体内的 break 在定义阶段也别报错（真跑的时候按实际深度走）
    g_switchDepth++;
    if (exprBody)
    {
        // 表达式体：手工塞一个 return，再把后面的表达式录进来
        Token rt;
        rt.type = TOK_RETURN;
        rt.strVal = "return";
        rt.line = current.line;
        rt.col = current.col;
        rt.srcId = current.srcId;
        fd.body.push_back(rt);
        parseExpr();
        Token nt;
        nt.type = TOK_NEWLINE;
        nt.strVal = "\n";
        nt.line = current.line;
        nt.col = current.col;
        nt.srcId = current.srcId;
        fd.body.push_back(nt);
    }
    else parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_curStatics = nullptr;
    g_exec = savedExec;

    for (auto &sv : fd.statics) sv.key = regName + "::" + sv.name;
    fd.hasYield = false;
    for (auto &t : fd.body)
        if (t.type == TOK_IDENT && t.strVal == "yield") { fd.hasYield = true; break; }   // 生成器：调用时不执行
    if (g_nsDict) fd.modScope = g_nsDict;   // 命名空间里的函数：裸名能读到本命名空间的变量/enum
    funcs[fdIdx] = fd;   // 函数体录完，填回完整定义
    g_retPlans.erase(fdIdx);   // body 换了，旧的 return 快路径计划作废
}

// 显式类型实参 first<int>(xs) / f<array<str>>(xs)：
// 在 `<` 处试探着扫一遍，成功时 consume 并停在 `>` 之后（current 是 `(`）；
// 失败（是普通的小于号）就回滚，调用方按原来的逻辑走。
bool Parser::scanExplicitTypeArgs(std::vector<std::string> &out)
{
    if (current.type != TOK_LT) return false;
    Lexer::Snap s = lex.snapshot();
    Token tk = current;
    std::vector<std::string> tmp;
    std::string cur;
    int depth = 1;          // 已经吃掉的 `<`
    bool closed = false;
    advance();
    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_LT) { depth++; cur += "<"; advance(); continue; }
        if (current.type == TOK_GT)
        {
            depth--;
            if (depth == 0) { closed = true; advance(); break; }
            cur += ">"; advance(); continue;
        }
        if (current.type == TOK_SHR)   // array<array<int>> 里最后只剩一个 `>`
        {
            if (depth < 2) break;
            if (depth == 2) { cur += ">"; depth = 0; closed = true; advance(); break; }
            depth -= 2;
            cur += ">>"; advance(); continue;
        }
        if (current.type == TOK_COMMA && depth == 1)
        {
            if (cur.empty()) break;
            tmp.push_back(cur); cur.clear(); advance(); continue;
        }
        std::string txt;
        if (current.type == TOK_IDENT) txt = current.strVal;
        else if (isTypeKwToken(current.type)) txt = kwTokenName(current.type);
        if (txt.empty()) break;
        cur += txt;
        advance();
    }
    if (!closed || (cur.empty() && tmp.empty()))
    {
        lex.restore(s);
        current = tk;
        return false;
    }
    if (!cur.empty()) tmp.push_back(cur);
    out = tmp;
    return true;
}

// 类型位置上写的 <int> / <str, T>（Box<int> b、-> Pair<str, int>）：读成 "<int>" 串并吃掉。
// 空串表示这里没有尖括号。
std::string Parser::eatTypeArgsSuffix()
{
    if (current.type != TOK_LT) return "";
    std::vector<std::string> ta;
    if (!scanExplicitTypeArgs(ta)) return "";
    std::string s = "<";
    for (size_t i = 0; i < ta.size(); i++) s += (i ? ", " : "") + ta[i];
    return s + ">";
}

// 调用用户定义的 func
bool Parser::tryCallFunc(Variant &out)
{
    if (current.type != TOK_IDENT) return false;
    std::string nm = current.strVal;
    int callLine = current.line;   // 调用发生在哪一行（报错的调用栈要用）

    size_t fidx = findFuncIndexCtx(nm);
    if (fidx == funcs.size() && !g_aliases.empty())
    {
        // 别名指向的函数也能调：using p replace print 之后 p(...) 就是那个函数
        std::string al = resolveAliasName(nm);
        if (al != nm)
        {
            fidx = findFuncIndexCtx(al);
            if (fidx != funcs.size()) nm = al;
        }
    }
    if (fidx == funcs.size()) return false;
    // @deprecated：调用点静态提醒一次（--check 也走这条路，所以不执行也能看到）
    if (g_deprFuncs.count(nm) && !g_deprWarned.count(nm))
    {
        g_deprWarned.insert(nm);
        pwarn("%s is deprecated\n", nm.c_str());
    }
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();

    // 显式类型实参：first<int>(xs) / f<array<str>, int>(...)
    std::vector<std::string> targs;
    if (current.type == TOK_LT)
    {
        std::vector<std::string> tmp;
        if (scanExplicitTypeArgs(tmp) && current.type == TOK_LPAREN) targs = tmp;
        else
        {
            lex.restore(snap);
            current = saveTok;
            rollbackRecord();
            return false;      // 不是类型实参，也不是调用：当同名变量
        }
    }

    if (current.type != TOK_LPAREN)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;      // 只是个同名变量
    }
    advance();

    std::vector<Variant> args;
    std::vector<Variant *> argSlots;      // 实参是单个变量时的槽（引用参数要写回）
    std::vector<std::pair<std::string, Variant>> namedArgs;   // 命名实参 f(b=1)
    std::vector<Variant *> namedSlots;                        // 命名实参分别是哪个变量（引用参数写回）
    bool anyNamed = false;

    // 探测 "名字 ="（'==' 是另一个 token，不会误判成命名实参）
    auto isNamedAhead = [&](std::string &pn) -> bool {
        if (current.type != TOK_IDENT) return false;
        Lexer::Snap s2 = lex.snapshot();
        Token tk2 = current;
        markRecord();
        pn = current.strVal;
        advance();
        bool named = (current.type == TOK_EQ);
        lex.restore(s2);
        current = tk2;
        rollbackRecord();
        return named;
    };

    auto takeOneArg = [&]() {
        std::string pn;
        if (isNamedAhead(pn))
        {
            advance();      // 形参名
            advance();      // '='
            Variant *sl = peekArgSlot();   // v = 变量 时也要能写回
            namedArgs.push_back({pn, parseExpr()});
            namedSlots.push_back(sl);
            argSlots.push_back(nullptr);
            anyNamed = true;
            return;
        }
        if (current.type == TOK_IDENT)
        {
            Lexer::Snap s2 = lex.snapshot();
            Token tk2 = current;
            markRecord();
            std::string vn = current.strVal;
            advance();
            bool simple = (current.type == TOK_COMMA || current.type == TOK_RPAREN);
            lex.restore(s2);
            current = tk2;
            rollbackRecord();
            argSlots.push_back(simple ? findVarRef(vn) : nullptr);
        }
        else argSlots.push_back(nullptr);
        if (anyNamed) perr("positional argument cannot follow a named one in %s(...)\n", nm.c_str());
        pushArg(args, &argSlots);
    };

    if (current.type != TOK_RPAREN)
    {
        takeOneArg();
        while (current.type == TOK_COMMA)
        {
            advance();
            if (isListCloseTok(current.type)) break;
            takeOneArg();
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else
    {
        if (g_exec) perr("missing ) in call %s(...)\n", nm.c_str());
    }

    if (!g_exec)   // 死分支里只解析不调用
    {
        out = Variant(0LL);
        return true;
    }

    fidx = chooseOverload(funcs[fidx].name, args, fidx);   // 同名重载挑最匹配的

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        perr("call too deep (%s)\n", nm.c_str());
        out = Variant(0LL);
        return true;
    }

    FuncDef *dfp = &funcs[fidx];   // deque 扩容不搬元素，指针一直有效；泛型会改指向单态化实例

    // 命名实参：按形参名重排到位，缺的走默认值
    std::vector<char> given;
    if (anyNamed)
    {
        std::vector<std::string> pnames;
        for (auto &p : dfp->params) pnames.push_back(p.second);
        if (!arrangeNamedArgs(nm, pnames, args, namedArgs, given, &argSlots, &namedSlots))
        {
            out = Variant();
            return true;
        }
    }

    // 泛型单态化：推断 T 的绑定，能推全就用（或建）这个类型组合的专用实例——
    // 同一个模板 + 同一组类型只特化一次，之后每次调用直接复用，不再重复替换 token。
    // 这样函数体里 T 也能当类型名用（T s = xs[0]）；推不全就保持动态版，只做一致性检查
    if (g_exec && !dfp->typeParams.empty())
    {
        TypeBind bnd;
        if (!targs.empty())          // 调用点写明了：first<int>(xs)
        {
            if (targs.size() != dfp->typeParams.size())
            {
                perr("%s takes %d type argument(s), but %d given\n", nm.c_str(),
                     (int)dfp->typeParams.size(), (int)targs.size());
                out = Variant();
                return true;
            }
            for (size_t k = 0; k < targs.size(); k++) bnd.put(dfp->typeParams[k], targs[k]);
        }
        std::string gerr = inferGenericArgs(*dfp, args, bnd);
        if (!gerr.empty())
        {
            perr("%s: %s\n", nm.c_str(), gerr.c_str());
            out = Variant();   // 类型都对不上，别再进函数体刷一堆 undefined var
            return true;
        }
        std::string consErr = checkTypeCons(dfp->typeCons, bnd);
        if (!consErr.empty())
        {
            perr("%s: %s\n", nm.c_str(), consErr.c_str());
            out = Variant();
            return true;
        }
        if (genericAllBound(*dfp, bnd))
        {
            std::string sig;
            sig.reserve(24);
            sig += std::to_string(fidx);
            std::string sfx;
            for (auto &tp : dfp->typeParams)
            {
                const std::string t = bnd.get(tp);
                sig += '|';
                sig += t;
                sfx += (sfx.empty() ? "<" : ",") + t;
            }
            sfx += ">";
            auto itc = g_specIndexOf.find(sig);
            if (itc == g_specIndexOf.end())
            {
                FuncDef inst = funcs[fidx];
                specializeFunc(inst, bnd);
                inst.name = funcs[fidx].name + sfx;   // 名字带类型后缀：错误信息 / --profile 里看得出是哪一份
                g_specInsts.push_back(std::move(inst));
                g_specIndexOf[sig] = g_specInsts.size() - 1;
                itc = g_specIndexOf.find(sig);
            }
            dfp = &g_specInsts[itc->second];
        }
        else if (targs.empty())
        {
            for (auto &tp : dfp->typeParams)
                if (!bnd.has(tp))
                {
                    perr("%s: cannot infer %s (no argument mentions it), pass it explicitly\n",
                         nm.c_str(), tp.c_str());
                    out = Variant();
                    return true;
                }
        }
    }
    const FuncDef &def = *dfp;

    // @memo：按实参缓存返回值（递归调用自然吃缓存）
    std::string memoKey;
    bool memoHit = false;
    Variant memoVal(0LL);
    if (def.memo && !def.hasYield)
    {
        for (size_t i = 0; i < args.size(); i++)
        {
            memoKey += variantTypeName(args[i]);
            memoKey += '\x1e';
            memoKey += toStr(args[i]);
            memoKey += '\x1f';
        }
        auto &slot = g_memoCache[def.name];
        auto itm = slot.find(memoKey);
        if (itm != slot.end()) { memoHit = true; memoVal = itm->second; }
    }
    if (memoHit)
    {
        g_voidCall = ((def.retType == TOK_IDENT && def.retTypeName.empty()) || def.retType == TOK_VOID);
        out = memoVal;
        return true;
    }

    // async func：丢给子进程真并行跑，这里只返回任务句柄（await 时才等结果）
    if (g_exec && !g_trial && def.isAsync)
    {
        int tid = asyncSpawn(def.name, args);
        if (tid < 0)
        {
            perr("async: cannot start worker process for %s\n", def.name.c_str());
            out = Variant(0LL);
            g_voidCall = false;
            return true;
        }
        DictT td;
        td["__task__"] = Variant((long long)tid);
        out = Variant(td);
        g_voidCall = false;
        return true;
    }

    // 含 yield 的函数：调用时只造一个生成器返回，函数体等第一次 next 才跑（惰性）
    if (g_exec && def.hasYield)
    {
        auto gs = std::make_shared<GenState>();
        gs->fname = def.name;
        gs->callLine = callLine;
        gs->body = def.body;          // 泛型已按调用点特化过
        gs->defers = def.defers;
        gs->retVoid = (def.retType == TOK_VOID);
        gs->modScopeVal = def.modScope;
        gs->modKey = def.modKey;
        gs->frame = buildFrame(def, args, anyNamed ? &given : nullptr);
        out = Variant(gs);
        return true;
    }

    // 「只有一个 return 表达式」的函数：直接用实参算，不建帧、不逐 token 走
    // 泛型专用实例存在 g_specInsts 里、地址不保证稳定，那种情况不走快路径
    if (dfp == &funcs[fidx])
    {
        Variant fast;
        if (tryFastReturn(fidx, def, args, fast))
        {
            g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
            out = fast;
            return true;
        }
    }

    std::vector<Var> fr = buildFrame(def, args, anyNamed ? &given : nullptr);
    frames.push_back(std::move(fr));
    frameLevel.push_back(false);   // 函数帧

    YieldScope __ys;   // 这个调用里的 yield 收集器

    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, callLine});
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    ProfTimer __pt(def.name);
    runWithDefers(*this, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();
    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 引用参数：把函数里改过的值写回调用方的变量
    for (size_t k = 0; k < def.byRef.size() && k < frames.back().size(); k++)
    {
        if (!def.byRef[k]) continue;
        if (k < argSlots.size() && argSlots[k])
            *argSlots[k] = varValue(frames.back()[k]);
        else if (g_exec)
            perr("argument %d of %s must be a variable (declared as type &name)\n", (int)k + 1, nm.c_str());
    }

    // 闭包状态：这次调用改过的捕获变量存回函数值，下次调用接着用
    if (!def.captured.empty())
    {
        DictT &cap = (dfp == &funcs[fidx]) ? funcs[fidx].captured : dfp->captured;
        for (auto &x : frames.back())
        {
            auto it = cap.find(x.name);
            if (it != cap.end()) it->second = varValue(x);
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    // -> 类型：按声明的类型把返回值转一下
    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");
    if (def.hasRetFuncSig) checkRetFuncSig(ret, def.retFuncParams, nm);   // -> func(int) -> bool

    g_voidCall = ((def.retType == TOK_IDENT && def.retTypeName.empty()) || def.retType == TOK_VOID);   // 没写返回类型 / 写的 void = 空函数
    Variant finalV = yieldResult(ret, __ys.buf);
    if (def.memo && !def.hasYield)
    {
        // 缓存上限：到顶就整批丢掉，防止长跑时内存一路涨（命中率换内存）
        auto &slot = g_memoCache[def.name];
        if (slot.size() >= kMemoMax) slot.clear();
        slot[memoKey] = finalV;
    }
    out = finalV;
    return true;
}

// ---------- 函数值调用：let g = func(x) { ... }; g(1) ----------
// current 指向 '('，参数在这里解析
Variant Parser::invokeFuncValue(const Variant &fv, bool &ok)
{
    ok = false;
    if (fv.tag != Variant::TAG_FUNC) return Variant(0LL);
    std::string nm = std::get<std::string>(fv.data);
    bool bound = isBoundKey(nm);
    size_t fidx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) { fidx = i; break; }
    if (!bound && fidx == funcs.size()) return Variant(0LL);
    ok = true;

    int callLine = current.line;
    advance();   // '('
    std::vector<Variant> args;
    std::vector<Variant *> argSlots;
    std::vector<std::pair<std::string, Variant>> namedArgs;   // g(b = 1)
    std::vector<Variant *> namedSlots;
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        auto takeArg = [&]() {
            std::string pn;
            if (namedAhead(pn))
            {
                advance(); advance();
                Variant *sl = peekArgSlot();
                namedArgs.push_back({pn, parseExpr()});
                namedSlots.push_back(sl);
                argSlots.push_back(nullptr);
                anyNamed = true;
                return;
            }
            if (current.type == TOK_IDENT)
            {
                Lexer::Snap s2 = lex.snapshot();
                Token tk2 = current;
                markRecord();
                std::string vn = current.strVal;
                advance();
                bool simple = (current.type == TOK_COMMA || current.type == TOK_RPAREN);
                lex.restore(s2);
                current = tk2;
                rollbackRecord();
                argSlots.push_back(simple ? findVarRef(vn) : nullptr);
            }
            else argSlots.push_back(nullptr);
            if (anyNamed) perr("positional argument cannot follow a named one (in %s(...))\n", nm.c_str());
            pushArg(args, &argSlots);
        };
        takeArg();
        while (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; takeArg(); }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in function value call\n");

    if (!g_exec) return Variant(0LL);

    std::vector<char> given;
    // 命名实参重排：方法当值按方法形参名，函数值按函数形参名
    if (anyNamed)
    {
        const MethodDef *bmd = nullptr;
        if (bound)
        {
            std::string bowner;
            std::set<std::string> bseen;
            bmd = findMethodByNamed(g_boundMethods[nm].cls, g_boundMethods[nm].m, namedArgs, bowner, bseen);
        }
        if (bmd)
        {
            if (!arrangeNamedArgs(nm, paramNamesOfMethod(*bmd), args, namedArgs, given, &argSlots, &namedSlots)) return Variant(0LL);
        }
        else if (!bound && fidx < funcs.size())
        {
            std::vector<std::string> pnames;
            for (auto &p : funcs[fidx].params) pnames.push_back(p.second);
            if (!arrangeNamedArgs(nm, pnames, args, namedArgs, given, &argSlots, &namedSlots)) return Variant(0LL);
        }
        else
        {
            perr("%s does not take named arguments\n", nm.c_str());
            return Variant(0LL);
        }
    }

    // 方法当值：找回绑定时那个真实对象再调，字段改动会写回原对象
    if (bound)
    {
        BoundMethodRT bm = g_boundMethods[nm];
        Variant *selfPtr = nullptr;
        if (bm.livePtr && bm.livePtr->tag == Variant::TAG_OBJ &&
            objRef(bm.livePtr).type == bm.cls)
            selfPtr = bm.livePtr;
        if (!selfPtr && bm.live)
        {
            Var *root = findVarEntry(bm.varName);
            if (root)
            {
                Variant *cur = varSlot(*root);
                for (size_t pi = 0; pi < bm.path.size() && cur; pi++)
                    cur = elemRef(cur, bm.path[pi], false);
                if (cur && cur->tag == Variant::TAG_OBJ) selfPtr = cur;
            }
        }
        Variant selfCopy;
        if (!selfPtr)
        {
            selfCopy = bm.self;
            selfPtr = &selfCopy;
        }
        bool f2 = false;
        Variant r = callMethodOn(bm.cls, bm.m, selfPtr, args, f2, nullptr, anyNamed ? &given : nullptr);
        if (!f2 && g_exec) perr("%s has no method %s\n", bm.cls.c_str(), bm.m.c_str());
        if (!f2 && g_exec) perr("%s has no method %s\n", bm.cls.c_str(), bm.m.c_str());
        g_methodCall = true;
        return r;
    }

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        perr("call too deep (%s)\n", nm.c_str());
        return Variant(0LL);
    }

    fidx = chooseOverload(funcs[fidx].name, args, fidx);

    // 不拷贝整个 FuncDef（body 是 token 数组、每个 Token 带 string，拷一次就是几十次分配）
    // funcs 是 deque 且只在定义函数时就地替换（不 erase），元素地址稳定，所以拿引用是安全的
    const FuncDef &def = funcs[fidx];

    // 「只有一个 return 表达式」的函数：直接用实参算，不建帧、不逐 token 走
    {
        Variant fast;
        if (tryFastReturn(fidx, def, args, fast))
        {
            g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
            return fast;
        }
    }

    std::vector<Var> fr = buildFrame(def, args, anyNamed ? &given : nullptr);
    frames.push_back(std::move(fr));
    frameLevel.push_back(false);

    YieldScope __ys;   // 函数值调用里的 yield 收集器
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, callLine});
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    ProfTimer __pt(def.name);
    runWithDefers(*this, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();
    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 引用参数写回
    for (size_t k = 0; k < def.byRef.size() && k < frames.back().size(); k++)
    {
        if (!def.byRef[k]) continue;
        if (k < argSlots.size() && argSlots[k])
            *argSlots[k] = varValue(frames.back()[k]);
    }

    // 闭包状态：这次调用改过的捕获变量存回函数值，下次调用接着用
    if (!def.captured.empty())
    {
        for (auto &x : frames.back())
        {
            auto it = funcs[fidx].captured.find(x.name);
            if (it != funcs[fidx].captured.end()) it->second = varValue(x);
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    if (!def.retTypeName.empty())
    {
        g_voidCall = false;
        return yieldResult(ret, __ys.buf);
    }
    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");
    g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
    return yieldResult(ret, __ys.buf);
}

// 管道 |> 用：实参已经算好，直接按函数值调用（不支持命名实参 / 引用参数写回）
Variant Parser::invokeFuncValueArgs(const Variant &fv, std::vector<Variant> &args, bool &ok)
{
    ok = false;
    if (fv.tag != Variant::TAG_FUNC) return Variant(0LL);
    std::string nm = std::get<std::string>(fv.data);
    size_t fidx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) { fidx = i; break; }
    if (fidx == funcs.size()) return Variant(0LL);
    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        perr("call too deep (%s)\n", nm.c_str());
        return Variant(0LL);
    }
    fidx = chooseOverload(funcs[fidx].name, args, fidx);
    // 不拷贝整个 FuncDef（body 是 token 数组、每个 Token 带 string，拷一次就是几十次分配）
    // funcs 是 deque 且只在定义函数时就地替换（不 erase），元素地址稳定，所以拿引用是安全的
    const FuncDef &def = funcs[fidx];

    // 「只有一个 return 表达式」的函数：直接用实参算，不建帧、不逐 token 走
    {
        Variant fast;
        if (tryFastReturn(fidx, def, args, fast))
        {
            g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
            ok = true;          // 快路径也算调用成功，否则 ?() 会误判成失败
            return fast;
        }
    }

    std::vector<Var> fr = buildFrame(def, args, nullptr);
    frames.push_back(std::move(fr));
    frameLevel.push_back(false);

    YieldScope __ys;
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, 0});
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    runWithDefers(*this, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();
    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN) { ret = g_retVal; g_flow = FLOW_NORMAL; }
    else g_flow = savedFlow;

    if (!def.captured.empty())
        for (auto &x : frames.back())
        {
            auto it = funcs[fidx].captured.find(x.name);
            if (it != funcs[fidx].captured.end()) it->second = varValue(x);
        }
    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");
    g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
    ok = true;
    return yieldResult(ret, __ys.buf);
}

// limit(x --> a, 表达式)：把表达式包成匿名 lambda，左右采样 + 一阶外推
Variant Parser::parseLimit()
{
    // 进来时 'limit' 和 '(' 已经吃掉
    if (current.type != TOK_IDENT)
    {
        if (g_exec) perr("limit needs a variable name, e.g. limit(x --> 2, x*x)\n");
        return Variant(0.0);
    }
    std::string vn = current.strVal;
    advance();
    if (current.type != TOK_LIMITARROW)
    {
        if (g_exec) perr("limit needs --> for the approach, e.g. limit(x --> 2, x*x)\n");
        return Variant(0.0);
    }
    advance();

    // 趋近目标：支持 inf / -inf / +inf，其余按表达式求值
    bool atInf = false, atNegInf = false;
    Variant target(0.0);
    auto isInfName = [&](const Token &t) {
        return t.type == TOK_IDENT && (t.strVal == "inf" || t.strVal == "INF" || t.strVal == "Infinity");
    };
    if (isInfName(current))
    {
        atInf = true;
        advance();
    }
    else if (current.type == TOK_MINUS || current.type == TOK_PLUS)
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        bool neg = (current.type == TOK_MINUS);
        advance();
        if (isInfName(current))
        {
            atInf = true;
            atNegInf = neg;
            advance();
        }
        else
        {
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            target = parseExpr();
        }
    }
    else
    {
        target = parseExpr();
    }

    if (current.type != TOK_COMMA)
    {
        if (g_exec) perr("limit needs a comma: limit(x --> 2, expression)\n");
        return Variant(0.0);
    }
    advance();

    // 函数体 = return 表达式;，录成 token 供反复求值
    FuncDef fd;
    static int limSeq = 0;
    char nmbuf[64];
    snprintf(nmbuf, sizeof(nmbuf), "__limit%d", limSeq++);
    fd.name = nmbuf;
    fd.params.push_back({TOK_IDENT, vn});
    fd.paramTypeName.push_back("");
    fd.byRef.push_back(false);
    fd.hasDefault.push_back(false);
    fd.defaults.push_back(Variant(0LL));
    fd.defaultToks.push_back(std::vector<Token>());
    fd.paramNames.push_back(vn);
    fd.paramNullable.push_back(0);

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_exec = false;
    fd.body.push_back(Token(TOK_RETURN));
    parseExpr();
    lex.recording = savedRec;
    lex.recFrames.pop_back();
    g_exec = savedExec;

    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("limit missing )\n");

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

    Variant fnv = Variant::makeFunc(fd.name);
    auto at = [&](double t) -> double {
        std::vector<Variant> aa;
        aa.push_back(Variant(t));
        bool ok2 = false;
        Variant r = invokeFuncValueArgs(fnv, aa, ok2);
        if (!ok2) return std::nan("");
        return toDouble(r);
    };
    auto fmtNum = [&](double v) {
        char b[64];
        snprintf(b, sizeof(b), "%.10g", v);
        return std::string(b);
    };

    if (atInf || atNegInf)
    {
        double dir = atNegInf ? -1.0 : 1.0;
        double prev = 0.0, last = 0.0;
        for (int k = 0; k <= 6; k++)
        {
            prev = last;
            last = at(dir * std::pow(10.0, 3 + k));
            if (!std::isfinite(last))
            {
                if (g_exec) perr("the limit goes to infinity\n");
                return Variant(0.0);
            }
        }
        if (std::abs(last) < 1e-7)
        {
            last = 0.0;
        }
        else if (std::abs(last) > 1.0 && std::abs(last - prev) > 1e-3 * std::abs(last) + 1e-9)
        {
            if (g_exec) perr("the limit goes to infinity\n");
            return Variant(0.0);
        }
        return Variant(last);
    }

    double tgt = toDouble(target);
    if (!std::isfinite(tgt))
    {
        if (g_exec) perr("limit target is not a finite number\n");
        return Variant(0.0);
    }
    double vL0 = at(tgt - 1e-4), vR0 = at(tgt + 1e-4);
    double vL1 = at(tgt - 1e-5), vR1 = at(tgt + 1e-5);
    if (!std::isfinite(vL0) || !std::isfinite(vR0))
    {
        if (g_exec) perr("the limit goes to infinity\n");
        return Variant(0.0);
    }
    if (!std::isfinite(vL1) || !std::isfinite(vR1)) { vL1 = vL0; vR1 = vR0; }
    double vL = (10.0 * vL1 - vL0) / 9.0;
    double vR = (10.0 * vR1 - vR0) / 9.0;
    double scale = std::max(1.0, std::max(std::abs(vL), std::abs(vR)));
    if (std::abs(vL - vR) > 1e-6 * scale)
    {
        if (g_exec)
        {
            std::string a = fmtNum(vL), b = fmtNum(vR);
            perr("left and right limits differ (left %s, right %s)\n", a.c_str(), b.c_str());
        }
        return Variant(0.0);
    }
    double v = (vL + vR) / 2.0;
    if (std::abs(v) < 1e-9) v = 0.0;
    double r0 = std::round(v);
    if (std::abs(v - r0) < 1e-8 * scale) v = r0;
    return Variant(v);
}
// def f(x) = 表达式：注册成一个普通函数（body = return 表达式;）
void Parser::parseDefFunc()
{
    advance();                                    // def
    std::string fname = current.strVal;
    advance();                                    // 函数名
    advance();                                    // '('
    FuncDef fd;
    fd.name = fname;
    bool first = true;
    while (current.type != TOK_RPAREN && current.type != TOK_EOF)
    {
        if (!first && current.type == TOK_COMMA) advance();
        if (current.type != TOK_IDENT)
        {
            if (g_exec) perr("need a param name in def\n");
            return;
        }
        std::string pn = current.strVal;
        advance();
        fd.params.push_back({TOK_IDENT, pn});
        fd.paramTypeName.push_back("");
        fd.byRef.push_back(false);
        fd.hasDefault.push_back(false);
        fd.defaults.push_back(Variant(0LL));
        fd.defaultToks.push_back(std::vector<Token>());
        fd.paramNames.push_back(pn);
        fd.paramNullable.push_back(0);
        first = false;
    }
    if (current.type == TOK_RPAREN) advance();
    else
    {
        if (g_exec) perr("def missing )\n");
        return;
    }
    if (current.type != TOK_EQ)
    {
        if (g_exec) perr("def needs '=' before the expression, e.g. def f(x) = x*x\n");
        return;
    }
    advance();

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_exec = false;
    fd.body.push_back(Token(TOK_RETURN));
    parseExpr();
    lex.recording = savedRec;
    lex.recFrames.pop_back();
    g_exec = savedExec;
    if (current.type == TOK_SEMI) advance();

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
        // 同名旧定义就地替换（后定义覆盖前定义）。
        // 用就地替换而不是 erase + push_back：deque 里元素地址不变，
        // 调用路径拿的 FuncDef 引用才不会在「函数体里重定义函数」时悬空。
        for (size_t i = 0; i < funcs.size(); i++)
        {
            if (funcs[i].name == fname) { funcs[i] = fd; g_retPlans.erase(i); return; }
        }
    }
    funcs.push_back(fd);
}
void Parser::parseFor()
{
    // 循环自带一层作用域：循环变量、体内新声明的变量都活在这里，出了循环就没了
    // （也让循环里创建的闭包能按值捕获到「当轮」的循环变量）
    struct LoopScope
    {
        LoopScope() { frames.push_back({}); frameLevel.push_back(true); }
        ~LoopScope() { frames.pop_back(); frameLevel.pop_back(); }
    } loopScope;
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    bool forceForeach = (current.type == TOK_FOREACH);
    advance();   // 吃掉 for / foreach

    // for (i, v) in a / for (v) in a：括号是可选糖。
    // 先溜一眼括号里是不是「名字」或「名字, 名字」再接 in，是才吃掉 '('，
    // 这样 C 风格的 for (init; cond; step) 不会被误当成带括号的 foreach。
    bool forParen = false;
    if (current.type == TOK_LPAREN)
    {
        Lexer::Snap ps = lex.snapshot();
        Token pTok = current;
        auto isNameTok = [](TokenType t) {
            return t == TOK_IDENT || t == TOK_INT || t == TOK_FLOAT || t == TOK_STR ||
                   t == TOK_CHR || t == TOK_ARRAY || t == TOK_DICT || t == TOK_PTR ||
                   t == TOK_LET || t == TOK_VAR;
        };
        advance();   // 假装吃掉 '('
        bool shape = false;
        if (isNameTok(current.type))
        {
            advance();
            if (current.type == TOK_IDENT) advance();          // 带类型：for (int i) in
            if (current.type == TOK_COMMA)
            {
                advance();
                if (isNameTok(current.type))
                {
                    advance();
                    if (current.type == TOK_IDENT) advance();
                }
            }
            if (current.type == TOK_RPAREN)
            {
                advance();
                shape = (current.type == TOK_IN);
            }
        }
        lex.restore(ps);
        current = pTok;
        if (shape) { advance(); forParen = true; }   // 真的是带括号的 foreach，吃掉 '('
    }

    // init 段可以为空：for ; ; / for , , 都等价于死循环 while 1
    bool hasInit = !(current.type == TOK_COMMA || current.type == TOK_SEMI);
    TokenType declType = TOK_IDENT;   // 没写类型就当 IDENT（typedByDecl 原样返回）
    std::string name;

    if (!hasInit && forceForeach)
    {
        perr("need a var name after foreach\n");
        return;
    }

    bool exprInit = false;            // for ++i, cond, step：init 是一句表达式，不是声明
    if (hasInit)
    {
        if (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS)
        {
            exprInit = true;
            parseExpr();
        }
        else
        {
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            declType = current.type;
            advance();
        }
        // foreach T a in ...：允许在变量前写类型（T 这类泛型参数、类名都行）
        bool varTaken = false;
        if (forceForeach && current.type == TOK_IDENT)
        {
            Lexer::Snap tSnap = lex.snapshot();
            Token tType = current;
            advance();
            if (current.type == TOK_IDENT)
            {
                Token tVar = current;
                advance();
                if (current.type == TOK_IN || current.type == TOK_COMMA)
                {
                    declType = TOK_IDENT;      // 类型只作提示，不参与元素类型检查
                    name = tVar.strVal;
                    varTaken = true;
                }
                else { lex.restore(tSnap); current = tType; }
            }
            else { lex.restore(tSnap); current = tType; }
        }
        if (!varTaken)
        {
            if (current.type != TOK_IDENT)
            {
                perr("need a var name after for\n");
                return;
            }
            name = current.strVal;
            advance();
        }
        }
    }

    // for i, v in arr：两个变量时，第一个是下标、第二个是元素
    bool hasIdx = false;
    std::string idxName;
    TokenType idxType = TOK_IDENT;
    if (hasInit && !exprInit && current.type == TOK_COMMA)
    {
        advance();
        hasIdx = true;
        idxName = name;
        idxType = declType;
        declType = TOK_IDENT;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            declType = current.type;
            advance();
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a var name after ','\n");
            return;
        }
        name = current.strVal;
        advance();
    }

    // 带括号的形式：循环变量都读完了，把 ')' 收掉，下面照常等 'in'
    if (forParen && current.type == TOK_RPAREN) advance();

    // ================= foreach var in 容器 =================
    if (hasInit && !exprInit && (forceForeach || current.type == TOK_IN))
    {
        if (current.type != TOK_IN)
        {
            perr("need 'in' after foreach var\n");
            return;
        }
        advance();

        // 容器表达式：开始时求值一次；也支持区间 0..n / 0..=n
        // 区间已由 parseExpr 当场展开成数组，这里只留旧的兜底路径
        Variant cont = parseExpr();
        bool isRange = (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ);
        bool rangeIncl = (current.type == TOK_DOTDOTEQ);
        Variant rangeEnd(0LL);
        if (isRange)
        {
            advance();
            rangeEnd = parseExpr();
        }

        // 区间可带步长：0..10 step 2 / 10..0 step -2；不给就按方向自动 ±1
        long long stepVal = 1;
        bool hasStep = false;
        if (isRange && current.type == TOK_IDENT && current.strVal == "step")
        {
            advance();
            hasStep = true;
            stepVal = toInt(parseExpr());
            if (stepVal == 0)
            {
                if (g_exec) perr("range step cannot be 0\n");
                stepVal = 1;
            }
        }

        // 可选过滤：for x in xs if x > 2 { ... }（条件里能用循环变量，和推导式的 if 一个语义）
        std::vector<Token> condToks;
        bool hasCond = false;
        if (current.type == TOK_IF)
        {
            advance();
            hasCond = true;
            bool sRec = lex.recording;
            bool sG = g_exec;
            lex.recFrames.push_back(&condToks);
            lex.recording = true;
            g_exec = false;
            parseExpr();
            g_exec = sG;
            lex.recording = sRec;
            lex.recFrames.pop_back();
            skipNewlines();
        }

        if (isRange)
        {
            // 区间当场展开成数组：0..n 右开，0..=n 右闭
            long long s0 = toInt(cont);
            long long e0 = toInt(rangeEnd);
            if (!hasStep && s0 > e0) stepVal = -1;
            if (rangeIncl) e0 += (stepVal > 0 ? 1 : -1);
            long long total = (e0 > s0) ? (e0 - s0) : (s0 - e0);
            long long steps = (total + (stepVal > 0 ? stepVal : -stepVal) - 1) / (stepVal > 0 ? stepVal : -stepVal);
            if (steps > 1000000)
            {
                if (g_exec) perr("range too large (%lld)\n", steps);
                e0 = s0;
            }
            ArrayT seq;
            if (stepVal > 0)
                for (long long k = s0; k < e0; k += stepVal) seq.push_back(Variant(k));
            else
                for (long long k = s0; k > e0; k += stepVal) seq.push_back(Variant(k));
            cont = Variant(seq);
        }

        // 快照一次：body 里改容器（remove / push / clear）不会让遍历错位
        Variant iterSrc = cont;
        // for x in 对象：类里写了 iter() 就迭代它的返回值（数组 / 字符串 / 字典 / 生成器，最多 8 层）
        // hold 必须活到本次遍历结束：iter() 返回生成器时，fiber 的栈上还指着 this 那块自存
        // （曾用栈上临时 self，macOS 上直接段错误）
        std::vector<std::shared_ptr<Variant>> hold;
        if (iterSrc.tag == Variant::TAG_OBJ)
        {
            Variant cur = iterSrc;
            for (int guard = 0; guard < 8; ++guard)
            {
                std::string ccls = objRef(cur).type;
                hold.push_back(std::make_shared<Variant>(cur));
                Variant *self = hold.back().get();
                std::vector<Variant> noArgs;
                bool found = false;
                Variant got = callMethodOn(ccls, "iter", self, noArgs, found, nullptr, nullptr);
                if (!found) break;
                if (got.tag == Variant::TAG_OBJ && objRef(got).type == ccls) break;   // 自返回：防死循环
                cur = got;
                if (cur.tag != Variant::TAG_OBJ) break;
            }
            if (cur.tag == Variant::TAG_ARRAY || cur.tag == Variant::TAG_STR ||
                cur.tag == Variant::TAG_DICT || cur.tag == Variant::TAG_GEN)
                iterSrc = cur;
        }
        if (iterSrc.tag == Variant::TAG_ARRAY) iterSrc = Variant(arrCopy(iterSrc));
        else if (iterSrc.tag == Variant::TAG_DICT) iterSrc = Variant(dictCopy(iterSrc));

        // for x in xs if cond：条件里能用循环变量，所以先临时绑一轮求值；
        // 数组 / 字典 / 字符串直接预筛成副本，生成器先抽干再筛（带条数上限）。
        size_t filterBaseSz = frames.back().size();
        auto passFilter = [&](Variant keyOrIdx, Variant val, bool two) -> bool {
            if (!outer) return true;
            frames.back().resize(filterBaseSz);
            if (two) declareLocal(idxName, typedByDecl(idxType, keyOrIdx));
            declareLocal(name, typedByDecl(declType, val));
            bool okc = false;
            Variant cv = evalTokenExpr(condToks, okc);
            frames.back().resize(filterBaseSz);
            return okc && isTruthy(cv);
        };
        if (hasCond)
        {
            if (iterSrc.tag == Variant::TAG_ARRAY)
            {
                ArrayT src = arrOf(iterSrc);
                ArrayT out;
                for (size_t k = 0; k < src.size(); k++)
                    if (passFilter(Variant((long long)k), src[k], hasIdx)) out.push_back(src[k]);
                iterSrc = Variant(out);
            }
            else if (iterSrc.tag == Variant::TAG_DICT)
            {
                DictT &sd = dictOf(iterSrc);
                DictT out;
                for (size_t k = 0; k < sd.order.size(); k++)
                    if (passFilter(Variant(sd.order[k]), sd.at(sd.order[k]), true))
                        out[sd.order[k]] = sd.at(sd.order[k]);
                iterSrc = Variant(out);
            }
            else if (iterSrc.tag == Variant::TAG_STR)
            {
                std::string s = std::get<std::string>(iterSrc.data), out;
                for (size_t k = 0; k < s.size(); k++)
                    if (passFilter(Variant((long long)k), Variant(std::string(1, s[k])), hasIdx))
                        out += s[k];
                iterSrc = Variant(out);
            }
            else if (iterSrc.tag == Variant::TAG_GEN)
            {
                std::shared_ptr<GenState> gs = std::get<std::shared_ptr<GenState>>(iterSrc.data);
                ArrayT all;
                while (genNext(gs))
                {
                    all.push_back(gs->value);
                    if (all.size() > 200000)
                    {
                        if (g_exec) perr("for ... if ... over a generator is limited to 200000 items\n");
                        break;
                    }
                }
                ArrayT out;
                for (size_t k = 0; k < all.size(); k++)
                    if (passFilter(Variant((long long)k), all[k], hasIdx)) out.push_back(all[k]);
                iterSrc = Variant(out);
            }
        }

        bool brace;
        if (current.type == TOK_COLON) brace = false;
        else if (current.type == TOK_LBRACE) brace = true;
        else
        {
            perr("need ':' or '{' after foreach ... in ...\n");
            return;
        }

        // 生成器：边取边跑（真惰性），不预先展开成数组
        if (iterSrc.tag == Variant::TAG_GEN)
        {
            std::shared_ptr<GenState> gs = std::get<std::shared_ptr<GenState>>(iterSrc.data);
            advance();   // 吃掉 ':' / '{'

            bool hasFirst = outer && genNext(gs);
            if (hasFirst)
            {
                if (hasIdx) declareLocal(idxName, typedByDecl(idxType, Variant(0LL)));
                declareLocal(name, typedByDecl(declType, gs->value));
            }

            std::vector<Token> bodyToks;
            bool savedRec2 = lex.recording;
            g_loopDepth++;   // 第一轮就地执行，体里的 break/continue 要算数
            lex.recFrames.push_back(&bodyToks);
            lex.recording = true;
            if (brace) parseBraceBody(hasFirst);
            else parseSuite(hasFirst);
            lex.recFrames.pop_back();
            lex.recording = savedRec2;
            g_loopDepth--;

            std::vector<Token> elseToks;
            bool hasElse = parseLoopElse(elseToks);

            if (!outer) return;
            if (g_flow == FLOW_RETURN) return;
            if (g_flow == FLOW_BREAK)
            {
                if (flowPassesOut(myLabel)) return;
                g_breakLabel.clear();
                g_flow = FLOW_NORMAL;
                return;
            }
            g_flow = FLOW_NORMAL;

            bool broke = false;
            long long idxNo = 1;
            g_loopDepth++;
            while (genNext(gs))
            {
                if (hasIdx) refreshLoopBox(idxName);
                refreshLoopBox(name);
                if (hasIdx) declareLocal(idxName, typedByDecl(idxType, Variant(idxNo)));
                declareLocal(name, typedByDecl(declType, gs->value));
                idxNo++;
                execTokenBlock(bodyToks);
                if (g_flow == FLOW_RETURN) break;
                if (g_flow == FLOW_BREAK)
                {
                    if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
                    g_breakLabel.clear();
                    g_flow = FLOW_NORMAL;
                    broke = true;
                    break;
                }
                if (g_flow == FLOW_CONTINUE)
                {
                    if (flowPassesOut(myLabel)) break;
                    g_breakLabel.clear();
                    g_flow = FLOW_NORMAL;
                }
            }
            g_loopDepth--;
            if (hasElse && !broke && g_flow == FLOW_NORMAL) execTokenBlock(elseToks);
            return;
        }

        int count = 0;
        if (iterSrc.tag == Variant::TAG_ARRAY) count = (int)arrOf(iterSrc).size();
        else if (iterSrc.tag == Variant::TAG_STR) count = utf8Len(std::get<std::string>(iterSrc.data));
        else if (iterSrc.tag == Variant::TAG_DICT) count = (int)dictOf(iterSrc).size();
        else if (iterSrc.tag == Variant::TAG_SET) count = (int)setOf(iterSrc).size();
        else if (g_exec) perr("foreach needs an array, dict, set, a string or an object with iter()\n");

        advance();   // 吃掉 ':' / '{'

        bool runFirst = outer && count > 0;
        Variant firstElem(0LL);
        Variant firstIdx(0LL);
        if (runFirst)
        {
            foreachPair(iterSrc, 0, hasIdx, firstIdx, firstElem);
            if (hasIdx) declareLocal(idxName, typedByDecl(idxType, firstIdx));
            declareLocal(name, typedByDecl(declType, firstElem));
        }

        g_loopDepth++;   // 第一轮是就地执行，体里的 break/continue 要算数
        std::vector<Token> bodyToks;
        bool savedRec2 = lex.recording;
        lex.recFrames.push_back(&bodyToks);
        lex.recording = true;
        if (brace) parseBraceBody(runFirst);
        else parseSuite(runFirst);
        lex.recFrames.pop_back();
        lex.recording = savedRec2;
        g_loopDepth--;

        std::vector<Token> elseToks;
        bool hasElse = parseLoopElse(elseToks);

        if (!outer) return;   // 不执行的分支里，只解析一遍
        if (g_flow == FLOW_RETURN) return;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) return;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            return;          // break 出来的不跑 else
        }
        g_flow = FLOW_NORMAL;

        bool broke = false;
        g_loopDepth++;
        for (int i = 1; i < count; i++)
        {
            Variant c2 = iterSrc;

            Variant elem(0LL);
            Variant idx(0LL);
            foreachPair(c2, i, hasIdx, idx, elem);
            if (hasIdx) refreshLoopBox(idxName);
            refreshLoopBox(name);
            if (hasIdx) declareLocal(idxName, typedByDecl(idxType, idx));
            declareLocal(name, typedByDecl(declType, elem));

            execTokenBlock(bodyToks);
            if (g_flow == FLOW_RETURN) break;
            if (g_flow == FLOW_BREAK)
            {
                if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
                g_breakLabel.clear();
                g_flow = FLOW_NORMAL;
                broke = true;
                break;
            }
            if (g_flow == FLOW_CONTINUE)
            {
                if (flowPassesOut(myLabel)) break;
                g_breakLabel.clear();
                g_flow = FLOW_NORMAL;
            }
        }
        g_loopDepth--;
        if (hasElse && !broke && g_flow == FLOW_NORMAL)
            execTokenBlock(elseToks);
        return;
    }

    // ================= for init , cond , step =================
    if (hasInit && !exprInit)
    {
        if (current.type != TOK_EQ)
        {
            perr("need '=' after for var\n");
            return;
        }
        advance();
        Variant initVal = parseExpr();
        if (outer)
        {
            // 不写类型（for n = 0）时，若外层已有同名变量，就复用/改写它，
            // 而不是在循环作用域里新开一个把外层遮住
            bool reused = false;
            if (declType == TOK_IDENT)
            {
                for (int f = (int)frames.size() - 2; f >= 0 && !reused; f--)
                {
                    for (auto &x : frames[f])
                        if (x.name == name) { varAssign(x, initVal); reused = true; break; }
                    if (!frameLevel[f]) break;
                }
                if (!reused)
                    for (auto &x : scope)
                        if (x.name == name) { varAssign(x, initVal); reused = true; break; }
            }
            if (!reused) declareLocal(name, typedByDecl(declType, initVal));
        }
    }

    if (current.type == TOK_COMMA || current.type == TOK_SEMI) advance();
    else { perr("need ',' or ';' after for init\n"); return; }

    // 条件：可以为空（空 = 恒真）
    bool hasCond = !(current.type == TOK_COMMA || current.type == TOK_SEMI);
    std::vector<Token> condToks;
    Variant cond(1LL);
    if (hasCond)
    {
        bool savedRec = lex.recording;
        lex.recFrames.push_back(&condToks);
        lex.recording = true;
        cond = parseExpr();
        lex.recFrames.pop_back();
        lex.recording = savedRec;
    }

    if (current.type == TOK_COMMA || current.type == TOK_SEMI) advance();
    else { perr("need ',' or ';' after for condition\n"); return; }

    // step：可以为空；只解析不执行，录下来每轮重放
    bool hasStep = !(current.type == TOK_COLON || current.type == TOK_LBRACE);
    std::vector<Token> stepToks;
    if (hasStep)
    {
        bool savedRec2 = lex.recording;
        bool savedExec = g_exec;
        lex.recFrames.push_back(&stepToks);
        lex.recording = true;
        g_exec = false;
        parseStmt();
        g_exec = savedExec;
        lex.recFrames.pop_back();
        lex.recording = savedRec2;
    }

    bool brace;
    if (current.type == TOK_COLON) brace = false;
    else if (current.type == TOK_LBRACE) brace = true;
    else { perr("need ':' or '{' after for header\n"); return; }

    bool runFirst = outer && isTruthy(cond);
    advance();   // 吃掉 ':' / '{'

    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec3 = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(runFirst);
    else parseSuite(runFirst);
    lex.recFrames.pop_back();
    lex.recording = savedRec3;
    g_loopDepth--;

    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;
    if (g_flow == FLOW_RETURN) return;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;          // break 出来的不跑 else
    }
    g_flow = FLOW_NORMAL;

    bool broke = false;
    g_loopDepth++;
    // 三个回放用的 Lexer 只在进循环前建一次，每轮只重置下标复用：
    // 每轮新建 Lexer（容器分配）在百万级循环里是主要开销
    Lexer stepLex("");
    stepLex.replayMode = true;
    stepLex.replaySrc = &stepToks;
    Lexer condLex("");
    condLex.replayMode = true;
    condLex.replaySrc = &condToks;
    Lexer bodyLex("");
    bodyLex.replayMode = true;
    bodyLex.replaySrc = &bodyToks;

    // 循环体只有一条简单语句时，进循环前编译成后缀指令，每轮直接求值
    FastBodyPlan fBody = analyzeFastBody(bodyToks);
    int fBodyCrashes = 0;

    // ---- 标准计数循环快路径 ---------------------------------------------------
    // 每轮把条件 "i < n" 和步进 "i++" 重新走一遍词法→语法→求值链，是空循环
    // 3.7µs/轮（30 万轮 1.1s）的主因。这里只认最简单、确定无副作用的形式：
    //   条件：IDENT  ( < <= > >= == != )  ( 数字 | 另一个变量 )
    //   步进：IDENT ++ / IDENT --
    // 形态不匹配，或运行时值不是普通 int/float（dec、big、bool、对象…），
    // 当轮就整条退回原来的解析路径，语义与之前完全一致。
    int fCondOp = 0;                 // 0=不走快路径；1 < 2 <= 3 > 4 >= 5 == 6 !=
    std::string fCondRhsVar;
    Variant fCondRhsNum(0LL);
    bool fCondRhsConst = false;
    if (hasCond && condToks.size() == 3 && condToks[0].type == TOK_IDENT && condToks[0].strVal == name)
    {
        TokenType cop = condToks[1].type;
        if (cop == TOK_LT) fCondOp = 1;
        else if (cop == TOK_LE) fCondOp = 2;
        else if (cop == TOK_GT) fCondOp = 3;
        else if (cop == TOK_GE) fCondOp = 4;
        else if (cop == TOK_EQEQ) fCondOp = 5;
        else if (cop == TOK_NEQ) fCondOp = 6;
        if (fCondOp)
        {
            const Token &r = condToks[2];
            if (r.type == TOK_IDENT) fCondRhsVar = r.strVal;
            else if (r.type == TOK_NUMBER)
            {
                fCondRhsConst = true;
                fCondRhsNum = r.hasInt ? Variant(r.intVal) : Variant(r.numberVal);
            }
            else fCondOp = 0;        // 右值不是简单数字/变量：整条退回慢路径
        }
    }
    int fStep = 0;                   // 1 = ++, 2 = --
    if (hasStep && stepToks.size() == 2 && stepToks[0].type == TOK_IDENT && stepToks[0].strVal == name &&
        (stepToks[1].type == TOK_PLUSPLUS || stepToks[1].type == TOK_MINUSMINUS))
        fStep = (stepToks[1].type == TOK_PLUSPLUS) ? 1 : 2;

    while (true)
    {
        if (hasStep)
        {
            bool stepped = false;
            if (fStep)
            {
                Var *e = findVarEntry(name);
                Variant *slot = e ? varSlot(*e) : nullptr;
                if (slot && !slot->isBool &&
                    (slot->tag == Variant::TAG_INT || slot->tag == Variant::TAG_FLOAT))
                {
                    if (slot->tag == Variant::TAG_INT)
                        *slot = Variant(std::get<long long>(slot->data) + (fStep == 1 ? 1 : -1));
                    else
                        *slot = Variant(std::get<double>(slot->data) + (fStep == 1 ? 1.0 : -1.0));
                    stepped = true;
                }
            }
            if (!stepped) { stepLex.replayIdx = 0; execTokenBlockWith(stepLex); }   // continue 也会落到这里（先做 step 再判条件）
        }
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
        }
        g_flow = FLOW_NORMAL;

        if (hasCond)
        {
            bool condDone = false;
            if (fCondOp)
            {
                Var *le = findVarEntry(name);
                Variant *ls = le ? varSlot(*le) : nullptr;
                const Variant *rs = nullptr;
                if (fCondRhsConst) rs = &fCondRhsNum;
                else
                {
                    Var *re = findVarEntry(fCondRhsVar);
                    rs = re ? varSlot(*re) : nullptr;
                }
                if (ls && rs && !ls->isBool && !rs->isBool &&
                    (ls->tag == Variant::TAG_INT || ls->tag == Variant::TAG_FLOAT) &&
                    (rs->tag == Variant::TAG_INT || rs->tag == Variant::TAG_FLOAT))
                {
                    if (ls->tag == Variant::TAG_INT && rs->tag == Variant::TAG_INT)
                    {
                        long long a = std::get<long long>(ls->data);
                        long long b = std::get<long long>(rs->data);
                        bool t = (fCondOp == 1) ? (a < b) : (fCondOp == 2) ? (a <= b) :
                                 (fCondOp == 3) ? (a > b) : (fCondOp == 4) ? (a >= b) :
                                 (fCondOp == 5) ? (a == b) : (a != b);
                        condDone = true;
                        if (!t) break;
                    }
                    else
                    {
                        double a = (ls->tag == Variant::TAG_INT) ? (double)std::get<long long>(ls->data)
                                                                : std::get<double>(ls->data);
                        double b = (rs->tag == Variant::TAG_INT) ? (double)std::get<long long>(rs->data)
                                                                : std::get<double>(rs->data);
                        bool t = (fCondOp == 1) ? (a < b) : (fCondOp == 2) ? (a <= b) :
                                 (fCondOp == 3) ? (a > b) : (fCondOp == 4) ? (a >= b) :
                                 (fCondOp == 5) ? (a == b) : (a != b);
                        condDone = true;
                        if (!t) break;
                    }
                }
            }
            if (!condDone)
            {
                condLex.replayIdx = 0;
                Parser cp(condLex);
                if (!isTruthy(cp.parseExpr())) break;
            }
        }

        refreshLoopBox(name);
        if (fBody.ok && execFastBody(fBody)) { /* 快路径已执行 */ }
        else
        {
            fBodyCrashes++;
            if (fBodyCrashes > 3) fBody.ok = false;   // 中间形态变了，就别再试了
            bodyLex.replayIdx = 0;
            execTokenBlockWith(bodyLex);
        }
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
        }
        g_flow = FLOW_NORMAL;
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL)
        execTokenBlock(elseToks);
}

void Parser::parseIf(bool alreadyTaken)
{
    advance();   // 吃掉 if
    // if let a = expr：expr 不是 null 才进，并把值绑到 a（else / elif 照常用）
    bool isLet = false;
    std::string letName;
    if (current.type == TOK_LET || current.type == TOK_VAR)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("need a name after if let\n");
            return;
        }
        letName = current.strVal;
        advance();
        if (current.type != TOK_EQ)
        {
            perr("need '=' after if let name\n");
            return;
        }
        advance();
        isLet = true;
    }
    Variant cond = parseExpr();
    bool condTrue;
    if (isLet)
    {
        condTrue = (cond.tag != Variant::TAG_NULL);
        if (condTrue && g_exec) declareLocal(letName, cond);
    }
    else condTrue = isTruthy(cond);
    bool taken = !alreadyTaken && condTrue && g_exec;
    bool anyTaken = taken || alreadyTaken;

    if (current.type == TOK_COLON)
    {
        advance();
        parseSuite(taken);
    }
    else if (current.type == TOK_LBRACE)
    {
        parseBraceSuite(taken);
    }
    else
    {
        perr("need ':' or '{' after if condition\n");
        return;
    }
    if (g_flow != FLOW_NORMAL) anyTaken = true;   // 命中的分支里 break/continue 了

    // elif 链
    while (true)
    {
        skipSeparators();
        if (current.type == TOK_ELIF)
        {
            advance();
            Variant c2 = parseExpr();
            bool t2 = !anyTaken && g_exec && isTruthy(c2);
            anyTaken = anyTaken || t2;

            if (current.type == TOK_COLON) { advance(); parseSuite(t2); }
            else if (current.type == TOK_LBRACE) parseBraceSuite(t2);
            else { perr("need ':' or '{' after elif condition\n"); return; }
            if (g_flow != FLOW_NORMAL) anyTaken = true;   // 分支里 break/continue 了，后面的分支不再跑
            continue;
        }
        if (current.type == TOK_ELSE)
        {
            advance();
            bool t3 = !anyTaken && g_flow == FLOW_NORMAL;
            if (current.type == TOK_IF)          // else if：当成嵌套 if，把已命中状态带下去
            {
                parseIf(!t3);
                return;
            }
            if (current.type == TOK_COLON) { advance(); parseSuite(t3); }
            else if (current.type == TOK_LBRACE) parseBraceSuite(t3);
            else perr("need ':' or '{' after else\n");
        }
        break;
    }
}

// 标准运算符 token → 符号串（operator 定义时兜底用：万一 rawOpNext 被探测消耗掉了）
static std::string stdOpTokenSym(TokenType t)
{
    switch (t)
    {
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_PERCENT: return "%";
        case TOK_POW: return "**";
        case TOK_EQEQ: return "==";
        case TOK_NEQ: return "!=";
        case TOK_LT: return "<";
        case TOK_GT: return ">";
        case TOK_LE: return "<=";
        case TOK_GE: return ">=";
        case TOK_AND: return "&&";
        case TOK_OR: return "||";
        case TOK_BITAND: return "&";
        case TOK_BITOR: return "|";
        case TOK_XOR: return "^";
        case TOK_TILDE: return "~";
        case TOK_NOT: return "!";
        case TOK_SHL: return "<<";
        case TOK_SHR: return ">>";
        case TOK_NULLCOALESCE: return "??";
        default: return "";
    }
}

// operator+ (int a, int b) -> int { ... }
// operator-(P a) -> P { ... }            一元
// operator%% (int a, int b) -> int { ... }  全新的符号（先定义后使用）
void Parser::parseOperatorDef()
{
    advance();   // 吃掉 operator
    std::string sym;
    bool ateSym = false;
    if (current.type == TOK_USEROP) sym = current.strVal;
    else if (current.type == TOK_LBRACK)
    {
        // operator[]：下标重载，符号是 "[]"
        advance();
        if (current.type != TOK_RBRACK)
        {
            perr("need ']' to make operator[]\n");
            return;
        }
        advance();
        sym = "[]";
        ateSym = true;
    }
    else if (current.type == TOK_LPAREN)
    {
        // operator()：调用重载，符号是 "()"；后面紧跟的 '(' 才是形参列表
        advance();
        if (current.type != TOK_RPAREN)
        {
            perr("need ')' to make operator()\n");
            return;
        }
        advance();
        sym = "()";
        ateSym = true;
    }
    else sym = stdOpTokenSym(current.type);
    if (sym.empty())
    {
        perr("need an operator symbol after operator\n");
        return;
    }
    int symLine = current.line;
    if (!ateSym) advance();

    FuncDef fd;
    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after operator %s\n", sym.c_str());
        return;
    }
    advance();

    while (current.type != TOK_RPAREN)
    {
        TokenType t = TOK_IDENT;
        std::string ptd;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            t = current.type;
            ptd = parseTypeDesc();
        }
        else if (current.type == TOK_IDENT)
        {
            std::string cls = scanClassPath();
            if (!cls.empty()) ptd = cls;
        }
        bool byRef = false;
        if (current.type == TOK_BITAND) { byRef = true; advance(); }   // int &x
        if (current.type != TOK_IDENT)
        {
            perr("need a param name in operator %s\n", sym.c_str());
            return;
        }
        std::string pname = current.strVal;
        advance();
        fd.params.push_back({t, pname});
        fd.paramTypeName.push_back(ptd);
        fd.byRef.push_back(byRef);
        fd.hasDefault.push_back(false);
        fd.defaults.push_back(Variant(0LL));
        fd.defaultToks.push_back({});
        fd.paramNames.push_back(pname);
        if (current.type == TOK_COMMA) advance();
        else break;
    }
    if (current.type == TOK_RPAREN) advance();
    else { perr("operator params missing )\n"); return; }

    // -> 返回类型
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
        }
        else if (current.type == TOK_IDENT)
        {
            std::string cls = scanClassPath();
            if (cls.empty()) { cls = current.strVal; advance(); }
            fd.retTypeName = cls;
        }
        else
        {
            perr("need a type after ->\n");
            return;
        }
    }

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' for operator body\n");
        return;
    }
    advance();

    int arity = (int)fd.params.size();
    // 同一符号可以被不同类型各重载一份，所以注册名带序号，避免互相覆盖
    std::string key = sym + "#" + std::to_string(arity);
    int seq = (int)g_userOps[key].size();
    std::string regName = "op@" + sym + "@" + std::to_string(arity) + "#" + std::to_string(seq);
    fd.name = regName;

    size_t fdIdx = funcs.size();
    funcs.push_back(fd);
    fdIdx = funcs.size() - 1;

    // 登记到符号表：一是给 Lexer 认这个符号，二是给求值时查
    {
        auto &lst = g_userOps[key];
        bool have = false;
        for (auto &x : lst) if (x == regName) { have = true; break; }
        if (!have) lst.push_back(regName);
    }
    g_userOpSyms.insert(sym);
    if (isStdOpSym(sym)) g_userOpSyms.erase(sym);   // 标准符号不需要词法层插手

    // 函数体：只解析不执行，token 录下来，调用时重放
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
    g_curStatics = nullptr;
    g_exec = savedExec;

    for (auto &sv : fd.statics) sv.key = regName + "::" + sv.name;
    funcs[fdIdx] = fd;
    (void)symLine;
}

// ---------- 断点调试（esc --debug 脚本 [--break 5] [--break 12,20]） ----------
// 做法很直接：每条语句执行前看一眼「这一行有没有断点 / 是不是刚按了下一步」，命中就停下来进小 REPL。
// 因为挂在 parseStmt 上，函数体、循环每一轮、import 进来的模块语句都能停。
bool g_debugMode = false;
std::set<int> g_breakpoints;
bool g_debugStepOnce = false;    // 下一步：执行完当前语句就停在下一句
bool g_debugBusy = false;        // 正在 REPL 里（防重入）
bool g_debugEOF = false;         // stdin 断了：后面不再停，直接跑完
std::vector<std::string> g_dbgSrcLines;

// DAP（VS Code 调试适配器）模式：dbgHook 不做小 REPL，改交给 50_cli 里的协议主循环
bool g_dapMode = false;
void (*g_dapPauseHook)(int ln) = nullptr;

static void dbgHelp()
{
    printf("  n / s        下一步（进函数）\n");
    printf("  c            继续到下一个断点\n");
    printf("  p <表达式>    求值并打印，如 p x + 1\n");
    printf("  v            看当前可见变量\n");
    printf("  b <行号>      加断点        db <行号>  删断点        bl  列断点\n");
    printf("  l            看当前行附近的源码\n");
    printf("  bt           调用栈\n");
    printf("  q            结束调试\n");
}

static void dbgShowLine(int ln, int ctx)
{
    int from = std::max(1, ln - ctx);
    int to = std::min((int)g_dbgSrcLines.size(), ln + ctx);
    for (int k = from; k <= to; k++)
        printf("%s%4d | %s\n", k == ln ? "-> " : "   ", k, g_dbgSrcLines[k - 1].c_str());
}

static void dbgRepl(int ln)
{
    printf("\n[break] 第 %d 行\n", ln);
    dbgShowLine(ln, 1);
    std::string cmd;
    while (true)
    {
        printf("(dbg) ");
        fflush(stdout);
        if (!std::getline(std::cin, cmd))
        {
            printf("\n[debug] 输入结束，后面的断点不再停\n");
            g_debugEOF = true;
            g_debugStepOnce = false;
            return;
        }
        while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == '\n')) cmd.pop_back();
        std::string t = cmd;
        while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
        if (t.empty()) continue;

        if (t == "n" || t == "next" || t == "s" || t == "step")
        {
            g_debugStepOnce = true;
            return;
        }
        if (t == "c" || t == "continue")
        {
            g_debugStepOnce = false;
            return;
        }
        if (t == "q" || t == "quit" || t == "exit")
        {
            printf("[debug] 停止\n");
            throw EscFatal{0};
        }
        if (t == "v" || t == "vars" || t == "locals")
        {
            bool any = false;
            for (int f = (int)frames.size() - 1; f >= 0; f--)
                for (auto &v : frames[f])
                {
                    printf("  %-22s = %s\n", v.name.c_str(), toStr(varValue(v)).c_str());
                    any = true;
                }
            for (auto &v : scope)
            {
                printf("  %-22s = %s\n", v.name.c_str(), toStr(varValue(v)).c_str());
                any = true;
            }
            if (!any) printf("  (没有可见变量)\n");
            continue;
        }
        if (t == "bl" || t == "breaks")
        {
            if (g_breakpoints.empty()) printf("  (没有断点)\n");
            for (int b : g_breakpoints) printf("  第 %d 行\n", b);
            continue;
        }
        if (t.rfind("b ", 0) == 0)
        {
            int n = atoi(t.c_str() + 2);
            if (n <= 0) printf("  用法：b 行号\n");
            else { g_breakpoints.insert(n); printf("  断点已加：第 %d 行\n", n); }
            continue;
        }
        if (t.rfind("db ", 0) == 0)
        {
            int n = atoi(t.c_str() + 3);
            if (g_breakpoints.erase(n)) printf("  断点已删：第 %d 行\n", n);
            else printf("  这一行没有断点\n");
            continue;
        }
        if (t == "l" || t == "list")
        {
            dbgShowLine(ln, 3);
            continue;
        }
        if (t == "bt" || t == "stack")
        {
            if (g_callStack.empty()) printf("  (在顶层)\n");
            for (int i = (int)g_callStack.size() - 1; i >= 0; i--)
                printf(trMsg("  in %s() (called at line %d)\n", "  在 %s() 里（第 %d 行调用）\n"),
                       g_callStack[i].func.c_str(), g_callStack[i].line);
            continue;
        }
        if (t.rfind("p ", 0) == 0)
        {
            std::string expr = t.substr(2);
            Lexer le(expr);
            Parser pe(le);
            Variant v = pe.parseExpr();
            printf("  %s\n", toStr(v).c_str());
            continue;
        }
        if (t == "h" || t == "help" || t == "?")
        {
            dbgHelp();
            continue;
        }
        printf("  不认识的命令，按 h 看帮助\n");
    }
}

// 语句执行前的钩子：断点命中或「下一步」就停
static void dbgHook(int ln)
{
    if (g_dapMode && g_dapPauseHook) { g_dapPauseHook(ln); return; }
    if (!g_debugMode || g_debugEOF || g_debugBusy) return;
    bool hit = g_breakpoints.count(ln) > 0;
    if (!hit && !g_debugStepOnce) return;
    g_debugStepOnce = false;
    g_debugBusy = true;
    dbgRepl(ln);
    g_debugBusy = false;
}

void Parser::parseStmt()
{
    // --cov：记语句命中（g_covAll 连预扫一起记，算分母）
    if (g_covOn)
    {
        std::string f = (!g_modCtx.empty() && !g_modCtx.back().empty()) ? g_modCtx.back() : g_scriptFile;
        if (f.empty()) f = "<script>";
        std::lock_guard<std::mutex> covLk(g_covMutex);   // worker 线程会并发进来
        g_covAll[f].insert(current.line);
        if (g_exec) g_covHit[f].insert(current.line);
    }
    // --diagnose --run 的试跑刹车：语句预算 + 时间上限，死循环也最多跑三秒
    if (g_trial)
    {
        if (g_trialBudget <= 0) throw TrialStop{};
        --g_trialBudget;
        if ((g_trialBudget & 2047) == 0 && std::chrono::steady_clock::now() > g_trialDeadline)
            throw TrialStop{};
    }
    // --debug：每条语句执行前看一眼断点 / 单步（录制、预扫阶段不触发）
    if (g_debugMode && g_exec) dbgHook(current.line);
    // --trace：每条语句执行前打一行位置（录制/预扫阶段不打）
    if (g_trace && g_exec)
    {
        printf("  [trace] %d:%d  %s\n", current.line, current.col,
               current.type == TOK_IDENT ? current.strVal.c_str() : "");
    }
    // async func f(...)：异步函数声明（执行仍按同步，真并发用 thread 内置）
    if (current.type == TOK_IDENT && current.strVal == "async")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        std::vector<size_t> savedRec = recSizes;
        markRecord();
        advance();
        bool isFunc = (current.type == TOK_FUNC);
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        recSizes = savedRec;
        if (isFunc)
        {
            advance();    // async
            g_asyncNext = true;
            parseFunc();  // func ...
            g_asyncNext = false;
            return;
        }
    }
    // 短声明：name := expr（当前作用域没有就声明，有就赋值）
    if (current.type == TOK_IDENT)
    {
        Lexer::Snap sCE = lex.snapshot();
        Token tCE = current;
        markRecord();
        std::string nmCE = current.strVal;
        advance();
        bool isCE = (current.type == TOK_COLONEQ);
        lex.restore(sCE);
        current = tCE;
        rollbackRecord();
        if (isCE)
        {
            advance();   // 名字
            advance();   // :=
            Variant val = parseExpr();
            if (g_exec) setVar(nmCE, val);
            return;
        }
    }
    // @memo / @deprecated：装饰下一个定义（func / 方法）
    if (current.type == TOK_USEROP && current.strVal.size() > 1 && current.strVal[0] == '@')
    {
        std::string dec = current.strVal.substr(1);
        advance();
        if (dec == "memo") g_memoNext = true;
        else if (dec == "deprecated") g_deprNext = true;
        // 装饰器独占一行时，下一行（或下一个 ;）才是被装饰的定义
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        parseStmt();
        g_memoNext = false;
        g_deprNext = false;
        return;
    }
    // {a, b} = xs / [a, [b, c]] = xs：解构赋值到已有变量
    if (current.type == TOK_LBRACE || current.type == TOK_LBRACK)
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        std::vector<size_t> savedRec = recSizes;
        markRecord();
        // 先看一眼括号里是不是「名字列表」形态，避免把普通的 {1, 2} / {"k": v} 字面量当模式解析
        bool looksPat = true;
        int depth = 1;
        advance();   // { 或 [
        while (current.type != TOK_EOF)
        {
            TokenType tt = current.type;
            if (tt == TOK_LBRACE || tt == TOK_LBRACK) { depth++; advance(); continue; }
            if (tt == TOK_RBRACE || tt == TOK_RBRACK)
            {
                depth--;
                advance();
                if (depth == 0) break;
                continue;
            }
            if (tt == TOK_NEWLINE) { advance(); continue; }
            if (!(tt == TOK_COMMA || tt == TOK_IDENT || tt == TOK_STRING || tt == TOK_COLON ||
                  tt == TOK_ELLIPSIS))
            {
                looksPat = false;
                break;
            }
            advance();
        }
        bool isDestrAssign = (looksPat && depth == 0 && current.type == TOK_EQ);
        if (isDestrAssign)
        {
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            recSizes = savedRec;
            DestrPat pat0;
            if (!parseDestrPat(pat0)) return;
            if (current.type != TOK_EQ) return;
            advance();   // =
            Variant dv = parseExpr();
            bindDestrPatAt(pat0, dv);
            return;
        }
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        recSizes = savedRec;
    }
    // assert cond / assert cond, "msg"：语句形式（assert(...) 仍走内置调用）
    if (current.type == TOK_IDENT && current.strVal == "assert")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        std::vector<size_t> savedRec = recSizes;
        markRecord();
        advance();
        bool exprForm = !(current.type == TOK_LPAREN || current.type == TOK_DOT ||
                          current.type == TOK_LBRACK || current.type == TOK_EQ ||
                          current.type == TOK_PLUS_EQ || current.type == TOK_MINUS_EQ);
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        recSizes = savedRec;
        if (exprForm)
        {
            advance();   // assert
            Variant cond = parseExpr(false);
            std::string msg = "assertion failed";
            if (current.type == TOK_COMMA)
            {
                advance();
                msg = toStr(parseExpr(false));
            }
            if (g_exec && !isTruthy(cond)) perr("assert failed: %s\n", msg.c_str());
            return;
        }
    }
    // match expr { 模式: 值 }：语句位置直接写，值丢弃（臂体是表达式或块体）
    if (current.type == TOK_IDENT && current.strVal == "match" && peekMatchStmt())
    {
        parseMatch(true);
        return;
    }
    // def f(x) = 表达式：等价 func f(x) { return 表达式; }（表达式级函数）
    if (current.type == TOK_IDENT && current.strVal == "def")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();
        bool okName = (current.type == TOK_IDENT);
        if (okName) advance();
        bool isDef = okName && current.type == TOK_LPAREN;
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (isDef) { parseDefFunc(); return; }
    }
    // operator+ (int a, int b) -> int { ... }：顶层运算符重载（含全新的符号）
    if (current.type == TOK_IDENT && current.strVal == "operator")
    {
        parseOperatorDef();
        return;
    }
    // type 名字 = 目标类型：类型别名（type Score = int / type P = Point）
    if (current.type == TOK_IDENT && current.strVal == "type")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();                              // type
        bool real = (current.type == TOK_IDENT);
        std::string an;
        if (real) { an = current.strVal; advance(); }
        if (real && current.type == TOK_EQ)
        {
            advance();
            TokenType at = current.type;
            std::string an2;
            if (at == TOK_IDENT) { an2 = current.strVal; advance(); }
            else if (at == TOK_LET || at == TOK_VAR || at == TOK_INT || at == TOK_FLOAT || at == TOK_CHR ||
                     at == TOK_STR || at == TOK_ARRAY || at == TOK_DICT || at == TOK_PTR || at == TOK_VOID) advance();
            else
            {
                if (g_exec) perr("need a type after 'type %s ='\n", an.c_str());
                rollbackRecord();
                return;
            }
            if (g_exec)
            {
                if (at == TOK_IDENT && !findStruct(an2))
                    perr("%s is not a type, cannot alias it\n", an2.c_str());
                else g_typeAlias[an] = {at, an2};
            }
            rollbackRecord();
            return;
        }
        lex.restore(s0);
        current = t0;
        rollbackRecord();
    }
    // export 修饰下一个顶层定义（func / class / struct / enum / 变量）
    if (current.type == TOK_IDENT && current.strVal == "export")
    {
        advance();
        g_exportNext = true;
        parseStmt();
        g_exportNext = false;
        return;
    }
    // if / elif / else
    if (current.type == TOK_IF)
    {
        parseIf();
        return;
    }
    // namespace 名字 { ... }
    if (current.type == TOK_NAMESPACE)
    {
        parseNamespace();
        return;
    }
    // pass：空语句，什么都不做（占位用）
    if (current.type == TOK_PASS)
    {
        advance();
        return;
    }
    // yield 值：交给当前函数的收集器（函数结束时整体作为返回值）
    if (current.type == TOK_IDENT && current.strVal == "yield")
    {
        parseYield();
        return;
    }
    // using 别名 replace 目标：给名字起个别号，两个名字都能正常用
    if (current.type == TOK_IDENT && current.strVal == "using")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();                     // using
        std::string al, tg;
        bool ok = false;
        if (current.type == TOK_IDENT)
        {
            al = current.strVal;
            advance();
            if (current.type == TOK_IDENT && current.strVal == "replace")
            {
                advance();
                // 目标可以是名字、内置函数名，也可以是 str/int/float/chr 这类转换名
                if (current.type == TOK_IDENT || current.type == TOK_STR || current.type == TOK_INT ||
                    current.type == TOK_FLOAT || current.type == TOK_CHR)
                {
                    tg = current.strVal;
                    advance();
                    ok = true;
                }
            }
        }
        if (!ok)
        {
            bool hadAliasName = !al.empty();   // 读到了名字，说明确实是 using 语句，只是写错了
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (hadAliasName && g_exec)
            {
                perr("expected: using 别名 replace 目标\n");
                return;
            }
        }
        else
        {
            if (g_exec) registerAlias(al, tg);
            return;
        }
    }
    // static int n = 0：函数级静态局部变量（跨调用保持）
    if (current.type == TOK_IDENT && current.strVal == "static")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();      // static
        TokenType st = TOK_IDENT;
        bool okProbe = false;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        { st = current.type; advance(); }
        else if (current.type == TOK_IDENT) advance();   // 类名类型
        if (current.type == TOK_IDENT) okProbe = true;
        if (!okProbe)
        {
            lex.restore(s0);
            current = t0;
            rollbackRecord();
        }
        else
        {
            std::string vn = current.strVal;
            advance();
            std::vector<Token> dtoks;
            if (current.type == TOK_EQ)
            {
                advance();
                bool savedRec = lex.recording;
                bool savedG = g_exec;
                g_exec = false;
                lex.recFrames.push_back(&dtoks);
                lex.recording = true;
                parseExpr();
                lex.recording = savedRec;
                lex.recFrames.pop_back();
                g_exec = savedG;
            }
            if (g_curStatics)
            {
                StaticVar sv;
                sv.name = vn;
                sv.type = st;
                sv.defToks = dtoks;
                sv.key = "";     // parseFunc/parseMethodDef 录完再补（那时才知道函数名）
                bool dup = false;
                for (auto &x : *g_curStatics)
                    if (x.name == vn) { dup = true; break; }
                if (!dup) g_curStatics->push_back(sv);
            }
            rollbackRecord();     // 声明语句本身不进函数体（值由 runWithDefers 注入）
            return;
        }
    }
    // label 名字:  块内跳转的标签。本身什么都不做，只是给 goto 一个落脚点；
    // token 要原样留在块的 token 流里（goto 靠下标找它）
    if (current.type == TOK_IDENT && current.strVal == "label")
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        advance();                       // label
        bool isDef = false;
        if (current.type == TOK_IDENT)
        {
            advance();                   // 名字
            isDef = (current.type == TOK_COLON);
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        if (isDef)
        {
            advance();                   // label
            advance();                   // 名字
            advance();                   // ':'
            return;
        }
    }
    // goto 名字   跳到同一块（或外层块）里的标签
    if (current.type == TOK_IDENT && current.strVal == "goto")
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        advance();
        bool isGo = (current.type == TOK_IDENT);
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        if (isGo)
        {
            advance();                   // goto
            std::string nm = current.strVal;
            advance();                   // 名字
            if (!g_exec) return;         // 录制阶段只记账，不真跳
            for (int i = (int)g_gotoBlocks.size() - 1; i >= 0; i--)
            {
                GotoBlock &b = g_gotoBlocks[i];
                if (b.funcDepth != g_funcDepth) break;   // 不跨函数跳
                std::map<std::string, size_t>::iterator it = b.labels.find(nm);
                if (it == b.labels.end()) continue;
                g_gotoTargetBlock = b.id;
                g_gotoTargetPos = it->second;
                g_flow = FLOW_GOTO;
                if (getenv("ESC_GOTO_DEBUG"))
                    fprintf(stderr, "[goto] %s -> block #%llu pos=%zu (stack=%zu depth=%d)\n",
                            nm.c_str(), (unsigned long long)b.id, it->second, g_gotoBlocks.size(), g_funcDepth);
                return;
            }
            perr(("goto 找不到标签 '" + nm + "'（标签要写在同一块或外层块里，写法是 label " + nm + ":）\n").c_str());
            return;
        }
    }
    // defer { ... }：函数出口统一执行（后写的先执行）
    if (current.type == TOK_IDENT && current.strVal == "defer")
    {
        bool canDefer = !g_deferFrames.empty();
        if (!canDefer && g_exec) perr("defer only works inside a func\n");
        markRecord();          // 连 "defer"/"{" 也要从外层 body 里删掉
        std::vector<size_t> szBefore;               // 兜底：rollbackRecord 在帧数变化时会整段跳过，这里自己记一份
        for (size_t i = 0; i < lex.recFrames.size(); i++) szBefore.push_back(lex.recFrames[i]->size());
        advance();             // 吃掉 defer
        if (current.type != TOK_LBRACE)
        {
            // defer 一条语句（defer print("bye") / defer cleanup()）：
            // 录成一条语句，同样留到函数出口按 LIFO 跑
            std::vector<Token> dts;
            bool savedRec = lex.recording;
            bool savedG = g_exec;
            lex.recFrames.push_back(&dts);
            lex.recording = true;
            g_exec = false;
            parseStmt();
            g_exec = savedG;
            lex.recording = savedRec;
            lex.recFrames.pop_back();
            std::vector<Token> copy1 = dts;
            rollbackRecord();
            for (size_t i = 0; i < lex.recFrames.size() && i < szBefore.size(); i++)
                if (lex.recFrames[i]->size() > szBefore[i]) lex.recFrames[i]->resize(szBefore[i]);
            if (g_curDefers) g_curDefers->push_back(copy1);
            else if (canDefer) g_deferFrames.back().push_back(copy1);
            return;
        }
        advance();             // 吃掉 '{'（在开录之前，块内容里就不会有它）
        std::vector<Token> dts;
        bool savedRec = lex.recording;
        lex.recFrames.push_back(&dts);
        lex.recording = true;
        bool savedG = g_exec;
        g_exec = false;
        parseBraceBody(false, false);
        g_exec = savedG;
        lex.recording = savedRec;
        lex.recFrames.pop_back();
        std::vector<Token> copy = dts;
        rollbackRecord();      // 这段 token 不要留在外层函数体里（出口才跑）
        for (size_t i = 0; i < lex.recFrames.size() && i < szBefore.size(); i++)
            if (lex.recFrames[i]->size() > szBefore[i]) lex.recFrames[i]->resize(szBefore[i]);
        if (g_curDefers) g_curDefers->push_back(copy);
        else if (canDefer) g_deferFrames.back().push_back(copy);
        return;
    }
    // while / until
    if (current.type == TOK_WHILE || current.type == TOK_UNTIL)
    {
        parseWhile();
        return;
    }
    if (current.type == TOK_IDENT && current.strVal == "repeat")
    {
        // repeat(3) 是对同名函数/方法的普通调用；其余按 repeat 语句解析
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();
        bool isCall = (current.type == TOK_LPAREN);
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (!isCall)
        {
            parseRepeat();
            return;
        }
    }
    if (current.type == TOK_IDENT && current.strVal == "loop")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();
        bool isStmt = (current.type == TOK_LBRACE || current.type == TOK_COLON ||
                       current.type == TOK_NEWLINE || current.type == TOK_INDENT);
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (isStmt)
        {
            parseLoop();
            return;
        }
    }
    // do ... while
    if (current.type == TOK_DO)
    {
        parseDo();
        return;
    }
    // switch
    if (current.type == TOK_SWITCH)
    {
        parseSwitch();
        return;
    }
    // func 定义
    if (current.type == TOK_FUNC)
    {
        // func NAME (  → 函数定义
        // func ( / funcref NAME → 函数值类型的变量声明：funcref cb = add / func(int) -> int cb = add
        if (funcStartsDef()) { parseFunc(); return; }
    }
    // return
    if (current.type == TOK_RETURN)
    {
        advance();
        bool hasValue = !(current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
                          current.type == TOK_RBRACE || current.type == TOK_EOF ||
                          current.type == TOK_DEDENT || current.type == TOK_ELSE ||
                          current.type == TOK_ELIF || current.type == TOK_CASE);
        Variant rv(0LL);
        if (hasValue)
            rv = parseExpr();
            // return 1, 2：多值返回打包成数组
            if (current.type == TOK_COMMA)
            {
                ArrayT multi;
                multi.push_back(rv);
                while (current.type == TOK_COMMA)
                {
                    advance();
                    multi.push_back(parseExpr());
                }
                rv = Variant(multi);
            }
        if (!g_exec) return;                 // 没命中的分支里不算数
        if (g_funcDepth == 0)
        {
            perr("return outside func\n");
            return;
        }
        if (hasValue && g_curRetVoid)
            perr("this function is declared -> void; return without a value\n");
        g_retVal = rv;
        g_flow = FLOW_RETURN;
        return;
    }
    // for / foreach
    if (current.type == TOK_FOR || current.type == TOK_FOREACH)
    {
        parseFor();
        return;
    }
    // global a, b：函数里声明「这几个名字指全局」
    if (current.type == TOK_GLOBAL)
    {
        advance();
        while (current.type == TOK_IDENT)
        {
            std::string nm = current.strVal;
            advance();
            if (g_exec)
            {
                // 第一次声明：把这个名字原有的值搬进共享表，各文件看到的就是同一份
                Variant init(0LL);
                bool got = false;
                if (!frames.empty())
                    for (auto &x : frames.back())
                        if (x.name == nm) { init = varValue(x); got = true; break; }
                if (!got)
                    for (auto &x : scope)
                        if (x.name == nm) { init = varValue(x); got = true; break; }
                if (!got && !g_modScope.empty() && g_modScope.back())
                {
                    auto it = g_modScope.back()->find(nm);
                    if (it != g_modScope.back()->end()) init = it->second;
                }
                sharedDeclareGlobal(nm, init);   // 登记名字 + 没有就新建，内部加锁
            }
            // 可选初始化：global x = 0
            if (current.type == TOK_EQ)
            {
                advance();
                Variant v = parseExpr();
                if (g_exec) setVar(nm, v);
            }
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        return;
    }
    // fallthrough：switch 里接着执行下一个分支
    if (current.type == TOK_FALLTHROUGH)
    {
        advance();
        if (g_exec) g_fallThrough = true;
        return;
    }
    // try / catch
    if (current.type == TOK_TRY)
    {
        parseTry();
        return;
    }
    // import "file.esc"
    if (current.type == TOK_IMPORT)
    {
        parseImport();
        return;
    }
    // 标签：outer: while ...
    if (current.type == TOK_IDENT && isLoopLabelAhead())
    {
        g_pendingLabel = current.strVal;
        advance();   // 标签名
        advance();   // ':'
        if (current.type == TOK_WHILE || current.type == TOK_UNTIL) parseWhile();
        else if (current.type == TOK_DO) parseDo();
        else parseFor();
        return;
    }
    // break / continue
    if (current.type == TOK_BREAK || current.type == TOK_CONTINUE)
    {
        bool isBreak = (current.type == TOK_BREAK);
        advance();
        std::string lbl;
        if (current.type == TOK_IDENT)
        {
            lbl = current.strVal;   // break outer
            advance();
        }
        if (!g_exec) return;                 // 没命中的分支里不算数
        if (g_loopDepth == 0)
        {
            if (!isBreak || g_switchDepth == 0)
            {
                perr("%s outside loop\n", isBreak ? "break" : "continue");
                return;
            }
        }
        g_breakLabel = lbl;
        g_flow = isBreak ? FLOW_BREAK : FLOW_CONTINUE;
        return;
    }
    if (current.type == TOK_ELIF || current.type == TOK_ELSE)
    {
        perr("'elif' / 'else' without matching 'if'\n");
        advance();
        return;
    }

    // print(expr[, expr...])
    if (current.type == TOK_PRINT)
    {
        advance();
        if (current.type != TOK_LPAREN)
        {
            perr("print need ()\n");
            return;
        }
        advance();
        int errBefore = g_errorCount;      // 参数求值里有错，就别把这个 0 打出来了
        std::vector<Variant> vals;
        bool empty = (current.type == TOK_RPAREN);
        if (!empty)
        {
            vals.push_back(parseExpr());
            while (current.type == TOK_COMMA)
            {
                advance();
                vals.push_back(parseExpr());
            }
        }
        if (current.type != TOK_RPAREN) perr("print missing )\n");
        else advance();
        if (g_exec && !g_trial && g_errorCount == errBefore)
        {
            std::string line;
            for (size_t i = 0; i < vals.size(); i++)
            {
                if (i) line += " ";               // 多参数用空格隔开
                line += toStr(vals[i]);
            }
            outEmit(line + "\n");
        }
        return;
    }

    // throw expr：主动抛错，try 里能被 catch 接住（值原样带走）
    if (current.type == TOK_THROW)
    {
        advance();
        Variant v = parseExpr();
        if (!g_exec) return;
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

    // enum Color { RED, GREEN, BLUE = 10, NEXT }
    if (current.type == TOK_ENUM)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("need an enum name\n");
            return;
        }
        std::string en = current.strVal;
        advance();
        if (current.type != TOK_LBRACE)
        {
            perr("need '{' after enum %s\n", en.c_str());
            return;
        }
        advance();
        DictT ed;
        std::vector<Variant> enumVals;
        std::map<std::string, Variant> memVals;      // 成员名 → 值（给 .name()/.ordinal() 反查用）
        std::vector<std::string> memOrder;
        Variant nextVal((long long)0);
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            if (current.type == TOK_COMMA || current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            if (current.type == TOK_FUNC)
            {
                // enum 内写方法：func describe(Color c) -> str { ... }
                // 注册成 Color.describe，并挂进枚举字典 → Color.describe(Color.RED) 可调
                Lexer::Snap sf = lex.snapshot();
                Token tf = current;
                std::vector<size_t> savedRec2 = recSizes;
                markRecord();
                advance();
                std::string fname;
                bool okf = (current.type == TOK_IDENT);
                if (okf) fname = current.strVal;
                lex.restore(sf);
                current = tf;
                rollbackRecord();
                recSizes = savedRec2;
                if (!okf)
                {
                    perr("need a method name in enum %s\n", en.c_str());
                    advance();
                    continue;
                }
                parseFunc(en + ".");
                if (g_exec) ed[fname] = Variant::makeFunc(en + "." + fname);
                continue;
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a member name in enum %s\n", en.c_str());
                advance();
                continue;
            }
            std::string mn = current.strVal;
            advance();
            if (current.type == TOK_EQ)
            {
                advance();
                bool savedG = g_exec;
                g_exec = true;
                nextVal = parseExpr();     // 支持数字、字符串、负数和表达式
                g_exec = savedG;
            }
            ed[mn] = nextVal;
            memVals[mn] = nextVal;
            memOrder.push_back(mn);
            if (g_exec)
            {
                // namespace 里的枚举成员只进本命名空间，不往全局漏
                if (g_nsDict) (*g_nsDict)[mn] = nextVal;
                else declareLocal(mn, nextVal, true);   // 裸名也能直接用
            }
            enumVals.push_back(nextVal);
            // 没写 = 的成员按上一个成员 +1；字符串值不递增，沿用上一个
            if (nextVal.tag == Variant::TAG_INT) nextVal = Variant(toInt(nextVal) + 1LL);
        }
        if (current.type == TOK_RBRACE) advance();
        if (g_exec)
        {
            Variant edv = Variant::makeDict(ed);
            if (g_nsDict) (*g_nsDict)[en] = edv;      // geo.Color.RED
            else declareLocal(en, edv, true);         // Color.RED
        }
        // Color 从此可以当类型名：Color c = Color.RED（值要来自这个枚举）
        g_enumTypes.insert(en);
        {
            std::set<long long> nums;
            std::set<std::string> strs;
            for (size_t ei = 0; ei < enumVals.size(); ei++)
            {
                if (enumVals[ei].tag == Variant::TAG_INT || enumVals[ei].tag == Variant::TAG_BIG)
                    nums.insert(toInt(enumVals[ei]));
                else strs.insert(toStr(enumVals[ei]));
            }
            g_enumVals[en] = nums;
            g_enumStrVals[en] = strs;
            g_enumMembers[en] = memVals;
            g_enumOrder[en] = memOrder;
        }
        return;
    }

    // struct / class 定义
    if (current.type == TOK_STRUCT)
    {
        parseStruct(false);
        return;
    }
    if (current.type == TOK_CLASS)
    {
        parseStruct(true);
        return;
    }
    // abstract class X ... / interface I ...
    if (current.type == TOK_IDENT &&
        (current.strVal == "abstract" || current.strVal == "interface"))
    {
        std::string kw = current.strVal;
        Lexer::Snap sk = lex.snapshot();
        Token tk = current;
        markRecord();
        advance();
        bool isCls = (current.type == TOK_CLASS || current.type == TOK_STRUCT);
        bool isNamed = (current.type == TOK_IDENT || current.type == TOK_STR);
        lex.restore(sk);
        current = tk;
        rollbackRecord();
        if (kw == "abstract" && isCls)
        {
            advance();
            parseStructEx(true, true, false);
            return;
        }
        if (kw == "interface" && isNamed)
        {
            parseStructEx(true, true, true);
            return;
        }
    }

    // impl int { func twice() ... }：给已有类型挂方法，等价于 func (int self) twice() ...
    if (current.type == TOK_IDENT && current.strVal == "impl")
    {
        Lexer::Snap si = lex.snapshot();
        Token ti = current;
        markRecord();
        advance();
        bool isTypeNext = (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_STR ||
                           current.type == TOK_CHR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                           current.type == TOK_PTR || current.type == TOK_IDENT);
        lex.restore(si);
        current = ti;
        rollbackRecord();
        if (isTypeNext)
        {
            parseImplBlock();
            return;
        }
    }

    // const 常量声明：const int x = 3 / const x = 3
    if (current.type == TOK_CONST)
    {
        advance();
        TokenType ct = TOK_IDENT;
        if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
            current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
            current.type == TOK_PTR)
        {
            ct = current.type;
            advance();
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a name after const\n");
            return;
        }
        std::string cname = current.strVal;
        advance();
        if (current.type != TOK_EQ)
        {
            perr("need = after const name\n");
            return;
        }
        advance();
        Variant cval = parseExpr();
        if (g_exec)
        {
            if (g_nsDict) (*g_nsDict)[cname] = typedByDecl(ct, cval);   // namespace 里的常量住导出表
            else declareLocal(cname, typedByDecl(ct, cval), true);
        }
        return;
    }

    // 基本类型别名：Score s = 90 → 把 Score 这个 token 就地当成 int
    if (current.type == TOK_IDENT && !g_typeAlias.empty())
    {
        auto ita = g_typeAlias.find(current.strVal);
        if (ita != g_typeAlias.end() && ita->second.first != TOK_IDENT)
        {
            Lexer::Snap sa = lex.snapshot();
            Token ta0 = current;
            markRecord();
            advance();
            bool declAhead = (current.type == TOK_IDENT || current.type == TOK_QUESTION || current.type == TOK_LBRACK);
            lex.restore(sa);
            current = ta0;
            rollbackRecord();
            if (declAhead) current.type = ita->second.first;
        }
    }

    // 声明：int/float/str/chr/array/let/var name = expr
    TokenType declType = current.type;
    if (declType == TOK_FUNC || declType == TOK_LET || declType == TOK_VAR || declType == TOK_INT ||
        declType == TOK_FLOAT || declType == TOK_CHR || declType == TOK_STR ||
        declType == TOK_ARRAY || declType == TOK_DICT || declType == TOK_PTR || declType == TOK_VOID)
    {
        advance();
        // funcref cb = add / func(int) -> int cb = add：签名只是文档，跳过不校验
        if (declType == TOK_FUNC && current.type == TOK_LPAREN)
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
            }
        }
        skipTypeArgs();   // array<int> a = {} / dict<str, int> d = {}：泛型标注只是文档
        // int? x = null：可空标注 —— 只是说这个变量允许 null，不做强制转换
        bool nullableDecl = false;
        if (current.type == TOK_QUESTION) { nullableDecl = true; advance(); }
        // let [a, b] = {1, 2} / let {"k": v, w} = d：解构（支持嵌套、字典键名）
        if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
        {
            DestrPat pat;
            if (!parseDestrPat(pat)) return;
            if (current.type != TOK_EQ)
            {
                perr("need = after destructuring pattern\n");
                return;
            }
            advance();
            Variant dv = parseExpr();
            if (!g_exec) return;
            if (pat.kind == 1 && dv.tag != Variant::TAG_ARRAY)
            {
                perr("destructuring needs an array, got %s\n", toStr(dv).c_str());
                return;
            }
            if (pat.kind == 2 && dv.tag != Variant::TAG_DICT && dv.tag != Variant::TAG_OBJ &&
                dv.tag != Variant::TAG_ARRAY)
            {
                perr("dict destructuring needs a dict, got %s\n", toStr(dv).c_str());
                return;
            }
            bindDestrPat(pat, dv);
            return;
        }
        if (current.type != TOK_IDENT)
        {
            perr("need var name after type keyword\n");
            return;
        }
        // 一行声明多个变量，每个名字自带可选的初值：
        //   int c, d          两个都是默认值
        //   int a = 1, b = 2, c
        //   int c, d = 3, 4   右值比名字多时按顺序一一对应
        //   var x, y = pair() 右边只有一个数组 → 按位置解构
        std::vector<std::string> dnames;
        std::vector<Variant> dvals;
        std::vector<DestrPat> dpats;      // 名字位置也可以是嵌套模式：int a, {b, c} = xs
        std::vector<bool> dIsPat;
        auto convDecl = [&](Variant v) -> Variant
        {
            if (nullableDecl) return v;                               // int? x：允许原样存 null
            if (declType == TOK_CHR) v = makeChr(v);                  // chr 变量里存的永远是一个字符
            if (declType == TOK_STR) v = Variant(toStr(v));           // str 变量里存的永远是字符串
            if (declType == TOK_DICT && v.tag != Variant::TAG_DICT) v = Variant::makeDict(DictT{});
            if (declType == TOK_PTR && v.tag != Variant::TAG_PTR) v = Variant::makeNullPtr();
            if (declType == TOK_VOID) v = Variant::makeNull();
            return v;
        };
        for (;;)
        {
            // int a, int b = pair()：逗号后面可以再写一遍类型（每个名字自带注解）
            if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
                current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
                current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
                current.type == TOK_VOID)
            {
                advance();
                skipTypeArgs();
                if (current.type == TOK_QUESTION) advance();
            }
            // 名字位置：普通名字，或者嵌套解构模式 {b, c} / [b, c]
            DestrPat sp;
            bool isPat = false;
            if (current.type == TOK_LBRACE || current.type == TOK_LBRACK)
            {
                if (!parseDestrPat(sp)) return;
                isPat = true;
            }
            else if (current.type == TOK_IDENT)
            {
                sp.kind = 0;
                sp.name = current.strVal;
                advance();
            }
            else
            {
                perr("need var name after ','\n");
                return;
            }
            dnames.push_back(isPat ? std::string() : sp.name);
            dpats.push_back(sp);
            dIsPat.push_back(isPat);
            if (current.type == TOK_EQ)
            {
                advance();
                dvals.push_back(parseExpr());
                if (current.type != TOK_COMMA) break;
                Lexer::Snap s2 = lex.snapshot();
                Token t2 = current;
                markRecord();
                advance();   // ,
                bool nextIsName = (current.type == TOK_IDENT);
                rollbackRecord();
                lex.restore(s2);
                current = t2;
                if (nextIsName) { advance(); continue; }   // 逗号后面还是名字
                while (current.type == TOK_COMMA)          // 否则是同一批多值：a, b = 1, 2
                {
                    advance();
                    dvals.push_back(parseExpr());
                }
                break;
            }
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        if (!g_exec) return;
        // 名字 N 个、值 M 个：等量就一一对应；只有一个数组则解构；值少于名字的，剩下的给类型默认值
        if (dnames.size() > 1 && dvals.size() == 1 && dvals[0].tag == Variant::TAG_DICT)
        {
            // 字典不能按位置解构：int x, y = d 以前会静默把整个字典给 x、y 给 0
            perr("a dict cannot be destructured by position; write var {\"k\": v} = d "
                 "(or int a, b = {values})\n");
            return;
        }
        std::vector<Variant> dfl;
        if (dnames.size() > 1 && dvals.size() == 1 && dvals[0].tag == Variant::TAG_ARRAY)
        {
            ArrayT &da = arrOf(dvals[0]);
            if (da.size() < dnames.size())
            {
                perr("declaration needs %d values, got %d\n", (int)dnames.size(), (int)da.size());
                return;
            }
            for (size_t k = 0; k < dnames.size(); k++) dfl.push_back(convDecl(da[k]));
        }
        else if (dvals.size() > dnames.size())
        {
            perr("declaration has %d names but %d values\n", (int)dnames.size(), (int)dvals.size());
            return;
        }
        else
        {
            for (size_t k = 0; k < dnames.size(); k++)
            {
                if (k < dvals.size()) { dfl.push_back(convDecl(dvals[k])); continue; }
                Variant def(0LL);
                if (nullableDecl) def = Variant::makeNull();      // int? a／str? b 没写初值：null
                else if (declType == TOK_FLOAT) def = Variant(0.0);
                else if (declType == TOK_STR) def = Variant(std::string());
                else if (declType == TOK_CHR) def = Variant::makeChar("");
                else if (declType == TOK_DICT) def = Variant::makeDict(DictT{});
                else if (declType == TOK_PTR) def = Variant::makeNullPtr();
                else if (declType == TOK_VOID) def = Variant::makeNull();
                dfl.push_back(def);
            }
        }
        for (size_t k = 0; k < dnames.size(); k++)
        {
            if (k < dIsPat.size() && dIsPat[k]) { bindDestrPat(dpats[k], dfl[k]); continue; }
            if (g_nsDict) (*g_nsDict)[dnames[k]] = dfl[k];   // namespace 里的变量住导出表
            else declareLocal(dnames[k], dfl[k]);
        }
        return;
    }

    // 枚举变量声明：Color c = Color.RED（值必须来自这个枚举）
    if (current.type == TOK_IDENT && g_enumTypes.count(current.strVal))
    {
        std::string saveName = current.strVal;
        Lexer::Snap s2 = lex.snapshot();
        Token t2 = current;
        markRecord();
        advance();
        bool looksDecl = (current.type == TOK_IDENT);
        std::string nm;
        if (looksDecl)
        {
            nm = current.strVal;
            advance();
            looksDecl = (current.type == TOK_EQ);
        }
        if (looksDecl)
        {
            advance();
            Variant v = parseExpr();
            if (!g_exec) return;
            if (v.tag == Variant::TAG_NULL) { declareLocal(nm, v); return; }
            long long iv = 0;
            bool num = false;
            if (v.tag == Variant::TAG_INT) { iv = std::get<long long>(v.data); num = true; }
            else if (v.tag == Variant::TAG_BIG) { iv = toInt(v); num = true; }
            const std::set<long long> &vs = g_enumVals[saveName];
            bool inEnum = false;
            if (num) inEnum = (vs.count(iv) > 0);
            else inEnum = (g_enumStrVals[saveName].count(toStr(v)) > 0);
            if (!inEnum)
            {
                perr("%s is not a member of enum %s\n", toStr(v).c_str(), saveName.c_str());
                return;
            }
            declareLocal(nm, v);
            return;
        }
        lex.restore(s2);
        current = t2;
        rollbackRecord();
    }

    // 结构体变量声明：Point p = Point(1, 2) / geo.Vec v = geo.Vec(3)
    if (current.type == TOK_IDENT)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        std::string tn = scanClassPath();
        // type P = Point：类别名，声明 / 构造都按真名走
        if (!tn.empty() && !g_typeAlias.empty())
        {
            auto ita = g_typeAlias.find(tn);
            if (ita != g_typeAlias.end() && ita->second.first == TOK_IDENT && ita->second.second != tn)
                tn = ita->second.second;
        }
        if (tn.empty() && !g_exec)
        {
            // 录制期：方法体里用到的正是当前正在定义的类（Box<T> b = Box<T>(x)），
            // 此时模板还没进 structs，scanClassPath 认不出来，按“类型名 变量名 =”的形状兜住
            std::string guess = current.strVal;
            advance();
            if (current.type == TOK_LT)
            {
                std::vector<std::string> ta2;
                if (scanExplicitTypeArgs(ta2))
                {
                    std::string s = "<";
                    for (size_t i = 0; i < ta2.size(); i++) s += (i ? ", " : "") + ta2[i];
                    tn = guess + s + ">";
                }
            }
            else if (current.type == TOK_IDENT) tn = guess;
        }
        if (!tn.empty() && current.type == TOK_LT)
        {
            // Box<int> b / Pair<str, int> p：按实参造出一份具体类，类型名用全名
            std::vector<std::string> ta;
            if (scanExplicitTypeArgs(ta))
            {
                const StructDef *tpl = findStruct(tn);
                if (tpl && !tpl->typeParams.empty() && ta.size() == tpl->typeParams.size())
                    tn = instantiateStruct(*tpl, ta)->name;
                else
                {
                    std::string s = "<";
                    for (size_t i = 0; i < ta.size(); i++) s += (i ? ", " : "") + ta[i];
                    tn += s + ">";
                }
            }
        }
        // m.Point p = ...：声明用的名字还原成真类名，否则赋值检查会拿 "m.Point" 去比对象的 "Point"
        if (tn.find('.') != std::string::npos)
            if (const StructDef *sdn = findStruct(tn)) tn = sdn->name;
        if (!tn.empty() && current.type == TOK_QUESTION) advance();   // P? q = null：类变量也可空
        if (!tn.empty() && current.type == TOK_IDENT)
        {
            std::string nm = current.strVal;
            bool tnIsParam = isTypeParamName(tn);   // tn 是泛型参数（T v = ...）：真实类型要等实例化才知道
            advance();
            if (current.type == TOK_SEMI && tnIsParam)
            {
                // T v; —— 泛型参数上的变量可以先声明、后赋值（值先给 null）
                advance();
                if (g_exec) declareLocal(nm, Variant());
                return;
            }
            // Box? b：类变量也允许可空（写的值是 null 就照收）
            if (current.type == TOK_QUESTION) advance();
            if (current.type != TOK_EQ)
            {
                const StructDef *sdD = findStruct(tn);
                if (sdD)
                {
                    // P p（不写初值）：按字段初值造一个实例，跟 int n / str s 一样不用强制写 = P()
                    const MethodDef *initM = findMethod(tn, "init");
                    size_t needArgs = 0;
                    if (initM)
                        for (size_t k = 0; k < initM->params.size(); k++)
                            if (!(k < initM->hasDefault.size() && initM->hasDefault[k])) needArgs++;
                    if (needArgs > 0)
                    {
                        perr("%s has init with %d required argument(s), write %s %s = %s(...)\n",
                             tn.c_str(), (int)needArgs, tn.c_str(), nm.c_str(), tn.c_str());
                        return;
                    }
                    std::vector<std::string> fns2;
                    std::vector<TokenType> fts2;
                    std::vector<bool> fhd2, fnl2;
                    std::vector<Variant> fdf2;
                    collectFields(tn, fns2, fts2, fhd2, fdf2, fnl2);
                    ObjT o2;
                    o2.type = tn;
                    for (size_t k = 0; k < fns2.size(); k++)
                    {
                        if (fhd2[k])                  o2.fields[fns2[k]] = deepCopy(fdf2[k]);
                        else if (fts2[k] == TOK_ARRAY) o2.fields[fns2[k]] = Variant(ArrayT{});
                        else if (fnl2[k])             o2.fields[fns2[k]] = Variant::makeNull();
                        else                          o2.fields[fns2[k]] = convByDecl(fts2[k], Variant(0LL), fnl2[k]);
                    }
                    if (initM && g_exec)
                    {
                        Variant self2(o2);
                        bool found2 = false;
                        std::vector<Variant> noArgs2;
                        callMethodOn(tn, "init", &self2, noArgs2, found2, nullptr);
                        if (self2.tag == Variant::TAG_OBJ) o2 = objRef(self2);
                    }
                    if (g_exec) declareLocal(nm, Variant(o2));
                    return;
                }
                if (tnIsParam)
                {
                    // 泛型参数上的变量不写初值：先给 null
                    if (g_exec) declareLocal(nm, Variant());
                    return;
                }
                perr("need = after %s %s\n", tn.c_str(), nm.c_str());
                return;
            }
            advance();
            Variant v = parseExpr();
            if (v.tag == Variant::TAG_NULL)          // A o = null：先声明，后面再赋值
            {
                if (g_exec) declareLocal(nm, v);
                return;
            }
            if (tnIsParam)                           // 泛型参数的值类型随实例化而定，不做静态检查
            {
                if (g_exec) declareLocal(nm, v);
                return;
            }
            if (v.tag != Variant::TAG_OBJ)
            {
                if (g_exec) perr("%s expects a %s value\n", nm.c_str(), tn.c_str());
                return;
            }
            if (!isA(objRef(v).type, tn))   // 子类可以当父类用
            {
                if (g_exec) perr("%s is %s, not %s\n", nm.c_str(), objRef(v).type.c_str(), tn.c_str());
                return;
            }
            if (g_exec) declareLocal(nm, v);
            return;
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // *p = v / *p += v / *p++ ：通过指针赋值
    if (current.type == TOK_STAR)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        if (tryDerefAssign()) return;
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // 多重赋值：a, b = 1, 2 与括号形式 (a, b) = t / (a, b = 9) = t
    if (current.type == TOK_IDENT || current.type == TOK_LPAREN)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        if (tryMultiAssign()) return;
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // 赋值语句（含数组下标赋值），失败则回滚成表达式
    if (current.type == TOK_IDENT)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        if (tryAssign()) return;
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // 表达式语句
    g_voidCall = false;
    g_methodCall = false;
    int errBeforeExpr = g_errorCount;
    Variant ret = parseExpr();
    if (g_exec && g_blockValPtr) { *g_blockValPtr = ret; g_blockHasVal = true; }   // match 臂块体：记最后一条表达式语句的值
    if (g_exec && !g_trial && g_funcDepth == 0 && !g_voidCall && !g_methodCall &&
        g_errorCount == errBeforeExpr && !g_blockValPtr)   // match 臂块体里的表达式不当顶层回显
        std::cout << toStr(ret) << "\n";
}

void Parser::parseProgram()
{
    if (!lex.recording && g_funcDepth == 0) prescanFuncs();

    // 顶层也是一个 goto 目标块：整段源码流式解析，跳转只能靠词法位置（pos）。
    // 源码里没出现过 goto 就完全不做这次预扫，普通脚本一点开销都不多。
    GotoBlock topBlk;
    topBlk.id = ++g_gotoSeq;
    topBlk.replay = false;
    topBlk.funcDepth = g_funcDepth;
    topBlk.lex = &lex;
    bool hasGoto = (lex.src.find("goto") != std::string::npos);
    if (hasGoto && !lex.replayMode) scanSourceLabels(*this, topBlk.labels);
    unsigned long long topId = hasGoto ? topBlk.id : 0;
    if (hasGoto) g_gotoBlocks.push_back(topBlk);

    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
            current.type == TOK_DEDENT)
        {
            advance();
            continue;
        }
        if (hasGoto && g_flow == FLOW_GOTO && g_gotoTargetBlock == topId)
        {
            g_flow = FLOW_NORMAL;
            lex.setPos((int)g_gotoTargetPos);
            current = lex.nextToken();
            continue;
        }
        parseStmt();
    }
    if (hasGoto && !g_gotoBlocks.empty() && g_gotoBlocks.back().id == topId) g_gotoBlocks.pop_back();
}

// ---------- 函数当回调调用（.map / .filter 用）----------
bool isFuncName(const std::string &nm)
{
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) return true;
    if (!g_aliases.empty())
    {
        std::string al = resolveAliasName(nm);
        if (al != nm)
            for (size_t i = 0; i < funcs.size(); i++)
                if (funcs[i].name == al) return true;
    }
    return false;
}

// interp(tpl, vars)：模板里 {表达式} / ${表达式} 用 vars 当变量环境求值，{{ }} 输出花括号本身。
// 用在"调用点还不知道值"的场合，比如 term.barCustom 的 label 要引用 fulls/halfs。
Variant interpTemplate(const std::string &tpl, const DictT &vars)
{
    std::vector<Var> fr;
    for (auto it = vars.begin(); it != vars.end(); ++it)
        fr.push_back(makeVar(it->first, it->second));
    frames.push_back(std::move(fr));
    frameLevel.push_back(false);
    bool savedExec = g_exec;
    g_exec = true;

    std::string out;
    try
    {
        size_t i = 0;
        while (i < tpl.size())
        {
            char c = tpl[i];
            if (c == '{' && i + 1 < tpl.size() && tpl[i + 1] == '{') { out += '{'; i += 2; continue; }
            if (c == '}' && i + 1 < tpl.size() && tpl[i + 1] == '}') { out += '}'; i += 2; continue; }
            bool dollar = (c == '$' && i + 1 < tpl.size() && tpl[i + 1] == '{');
            if (c == '{' || dollar)
            {
                size_t st = dollar ? i + 2 : i + 1;
                int depth = 1;
                size_t j = st;
                char q = 0;
                for (; j < tpl.size(); j++)
                {
                    char d = tpl[j];
                    if (q) { if (d == q) q = 0; continue; }
                    if (d == '"' || d == '\'') { q = d; continue; }
                    if (d == '{') depth++;
                    else if (d == '}') { depth--; if (depth == 0) break; }
                }
                if (j >= tpl.size()) { out += c; i++; continue; }   // 没有闭合：原样留着
                std::string expr = tpl.substr(st, j - st);
                bool any = false;
                for (size_t k = 0; k < expr.size(); k++)
                    if (!isspace((unsigned char)expr[k])) { any = true; break; }
                Variant v(0LL);
                if (any)
                {
                    Lexer lx(expr);
                    Parser pp(lx);
                    v = pp.parseExpr();
                }
                out += toStr(v);
                i = j + 1;
                continue;
            }
            out += c;
            i++;
        }
    }
    catch (...)
    {
        g_exec = savedExec;
        frames.pop_back();
        frameLevel.pop_back();
        throw;
    }

    g_exec = savedExec;
    frames.pop_back();
    frameLevel.pop_back();
    return Variant(out);
}

Variant callFuncByName(const std::string &nm_, std::vector<Variant> &args, bool &found,
                       const std::vector<char> *given)
{
    std::string nm = nm_;
    found = false;
    // 同名可能有多条：预扫留下的占位（body 空）要排在真定义后面，
    // 优先取 body 非空的那条，否则退回第一个同名（内建占位就是这么被调用的）
    size_t fidx = funcs.size(), firstSame = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
    {
        if (funcs[i].name != nm) continue;
        if (firstSame == funcs.size()) firstSame = i;
        if (!funcs[i].body.empty()) { fidx = i; break; }
    }
    if (fidx == funcs.size()) fidx = firstSame;
    if (fidx == funcs.size() && !g_aliases.empty())
    {
        std::string al = resolveAliasName(nm);
        if (al != nm)
        {
            for (size_t i = 0; i < funcs.size(); i++)
                if (funcs[i].name == al) { fidx = i; nm = al; break; }
        }
    }
    if (fidx == funcs.size()) return Variant(0LL);
    found = true;

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        if (g_exec) perr("call too deep (%s)\n", nm.c_str());
        return Variant(0LL);
    }

    // 不拷贝整个 FuncDef（body 是 token 数组、每个 Token 带 string，拷一次就是几十次分配）
    // funcs 是 deque 且只在定义函数时就地替换（不 erase），元素地址稳定，所以拿引用是安全的
    const FuncDef &def = funcs[fidx];

    // 「只有一个 return 表达式」的函数：直接用实参算，不建帧、不逐 token 走
    // given 里有空位（命名实参没给全）时不能走快路径，否则默认值会被当成 null 实参
    bool anyMissing = false;
    if (given)
        for (size_t gi = 0; gi < given->size(); gi++)
            if (!(*given)[gi]) { anyMissing = true; break; }
    {
        Variant fast;
        if (!anyMissing && tryFastReturn(fidx, def, args, fast))
        {
            g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
            return fast;
        }
    }

    std::vector<Var> fr = buildFrame(def, args, given);
    frames.push_back(std::move(fr));
    frameLevel.push_back(false);   // 函数帧

    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, g_errLine});

    Lexer tmp("");
    Parser runner(tmp);
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    ProfTimer __pt(def.name);
    runWithDefers(runner, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();

    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;
    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    if (!def.retTypeName.empty() && findStruct(def.retTypeName))          // -> Point：原样返回对象
    {
        if (ret.tag != Variant::TAG_OBJ && g_exec)
            perr("%s should return a %s\n", nm.c_str(), def.retTypeName.c_str());
        g_voidCall = false;
        return ret;
    }
    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");

    g_voidCall = ((def.retType == TOK_IDENT && def.retTypeName.empty()) || def.retType == TOK_VOID);   // 没写返回类型 / 写的 void = 空函数
    return ret;
}

// ---------- 类的方法 ----------
// 对象按值传进来（*selfSlot），方法体里的 this 就是这个副本；
// 执行完把 this 写回 *selfSlot，所以 a.m() 能改到 a 的字段。
Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots,
                     const std::vector<char> *given)
{
    found = false;
    if (!selfSlot || selfSlot->tag != Variant::TAG_OBJ) return Variant(0LL);

    std::string owner;
    const MethodDef *mdp = findMethodOverload(cls, m, args, &owner);
    if (!mdp) return Variant(0LL);
    MethodDef md = *mdp;          // 拷一份，防止中途 structs 变长
    found = true;

    if (md.isPrivate && (g_curClass.empty() || !isA(g_curClass, owner)))
    {
        if (g_exec) perr("%s.%s is private\n", owner.c_str(), m.c_str());
        found = false;
        return Variant(0LL);
    }

    // 泛型方法：按这个调用点的实参推断 T，能推全就特化一份（方法体里 T 也能当类型名用）
    if (g_exec && !md.typeParams.empty())
    {
        TypeBind bnd;
        std::string gerr = inferGenericArgsMethod(md, args, bnd);
        if (!gerr.empty())
        {
            perr("%s.%s: %s\n", owner.c_str(), m.c_str(), gerr.c_str());
            found = false;
            return Variant(0LL);
        }
        std::string consErr = checkTypeCons(md.typeCons, bnd);
        if (!consErr.empty())
        {
            perr("%s.%s: %s\n", owner.c_str(), m.c_str(), consErr.c_str());
            found = false;
            return Variant(0LL);
        }
        bool allBound = true, usable = true;
        if (bnd.overflow) allBound = false;
        for (auto &tp : md.typeParams)
        {
            const std::string *bp = bnd.find(tp);
            if (!bp) { allBound = false; continue; }
            const std::string &t = *bp;
            if (t.empty() || t == "num" || t == "null" || t == "func" || t == "?") { usable = false; continue; }
            bool isClass = false;
            typeKwOf(t, isClass);
            if (isClass && !findStructRaw(t)) usable = false;
        }
        if (!allBound)
        {
            perr("%s.%s: cannot infer %s (no argument mentions it)\n", owner.c_str(), m.c_str(),
                 md.typeParams.front().c_str());
            found = false;
            return Variant(0LL);
        }
        if (usable) specializeMethod(md, bnd);
    }

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        if (g_exec) perr("call too deep (%s)\n", m.c_str());
        return Variant(0LL);
    }

    std::vector<Var> fr;
    fr.push_back(makeVar("this", *selfSlot));     // this 永远在参数前面
    for (size_t k = 0; k < md.params.size(); k++)
    {
        Variant av(0LL);
        bool hasArg = given ? (k < given->size() && (*given)[k]) : (k < args.size());
        if (hasArg) av = args[k];
        else if (k < md.hasDefault.size() && md.hasDefault[k])
        {
            if (k < md.defaultToks.size() && !md.defaultToks[k].empty())
            {
                frames.push_back(fr);
                frameLevel.push_back(false);
                bool okd = false;
                av = evalTokenExpr(md.defaultToks[k], okd);
                frames.pop_back();
                frameLevel.pop_back();
            }
            else av = md.defaults[k];
        }
        bool uniM = (k < md.paramTypeName.size() && md.paramTypeName[k].find('|') != std::string::npos);
        fr.push_back(makeVar(md.params[k].second,
                             uniM ? av : convByDecl(md.params[k].first, av,
                                        k < md.paramNullable.size() && md.paramNullable[k])));
    }

    // 含 yield 的方法：和顶层函数一样，调用时只造生成器，方法体等 next() 才跑（惰性）
    if (g_exec && md.hasYield)
    {
        auto gs = std::make_shared<GenState>();
        gs->fname = owner + "." + m;
        gs->callLine = g_errLine;
        gs->body = md.body;
        gs->defers = md.defers;
        gs->retVoid = (md.retType == TOK_VOID);
        gs->frame = fr;                 // this 在第一个
        gs->curClass = owner;
        gs->selfSlot = selfSlot;        // 每次 next 之后把 this 写回这个槽
        gs->modKey = findStructRaw(owner) ? findStructRaw(owner)->modKey : "";
        g_methodCall = true;
        return Variant(gs);
    }

    frames.push_back(fr);
    frameLevel.push_back(false);

    YieldScope __ys;   // 方法里的 yield 收集器
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    std::string savedClass = g_curClass;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    g_curClass = owner;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (md.retType == TOK_VOID);
    g_callStack.push_back({owner + "." + m, g_errLine});

    Lexer tmp("");
    Parser runner(tmp);
    g_modScope.push_back(nullptr);
    g_modCtx.push_back(findStructRaw(owner) ? findStructRaw(owner)->modKey : "");
    ProfTimer __pt(owner + "." + m);
    runWithDefers(runner, md.body, md.defers, md.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();

    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;
    g_curClass = savedClass;
    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 取回方法里改过的 this（可能整个被赋值成别的对象）
    Variant self = *selfSlot;
    for (size_t i = 0; i < frames.back().size(); i++)
        if (frames.back()[i].name == "this") { self = varValue(frames.back()[i]); break; }

    // 引用参数：把方法里改过的值写回调用方的变量（fr[0] 是 this，实参从 1 开始）
    if (argSlots)
    {
        for (size_t k = 0; k < md.byRef.size(); k++)
        {
            if (!md.byRef[k]) continue;
            if (k + 1 >= frames.back().size()) break;
            if (k < argSlots->size() && (*argSlots)[k])
                *(*argSlots)[k] = varValue(frames.back()[k + 1]);
            else if (g_exec)
                perr("argument %d of %s must be a variable (declared as type &name)\n",
                     (int)k + 1, m.c_str());
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    *selfSlot = self;

    if (!md.retTypeName.empty() && findStruct(md.retTypeName))           // -> Counter：原样返回对象
    {
        if (ret.tag != Variant::TAG_OBJ && g_exec)
            perr("%s should return a %s\n", m.c_str(), md.retTypeName.c_str());
        g_voidCall = false;
        return yieldResult(ret, __ys.buf);
    }
    if (md.retType == TOK_VOID)
    {
        // 显式 -> void：把对象还回去，方便 a.m().n() 这么连着写
        g_voidCall = true;
        return yieldResult(self, __ys.buf);
    }
    ret = convByDecl(md.retType, ret, md.retNullable, md.retTypeName == "bool");
    if (md.hasRetFuncSig) checkRetFuncSig(ret, md.retFuncParams, md.name);   // -> func(int) -> bool

    // 没写返回类型：动态返回 body 里 return 的值（语句级不回显）
    g_voidCall = (md.retType == TOK_IDENT && md.retTypeName.empty());
    return yieldResult(ret, __ys.buf);
}

// 内置基类：Error。
// 用一段源码自己注册进去，而不是手工拼 StructDef，这样继承、super.init、e.message
// 全都走普通类的同一条路径，行为和用户自己写的类完全一致。
static void bootstrapBuiltinClasses()
{
    static bool done = false;
    if (done) return;
    done = true;
    if (findStruct("Error")) return;

    static const char *src =
        "class Error {\n"
        "    str message\n"
        "    init func(str m) { message = m }\n"
        "    func toString() -> str { return message }\n"
        "}\n";

    bool savedExec = g_exec;
    int savedErrs = g_errorCount;
    size_t savedFrames = frames.size();
    g_exec = true;
    try
    {
        Lexer lx(src);
        Parser p(lx);
        p.parseProgram();
    }
    catch (...)
    {
        // 内置类注册失败不该拖垮用户脚本，静默跳过
    }
    while (frames.size() > savedFrames) frames.pop_back();
    g_errorCount = savedErrs;
    g_exec = savedExec;
}

// ---------- 类的 static 方法 ----------
// Counter.make(3)：不建对象，本类的 static 字段以裸名临时进帧，执行完写回
Variant callStaticMethod(const std::string &cls, const std::string &m,
                         std::vector<Variant> &args, bool &found,
                         const std::vector<Variant *> *argSlots,
                         const std::vector<char> *given)
{
    found = false;
    std::string owner;
    const MethodDef *mdp = nullptr;
    std::vector<const StructDef *> schain = baseChainOf(cls);
    for (size_t ci = 0; ci < schain.size() && !mdp; ci++)      // 沿继承链往上找
    {
        const StructDef *s = schain[ci];
        for (auto &mm : s->methods)
            if (mm.name == m && mm.isStatic) { mdp = &mm; owner = s->name; break; }
    }
    if (!mdp) return Variant(0LL);
    MethodDef md = *mdp;              // 拷一份，防止中途变长
    found = true;

    if (md.isPrivate && (g_curClass.empty() || !isA(g_curClass, owner)))
    {
        if (g_exec) perr("%s.%s is private\n", owner.c_str(), m.c_str());
        found = false;
        return Variant(0LL);
    }
    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        if (g_exec) perr("call too deep (%s)\n", m.c_str());
        return Variant(0LL);
    }

    std::vector<Var> fr;
    std::vector<std::string> staticKeys;
    std::vector<Variant> staticOrig;      // 注入时的原值：裸名没被改就不写回
    const StructDef *os = findStruct(owner);
    if (os)
    {
        for (size_t i = 0; i < os->fields.size(); i++)
        {
            if (i >= os->fieldStatic.size() || !os->fieldStatic[i]) continue;
            std::string key = owner + "." + os->fields[i].first;
            auto it = g_statics.find(key);
            Variant v = (it != g_statics.end()) ? it->second : Variant(0LL);
            fr.push_back(makeVar(os->fields[i].first, v));
            staticKeys.push_back(key);
            staticOrig.push_back(v);
        }
    }
    for (size_t k = 0; k < md.params.size(); k++)
    {
        Variant av(0LL);
        bool hasArg = given ? (k < given->size() && (*given)[k]) : (k < args.size());
        if (hasArg) av = args[k];
        else if (k < md.hasDefault.size() && md.hasDefault[k])
        {
            if (k < md.defaultToks.size() && !md.defaultToks[k].empty())
            {
                frames.push_back(fr);
                frameLevel.push_back(false);
                bool okd = false;
                av = evalTokenExpr(md.defaultToks[k], okd);
                frames.pop_back();
                frameLevel.pop_back();
            }
            else av = md.defaults[k];
        }
        bool uniM2 = (k < md.paramTypeName.size() && md.paramTypeName[k].find('|') != std::string::npos);
        fr.push_back(makeVar(md.params[k].second,
                             uniM2 ? av : convByDecl(md.params[k].first, av,
                                        k < md.paramNullable.size() && md.paramNullable[k])));
    }
    size_t paramBase = fr.size() - md.params.size();   // 前面可能有注入的 static 字段
    frames.push_back(fr);
    frameLevel.push_back(false);

    YieldScope __ys;   // static 方法里的 yield 收集器
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    std::string savedClass = g_curClass;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    g_curClass = owner;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (md.retType == TOK_VOID);
    g_callStack.push_back({owner + "::" + m, g_errLine});

    Lexer tmp("");
    Parser runner(tmp);
    g_modScope.push_back(nullptr);
    g_modCtx.push_back(findStructRaw(owner) ? findStructRaw(owner)->modKey : "");
    ProfTimer __pt(owner + "::" + m);
    runWithDefers(runner, md.body, md.defers, md.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();

    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;
    g_curClass = savedClass;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 方法里用裸名改过的 static 字段写回（没改过的别覆盖 Counter.made 这类写法）
    for (size_t i = 0; i < staticKeys.size() && i < frames.back().size(); i++)
    {
        const Variant &now = varValue(frames.back()[i]);
        if (!eqVariant(now, staticOrig[i])) g_statics[staticKeys[i]] = now;
    }

    // 引用参数：把方法里改过的值写回调用方的变量
    if (argSlots)
    {
        for (size_t k = 0; k < md.byRef.size(); k++)
        {
            if (!md.byRef[k]) continue;
            size_t idx = paramBase + k;
            if (idx >= frames.back().size()) break;
            if (k < argSlots->size() && (*argSlots)[k])
                *(*argSlots)[k] = varValue(frames.back()[idx]);
            else if (g_exec)
                perr("argument %d of %s.%s must be a variable (declared as type &name)\n",
                     (int)k + 1, owner.c_str(), m.c_str());
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    if (!md.retTypeName.empty())
    {
        g_voidCall = false;
        return yieldResult(ret, __ys.buf);
    }
    ret = convByDecl(md.retType, ret, md.retNullable, md.retTypeName == "bool");
    if (md.hasRetFuncSig) checkRetFuncSig(ret, md.retFuncParams, md.name);   // -> func(int) -> bool
    g_voidCall = ((md.retType == TOK_IDENT && md.retTypeName.empty()) || md.retType == TOK_VOID);
    return yieldResult(ret, __ys.buf);
}

// ---------- 数组方法 ----------
// 判断一个比较器是 bool 谓词（真 = x 在前）还是三路（负 = x 在前）：
// 拿一对不相等的元素正反各调一次，bool 谓词只会回 0/1 而且两个方向必然相反；
// 出现负数或大于 1 的返回值，就说明作者写的是 C 风格的三路比较。
static bool cmpIsThreeWay(const std::string &fname, const ArrayT &arr)
{
    for (size_t i = 0; i + 1 < arr.size(); i++)
    {
        if (eqVariant(arr[i], arr[i + 1])) continue;
        std::vector<Variant> p1{arr[i], arr[i + 1]};
        std::vector<Variant> p2{arr[i + 1], arr[i]};
        bool f1 = false, f2 = false;
        Variant r1 = callFuncByName(fname, p1, f1);
        Variant r2 = callFuncByName(fname, p2, f2);
        if (!f1 || !f2) return false;
        long long v1 = toInt(r1), v2 = toInt(r2);
        return (v1 < 0 || v1 > 1 || v2 < 0 || v2 > 1);
    }
    return false;
}

// 枚举值上的方法：Color.RED.name() / .ordinal() / .value()
// 值语义不带类型信息，只能按「值 == 某个枚举成员的值」反查；多个枚举撞值时取先声明的那支。
Variant applyEnumValMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = false;
    if (m != "name" && m != "ordinal" && m != "value") return Variant(0LL);
    if (!args.empty())
    {
        perr(".%s takes no arguments\n", m.c_str());
        ok = true;
        return Variant(0LL);
    }

    std::string mn;
    int ord = -1, enOrd = -1;
    for (auto &kv : g_enumMembers)
    {
        std::vector<std::string> &order = g_enumOrder[kv.first];
        enOrd = -1;
        for (size_t i = 0; i < order.size(); i++)
        {
            auto it = kv.second.find(order[i]);
            if (it == kv.second.end()) continue;
            const Variant &v = it->second;
            bool same = false;
            if (v.tag == Variant::TAG_INT || v.tag == Variant::TAG_BIG)
                same = (slot->tag == Variant::TAG_INT || slot->tag == Variant::TAG_BIG) && toInt(v) == toInt(*slot);
            else if (v.tag == Variant::TAG_STR)
                same = (slot->tag == Variant::TAG_STR) && toStr(v) == toStr(*slot);
            if (same) { mn = order[i]; ord = (int)i; enOrd = 1; break; }
        }
        if (enOrd > 0) break;
    }
    if (mn.empty()) return Variant(0LL);   // 不是枚举值：交回原方法表报错

    ok = true;
    if (m == "name") return Variant(mn);
    if (m == "ordinal") return Variant((long long)ord);
    return *slot;                          // value()
}

// slot 指向真正的数组（变量本身或某个元素），所以 push/pop 这些能改到原数组
Variant applyArrayMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    if (slot->tag != Variant::TAG_ARRAY)
    {
        if (g_exec) perr(".%s needs an array, but got %s\n", m.c_str(), toStr(*slot).c_str());
        ok = false;
        return Variant(0LL);
    }
    ArrayT &a = arrOf(*slot);
    long long n = (long long)a.size();

    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    // 元组不可变：改自身的方法一律拒绝，返回新值的（slice/sorted/map/filter…）照常可用
    if (slot->isTuple)
    {
        static const char *kMut[] = {"push", "append", "pop", "insert", "remove", "clear",
                                     "reverse", "sort", "rsort", "fill", "shuffle",
                                     "removeIf", "splice"};
        for (const char *w : kMut)
            if (m == w) return bad("cannot modify a tuple (tuples are immutable; build an array instead)");
    }

    if (m == "push" || m == "append")
    {
        if (args.empty()) return bad("needs (value)");
        a.push_back(args[0]);
        return Variant((long long)a.size());
    }
    if (m == "pop")
    {
        if (a.empty()) return Variant::makeNull();   // 空数组弹空：给 null，不报错
        Variant v = a.back();
        a.pop_back();
        return v;
    }
    if (m == "insert")
    {
        if (args.size() < 2) return bad("needs (index, value)");
        long long i = toInt(args[0]);
        if (i < 0) i = 0;
        if (i > n) i = n;
        a.insert(a.begin() + i, args[1]);
        return Variant((long long)a.size());
    }
    if (m == "remove")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = toInt(args[0]);
        if (i < 0 || i >= n) return bad("index out of range");
        Variant v = a[i];
        a.erase(a.begin() + i);
        return v;
    }
    if (m == "clear")
    {
        a.clear();
        return Variant(0LL);
    }
    if (m == "reverse")
    {
        std::reverse(a.begin(), a.end());
        return Variant(*slot);          // 返回自身，方便链式 a.reverse().join(",")
    }
    if (m == "sort" || m == "rsort")
    {
        bool desc = (m == "rsort");
        if (!args.empty() && args[0].tag == Variant::TAG_FUNC)
        {
            std::string fname = std::get<std::string>(args[0].data);
            if (!isFuncName(fname)) return bad("needs the name of a func");
            bool three = cmpIsThreeWay(fname, a);
            std::stable_sort(a.begin(), a.end(), [&](const Variant &x, const Variant &y) {
                std::vector<Variant> ca{x, y};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) return false;
                if (three) return toInt(r) < 0;   // 三路：负 = x 在前
                return isTruthy(r);               // bool 谓词：真 = x 在前
            });
            return Variant(*slot);
        }
        std::stable_sort(a.begin(), a.end(), [desc](const Variant &x, const Variant &y) {
            return desc ? variantLess(y, x) : variantLess(x, y);
        });
        return Variant(*slot);          // 返回自身，方便链式 a.sort().join(",")
    }
    // 不动的版本，方便链式：a.sorted().join(",")
    if (m == "sorted" || m == "rsorted")
    {
        bool desc = (m == "rsorted");
        ArrayT out = a;
        if (!args.empty() && args[0].tag == Variant::TAG_FUNC)
        {
            std::string fname = std::get<std::string>(args[0].data);
            if (!isFuncName(fname)) return bad("needs the name of a func");
            bool three = cmpIsThreeWay(fname, out);
            std::stable_sort(out.begin(), out.end(), [&](const Variant &x, const Variant &y) {
                std::vector<Variant> ca{x, y};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) return false;
                if (three) return toInt(r) < 0;   // 三路：负 = x 在前
                return isTruthy(r);               // bool 谓词：真 = x 在前
            });
            return Variant(out);
        }
        std::stable_sort(out.begin(), out.end(), [desc](const Variant &x, const Variant &y) {
            return desc ? variantLess(y, x) : variantLess(x, y);
        });
        return Variant(out);
    }
    if (m == "reversed")
    {
        ArrayT out = a;
        std::reverse(out.begin(), out.end());
        return Variant(out);
    }
    if (m == "len" || m == "size") return Variant(n);
    if (m == "first")
    {
        if (a.empty()) return Variant::makeNull();
        return a.front();
    }
    if (m == "last")
    {
        if (a.empty()) return Variant::makeNull();
        return a.back();
    }
    if (m == "clone")
    {
        ArrayT out = a;   // 浅拷贝：元素是值，改 out 不影响 a
        return Variant(out);
    }
    if (m == "unique")
    {
        ArrayT out;
        for (long long i = 0; i < n; i++)
        {
            bool dup = false;
            for (size_t k = 0; k < out.size(); k++)
                if (eqVariant(out[k], a[i])) { dup = true; break; }
            if (!dup) out.push_back(a[i]);
        }
        return Variant(out);
    }
    if (m == "avg")
    {
        if (n == 0) return Variant(0.0);
        double s = 0;
        for (long long i = 0; i < n; i++) s += toDouble(a[i]);
        return Variant(s / (double)n);
    }
    if (m == "flat" || m == "flatten")
    {
        long long depth = (args.empty()) ? 1 : toInt(args[0]);
        ArrayT out;
        std::function<void(const ArrayT &, long long)> go = [&](const ArrayT &src, long long d) {
            for (auto &x : src)
            {
                if (d > 0 && x.tag == Variant::TAG_ARRAY)
                    go(arrOf(x), d - 1);
                else
                    out.push_back(x);
            }
        };
        go(a, depth);
        return Variant(out);
    }
    if (m == "flatMap")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        ArrayT out;
        for (long long i = 0; i < n; i++)
        {
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant r = callFuncByName(fname, ca, found);
            if (!found) break;
            if (r.tag == Variant::TAG_ARRAY)
            {
                const ArrayT &part = arrOf(r);
                for (auto &x : part) out.push_back(x);
            }
            else out.push_back(r);
        }
        return Variant(out);
    }
    if (m == "chunk")
    {
        if (args.empty()) return bad("needs (size)");
        long long k = toInt(args[0]);
        if (k <= 0) return bad("chunk size must be > 0");
        ArrayT out;
        for (long long i = 0; i < n; i += k)
        {
            ArrayT part;
            for (long long j = i; j < i + k && j < n; j++) part.push_back(a[j]);
            out.push_back(Variant(part));
        }
        return Variant(out);
    }
    if (m == "zip")
    {
        if (args.empty()) return bad("needs (array)");
        if (args[0].tag != Variant::TAG_ARRAY) return bad("needs (array)");
        const ArrayT &b = arrOf(args[0]);
        ArrayT out;
        long long k = std::min(n, (long long)b.size());
        for (long long i = 0; i < k; i++)
        {
            ArrayT pair{a[i], b[i]};
            out.push_back(Variant(pair));
        }
        return Variant(out);
    }
    if (m == "fill")
    {
        if (args.empty()) return bad("needs (value [, start, end])");
        long long s0 = (args.size() >= 2) ? toInt(args[1]) : 0;
        long long e0 = (args.size() >= 3) ? toInt(args[2]) : n;
        if (s0 < 0) s0 += n;
        if (e0 < 0) e0 += n;
        s0 = std::max(0LL, std::min(s0, n));
        e0 = std::max(0LL, std::min(e0, n));
        for (long long i = s0; i < e0; i++) a[i] = args[0];
        return Variant(*slot);
    }
    if (m == "shuffle")
    {
        static bool seeded = false;
        if (!seeded) { std::srand((unsigned)std::time(nullptr)); seeded = true; }
        for (long long i = n - 1; i > 0; i--)
        {
            long long j = (long long)(std::rand() % (i + 1));
            std::swap(a[i], a[j]);
        }
        return Variant(*slot);
    }
    if (m == "maxBy" || m == "minBy")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        if (a.empty()) return Variant::makeNull();
        bool wantMax = (m == "maxBy");
        Variant best = a[0], bestKey;
        bool haveKey = false;
        for (long long i = 0; i < n; i++)
        {
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant key = callFuncByName(fname, ca, found);
            if (!found) break;
            if (!haveKey || (wantMax ? variantLess(bestKey, key) : variantLess(key, bestKey)))
            {
                bestKey = key;
                best = a[i];
                haveKey = true;
            }
        }
        return best;
    }
    if (m == "removeIf")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        ArrayT keep;
        long long removed = 0;
        for (long long i = 0; i < n; i++)
        {
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant r = callFuncByName(fname, ca, found);
            if (!found) break;
            if (isTruthy(r)) removed++;
            else keep.push_back(a[i]);
        }
        a = keep;
        return Variant(removed);
    }
    if (m == "splice")
    {
        // splice(start, count [,...])：删掉一段并返回被删的元素，多余的实参插到原位置
        if (args.size() < 2) return bad("needs (start, count)");
        long long s0 = toInt(args[0]);
        long long cnt = toInt(args[1]);
        if (s0 < 0) s0 += n;
        s0 = std::max(0LL, std::min(s0, n));
        if (cnt < 0) cnt = 0;
        cnt = std::min(cnt, n - s0);
        ArrayT removed;
        for (long long i = 0; i < cnt; i++) removed.push_back(a[s0 + i]);
        a.erase(a.begin() + s0, a.begin() + s0 + cnt);
        for (size_t k = 2; k < args.size(); k++)
            a.insert(a.begin() + s0 + (long long)(k - 2), args[k]);
        return Variant(removed);
    }
    // find / findIndex：参数是回调就按谓词找，是普通值就当等值查找
    if (m == "find" || m == "findIndex")
    {
        if (args.empty()) return bad("needs (value or func)");
        bool byFunc = (args[0].tag == Variant::TAG_FUNC);
        std::string fname;
        if (byFunc) fname = std::get<std::string>(args[0].data);
        for (long long i = 0; i < n; i++)
        {
            bool hit = false;
            if (byFunc)
            {
                std::vector<Variant> ca{a[i], Variant(i)};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                hit = isTruthy(r);
            }
            else hit = eqVariant(a[i], args[0]);
            if (hit) return (m == "find") ? a[i] : Variant(i);
        }
        return (m == "find") ? Variant::makeNull() : Variant(-1LL);
    }
    if (m == "findLast" || m == "findLastIndex")
    {
        if (args.empty()) return bad("needs (value or func)");
        bool byFunc = (args[0].tag == Variant::TAG_FUNC);
        std::string fname;
        if (byFunc) fname = std::get<std::string>(args[0].data);
        for (long long i = (long long)a.size() - 1; i >= 0; i--)
        {
            bool hit = false;
            if (byFunc)
            {
                std::vector<Variant> ca{a[i], Variant(i)};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                hit = isTruthy(r);
            }
            else hit = eqVariant(a[i], args[0]);
            if (hit) return (m == "findLast") ? a[i] : Variant(i);
        }
        return (m == "findLast") ? Variant::makeNull() : Variant(-1LL);
    }
    if (m == "groupBy")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        DictT out;
        for (long long i = 0; i < n; i++)
        {
            if (i >= (long long)a.size()) break;
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant k = callFuncByName(fname, ca, found);
            if (!found) break;
            std::string key = toStr(k);
            auto it = out.find(key);
            if (it == out.end()) out[key] = Variant(ArrayT{a[i]});
            else arrOf(it->second).push_back(a[i]);
        }
        return Variant::makeDict(out);
    }
    if (m == "every" || m == "some")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        bool wantAll = (m == "every");
        for (long long i = 0; i < n; i++)
        {
            if (i >= (long long)a.size()) break;
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant r = callFuncByName(fname, ca, found);
            if (!found) break;
            bool t = isTruthy(r);
            if (wantAll && !t) return Variant(0LL);
            if (!wantAll && t) return Variant(1LL);
        }
        return Variant::makeBool(wantAll);
    }
    if (m == "contains" || m == "has")
    {
        if (args.empty()) return bad("needs (value)");
        for (long long i = 0; i < n; i++)
            if (eqVariant(a[i], args[0])) return Variant::makeBool(true);
        return Variant::makeBool(false);
    }
    if (m == "index" || m == "indexOf" || m == "indexof")
    {
        if (args.empty()) return bad("needs (value)");
        for (long long i = 0; i < n; i++)
            if (eqVariant(a[i], args[0])) return Variant(i);
        return Variant(-1LL);
    }
    if (m == "count")
    {
        if (args.empty()) return Variant(n);          // count() 就是 len()
        long long c = 0;
        for (long long i = 0; i < n; i++)
            if (eqVariant(a[i], args[0])) c++;
        return Variant(c);
    }
    if (m == "slice")
    {
        if (args.empty()) return bad("needs (start [, end])");
        long long s0 = toInt(args[0]);
        long long e0 = (args.size() >= 2) ? toInt(args[1]) : n;
        if (s0 < 0) s0 += n;
        if (e0 < 0) e0 += n;
        s0 = std::max(0LL, std::min(s0, n));
        e0 = std::max(0LL, std::min(e0, n));
        ArrayT out;
        for (long long i = s0; i < e0; i++) out.push_back(a[i]);
        return Variant(out);
    }
    if (m == "concat")
    {
        if (args.empty()) return bad("needs (array or value)");
        ArrayT out = a;   // 拷一份，不改自己
        if (args[0].tag == Variant::TAG_ARRAY)
        {
            const ArrayT &b = arrOf(args[0]);
            for (size_t i = 0; i < b.size(); i++) out.push_back(b[i]);
        }
        else out.push_back(args[0]);
        return Variant(out);
    }
    if (m == "join")
    {
        std::string sep = args.empty() ? std::string("") : toStr(args[0]);
        std::string out;
        for (long long i = 0; i < n; i++)
        {
            if (i) out += sep;
            out += toStr(a[i]);
        }
        return Variant(out);
    }
    if (m == "sum")
    {
        bool anyF = false;
        for (long long i = 0; i < n; i++)
            if (a[i].tag == Variant::TAG_FLOAT) anyF = true;
        if (anyF)
        {
            double s = 0;
            for (long long i = 0; i < n; i++) s += toDouble(a[i]);
            return Variant(s);
        }
        long long s = 0;
        for (long long i = 0; i < n; i++) s += toInt(a[i]);
        return Variant(s);
    }
    if (m == "min" || m == "max")
    {
        if (a.empty()) return Variant::makeNull();   // 空数组给 null（和 first/last 一致）
        bool wantMax = (m == "max");
        Variant best = a[0];
        for (long long i = 1; i < n; i++)
        {
            bool better = wantMax ? variantLess(best, a[i]) : variantLess(a[i], best);
            if (better) best = a[i];
        }
        return best;
    }
    if (m == "map" || m == "filter" || m == "each" || m == "reduce")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");

        if (m == "map")
        {
            ArrayT out;
            for (long long i = 0; i < n; i++)
            {
                if (i >= (long long)a.size()) break;
                Variant elem = a[i];
                std::vector<Variant> ca{elem, Variant(i)};
                bool found = false;
                out.push_back(callFuncByName(fname, ca, found));
                if (!found) break;
            }
            return Variant(out);
        }
        if (m == "filter")
        {
            ArrayT out;
            for (long long i = 0; i < n; i++)
            {
                if (i >= (long long)a.size()) break;
                Variant elem = a[i];
                std::vector<Variant> ca{elem, Variant(i)};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                if (isTruthy(r)) out.push_back(elem);
            }
            return Variant(out);
        }
        if (m == "each")
        {
            for (long long i = 0; i < n; i++)
            {
                if (i >= (long long)a.size()) break;
                Variant elem = a[i];
                std::vector<Variant> ca{elem, Variant(i)};
                bool found = false;
                callFuncByName(fname, ca, found);
                if (!found || g_flow != FLOW_NORMAL) break;
            }
            return Variant(0LL);
        }
        // reduce
        Variant acc = (args.size() >= 2) ? args[1] : Variant(0LL);
        for (long long i = 0; i < n; i++)
        {
            if (i >= (long long)a.size()) break;
            Variant elem = a[i];
            std::vector<Variant> ca{acc, elem, Variant(i)};
            bool found = false;
            acc = callFuncByName(fname, ca, found);
            if (!found) break;
        }
        return acc;
    }

    if (g_exec)
    {
        Variant eo;
        if (callExtFn("array", m, slot, args, eo)) { ok = true; return eo; }   // 用户挂的扩展方法
    }
    if (g_exec) perr("unknown method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}

// ---------- 字符串方法：s.upper() / s.trim() / s.split(",") ... ----------
// 会改自身的：upper / lower / trim（顺便把新值返回，赋值和直接调用都能用）
Variant applyStrMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    std::string s = toStr(*slot);
    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    if (m == "upper" || m == "lower" || m == "toUpper" || m == "toLower")
    {
        bool up = (m == "upper" || m == "toUpper");
        for (auto &c : s)
            if ((unsigned char)c < 128) c = (char)(up ? toupper((unsigned char)c) : tolower((unsigned char)c));
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "trim" || m == "strip")
    {
        int b = 0, e = (int)s.size();
        while (b < e && isspace((unsigned char)s[b])) b++;
        while (e > b && isspace((unsigned char)s[e - 1])) e--;
        s = s.substr(b, e - b);
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "ltrim" || m == "trimLeft")
    {
        int b = 0;
        while (b < (int)s.size() && isspace((unsigned char)s[b])) b++;
        s = s.substr(b);
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "rtrim" || m == "trimRight")
    {
        int e = (int)s.size();
        while (e > 0 && isspace((unsigned char)s[e - 1])) e--;
        s = s.substr(0, e);
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "reverse")
    {
        std::string out;
        int total = utf8Len(s);
        for (int i = total - 1; i >= 0; i--) out += toCharString(utf8AtVariant(s, i));
        *slot = Variant(out);
        return Variant(out);
    }
    if (m == "padLeft" || m == "padRight" || m == "padStart" || m == "padEnd")
    {
        if (args.empty()) return bad("needs (width [, fill])");
        long long width = toInt(args[0]);
        std::string fill = (args.size() >= 2) ? toStr(args[1]) : std::string(" ");
        if (fill.empty()) fill = " ";
        long long cur = utf8Len(s);
        if (width <= cur) return Variant(s);
        std::string pad;
        while ((long long)utf8Len(pad) < width - cur) pad += fill;
        pad = utf8Substr(pad, 0, width - cur);
        bool left = (m == "padLeft" || m == "padStart");
        return Variant(left ? pad + s : s + pad);
    }
    if (m == "capitalize")
    {
        if (s.empty()) return Variant(s);
        std::string out = s;
        if ((unsigned char)out[0] < 128) out[0] = (char)toupper((unsigned char)out[0]);
        for (size_t i = 1; i < out.size(); i++)
            if ((unsigned char)out[i] < 128) out[i] = (char)tolower((unsigned char)out[i]);
        return Variant(out);
    }
    if (m == "title")
    {
        std::string out = s;
        bool start = true;
        for (size_t i = 0; i < out.size(); i++)
        {
            unsigned char c = (unsigned char)out[i];
            if (c >= 128) { start = false; continue; }
            if (isspace(c)) { start = true; continue; }
            out[i] = (char)(start ? toupper(c) : tolower(c));
            start = false;
        }
        return Variant(out);
    }
    if (m == "charAt" || m == "char")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = toInt(args[0]);
        if (i < 0) i += utf8Len(s);
        if (i < 0 || i >= (long long)utf8Len(s)) return Variant(std::string(""));
        return utf8AtVariant(s, i);
    }
    if (m == "lines" || m == "splitLines")
    {
        ArrayT out;
        std::string cur;
        for (size_t i = 0; i < s.size(); i++)
        {
            if (s[i] == '\n')
            {
                if (!cur.empty() && cur.back() == '\r') cur.pop_back();
                out.push_back(Variant(cur));
                cur.clear();
            }
            else cur += s[i];
        }
        if (!cur.empty())
        {
            if (cur.back() == '\r') cur.pop_back();
            out.push_back(Variant(cur));
        }
        return Variant(out);
    }
    if (m == "substring")
    {
        if (args.empty()) return bad("needs (start [, end])");
        long long st = toInt(args[0]);
        long long en = (args.size() >= 2) ? toInt(args[1]) : utf8Len(s);
        if (st < 0) st += utf8Len(s);
        if (en < 0) en += utf8Len(s);
        if (st < 0) st = 0;
        if (en > (long long)utf8Len(s)) en = utf8Len(s);
        if (en <= st) return Variant(std::string(""));
        return Variant(utf8Substr(s, st, en - st));
    }
    if (m == "byteLen")
    {
        return Variant((long long)s.size());
    }
    if (m == "len" || m == "size") return Variant((long long)utf8Len(s));
    // count()：长度；count(子串)：不重叠出现次数
    if (m == "count")
    {
        if (args.empty()) return Variant((long long)utf8Len(s));
        std::string sub = toStr(args[0]);
        if (sub.empty()) return Variant(0LL);
        long long c = 0;
        size_t p = 0;
        while ((p = s.find(sub, p)) != std::string::npos) { c++; p += sub.size(); }
        return Variant(c);
    }
    // 字符串转数字：解析到第一个非数字为止，读不到数字给 0
    if (m == "toInt")
    {
        size_t b = 0;
        while (b < s.size() && isspace((unsigned char)s[b])) b++;
        bool neg = false;
        if (b < s.size() && (s[b] == '+' || s[b] == '-')) { neg = (s[b] == '-'); b++; }
        long long v = 0;
        bool any = false;
        while (b < s.size() && isdigit((unsigned char)s[b])) { v = v * 10 + (s[b] - '0'); b++; any = true; }
        if (!any) return Variant(0LL);
        return Variant((long long)(neg ? -v : v));
    }
    if (m == "toFloat")
    {
        const char *cs = s.c_str();
        char *endp = nullptr;
        double d = strtod(cs, &endp);
        if (endp == cs) return Variant(0.0);
        return Variant(d);
    }
    if (m == "contains" || m == "has")
    {
        if (args.empty()) return bad("needs (sub)");
        return Variant::makeBool(s.find(toStr(args[0])) != std::string::npos);
    }
    if (m == "find" || m == "index" || m == "indexOf" || m == "indexof")
    {
        if (args.empty()) return bad("needs (sub)");
        size_t p = s.find(toStr(args[0]));
        if (p == std::string::npos) return Variant(-1LL);
        return Variant((long long)utf8Len(s.substr(0, p)));   // 返回字符下标
    }
    if (m == "startsWith" || m == "startswith")
    {
        if (args.empty()) return bad("needs (prefix)");
        std::string p = toStr(args[0]);
        return Variant::makeBool(s.compare(0, p.size(), p) == 0);
    }
    if (m == "endsWith" || m == "endswith")
    {
        if (args.empty()) return bad("needs (suffix)");
        std::string p = toStr(args[0]);
        if (p.size() > s.size()) return Variant(0LL);
        return Variant::makeBool(s.compare(s.size() - p.size(), p.size(), p) == 0);
    }
    if (m == "replace" || m == "replaceAll")
    {
        if (args.size() < 2) return bad("needs (from, to)");
        std::string from = toStr(args[0]), to = toStr(args[1]);
        if (from.empty()) return bad("from must not be empty");
        std::string out;
        size_t i = 0;
        while (true)
        {
            size_t p = s.find(from, i);
            if (p == std::string::npos) { out += s.substr(i); break; }
            out += s.substr(i, p - i) + to;
            i = p + from.size();
        }
        return Variant(out);
    }
    if (m == "repeat")
    {
        if (args.empty()) return bad("needs (n)");
        long long n = toInt(args[0]);
        if (n < 0) return bad("repeat count must be >= 0");
        std::string out;
        for (long long i = 0; i < n; i++) out += s;
        return Variant(out);
    }
    if (m == "substr" || m == "slice")
    {
        if (args.empty()) return bad("needs (start [, count])");
        long long st = toInt(args[0]);
        long long cnt = (args.size() >= 2) ? toInt(args[1]) : -1;
        return Variant(utf8Substr(s, st, cnt));
    }
    if (m == "at")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = normIdx(toInt(args[0]), (long long)utf8Len(s));
        if (i < 0 || i >= (long long)utf8Len(s)) return bad("index out of range");
        return utf8AtVariant(s, i);
    }
    if (m == "charCodeAt" || m == "codePointAt" || m == "ord")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = normIdx(toInt(args[0]), (long long)utf8Len(s));
        if (i < 0 || i >= (long long)utf8Len(s)) return bad("index out of range");
        return Variant(toInt(utf8AtVariant(s, i)));
    }
    if (m == "split")
    {
        if (args.empty()) return bad("needs (sep)");
        std::string sep = toStr(args[0]);
        if (sep.empty()) return bad("sep must not be empty");
        ArrayT out;
        size_t i = 0;
        while (true)
        {
            size_t p = s.find(sep, i);
            if (p == std::string::npos) { out.push_back(Variant(s.substr(i))); break; }
            out.push_back(Variant(s.substr(i, p - i)));
            i = p + sep.size();
        }
        return Variant(out);
    }
    if (m == "chars")
    {
        ArrayT out;
        for (int i = 0; i < utf8Len(s); i++) out.push_back(utf8AtVariant(s, i));
        return Variant(out);
    }
    if (m == "join")
    {
        if (args.empty()) return bad("needs (array)");
        if (args[0].tag != Variant::TAG_ARRAY) return bad("needs (array)");
        ArrayT &a = arrOf(args[0]);
        std::string out;
        for (size_t i = 0; i < a.size(); i++)
        {
            if (i) out += s;
            out += toStr(a[i]);
        }
        return Variant(out);
    }

    {
        Variant eo;
        if (callExtFn("str", m, slot, args, eo)) { ok = true; return eo; }   // 用户挂的扩展方法
    }
    if (g_exec) perr("unknown string method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}

// ---------- 字典方法：d.keys() / d.has(k) / d.remove(k) ... ----------
Variant applyDictMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    DictT &d = dictOf(*slot);
    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    // 用户可见的遍历统一按插入顺序（DictT 内部仍是 map 序，这里取一份快照）
    std::vector<std::string> ord = dictKeysOrdered(d);

    if (m == "map" || m == "filter" || m == "forEach" || m == "each")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        if (m == "map")
        {
            ArrayT out;
            for (auto &k : ord)
            {
                auto it = d.find(k);
                if (it == d.end()) continue;
                std::vector<Variant> ca{Variant(k), it->second};
                bool found = false;
                out.push_back(callFuncByName(fname, ca, found));
                if (!found) break;
            }
            return Variant(out);
        }
        if (m == "filter")
        {
            DictT out;
            for (auto &k : ord)
            {
                auto it = d.find(k);
                if (it == d.end()) continue;
                std::vector<Variant> ca{Variant(k), it->second};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                if (isTruthy(r)) out[k] = it->second;
            }
            return Variant::makeDict(out);   // 返回新字典，不动原字典
        }
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            std::vector<Variant> ca{Variant(k), it->second};
            bool found = false;
            callFuncByName(fname, ca, found);
            if (!found || g_flow != FLOW_NORMAL) break;
        }
        return Variant(0LL);
    }
    if (m == "invert")
    {
        DictT out;
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            out[toStr(it->second)] = Variant(k);
        }
        return Variant::makeDict(out);
    }
    if (m == "pick" || m == "omit")
    {
        if (args.empty()) return bad("needs (keys array)");
        ArrayT keys;
        if (args[0].tag == Variant::TAG_ARRAY) keys = arrOf(args[0]);
        else keys = ArrayT{args[0]};
        std::set<std::string> ks;
        for (auto &k : keys) ks.insert(toStr(k));
        DictT out;
        bool wantPick = (m == "pick");
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            bool in = ks.count(k) > 0;
            if (in == wantPick) out[k] = it->second;
        }
        return Variant::makeDict(out);
    }
    if (m == "clone")
    {
        DictT out;   // 浅拷贝：键顺序也照抄
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it != d.end()) out[k] = it->second;
        }
        return Variant::makeDict(out);
    }
    if (m == "len" || m == "size" || m == "count") return Variant((long long)d.size());
    if (m == "keys")
    {
        ArrayT out;
        for (auto &k : ord) out.push_back(Variant(k));
        return Variant(out);
    }
    if (m == "name" || m == "keyOf")
    {
        // 按值反查键名：enum 用 Color.name(1) → "GREEN"，找不到给 null
        if (args.empty()) return bad("needs (value)");
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it != d.end() && eqVariant(it->second, args[0])) return Variant(k);
        }
        return Variant::makeNull();
    }
    if (m == "value")
    {
        // 按键名取值：Color.value("RED") → 0，没有这个键给 null
        if (args.empty()) return bad("needs (key)");
        auto it = d.find(toStr(args[0]));
        return it == d.end() ? Variant::makeNull() : it->second;
    }
    if (m == "values")
    {
        ArrayT out;
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it != d.end()) out.push_back(it->second);
        }
        return Variant(out);
    }
    if (m == "items")
    {
        ArrayT out;
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            ArrayT pair{Variant(k), it->second};
            out.push_back(Variant(pair));
        }
        return Variant(out);
    }
    if (m == "has" || m == "contains" || m == "containsKey")
    {
        if (args.empty()) return bad("needs (key)");
        return Variant::makeBool(d.count(toStr(args[0])));
    }
    if (m == "get")
    {
        if (args.empty()) return bad("needs (key [, default])");
        auto it = d.find(toStr(args[0]));
        if (it == d.end()) return (args.size() >= 2) ? args[1] : Variant::makeNull();
        return it->second;
    }
    if (m == "set")
    {
        if (args.size() < 2) return bad("needs (key, value)");
        d[toStr(args[0])] = args[1];
        return args[1];
    }
    if (m == "remove" || m == "delete")
    {
        if (args.empty()) return bad("needs (key)");
        std::string k = toStr(args[0]);
        auto it = d.find(k);
        if (it == d.end()) return Variant::makeNull();
        Variant v = it->second;
        d.erase(it);
        return v;
    }
    if (m == "clear")
    {
        d.clear();
        return Variant(0LL);
    }
    if (m == "merge")
    {
        if (args.empty() || args[0].tag != Variant::TAG_DICT) return bad("needs (dict)");
        DictT &o = dictOf(args[0]);
        for (auto &kv : o) d[kv.first] = kv.second;
        return Variant((long long)d.size());
    }

    // 模块命名空间里没有这个名字时退回内置函数：import time 之后 time.sleep(...) 也能用
    if (isBuiltinName(m) && g_exec)
    {
        std::vector<Variant> a2 = args;
        return callBuiltin(m, a2);
    }

    {
        Variant eo;
        if (callExtFn("dict", m, slot, args, eo)) { ok = true; return eo; }   // 用户挂的扩展方法
    }
    if (g_exec) perr("unknown dict method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}

// ---------- set 集合 ----------
// 键 = 类型名 + \x1f + 值的文本：1 和 "1"、1.0 和 1 都不会被当成同一个元素
std::string setKeyOf(const Variant &v)
{
    return variantTypeName(v) + '\x1f' + toStr(v);
}

// 往集合里放一个元素，返回是否真的新增（已存在返回 false）
bool setInsert(Variant &s, const Variant &v)
{
    SetT &t = setOf(s);
    std::string k = setKeyOf(v);
    if (t.find(k) != t.end()) return false;
    t[k] = v;
    return true;
}

bool setHas(const Variant &s, const Variant &v)
{
    const SetT &t = setOf(s);
    return t.find(setKeyOf(v)) != t.end();
}

// 集合按插入顺序摊成数组
ArrayT setToArray(const Variant &s)
{
    ArrayT out;
    const SetT &t = setOf(s);
    for (auto &k : dictKeysOrdered(t))
    {
        auto it = t.find(k);
        if (it != t.end()) out.push_back(it->second);
    }
    return out;
}

// 把另一个容器（array / set / dict 的键）里的元素都塞进集合
bool setAddFrom(Variant &s, const Variant &src)
{
    if (src.tag == Variant::TAG_SET)
    {
        for (auto &x : setToArray(src)) setInsert(s, x);
        return true;
    }
    if (src.tag == Variant::TAG_ARRAY)
    {
        for (auto &x : arrOf(src)) setInsert(s, x);
        return true;
    }
    if (src.tag == Variant::TAG_DICT)
    {
        const DictT &d = dictOf(src);
        for (auto &k : dictKeysOrdered(d)) setInsert(s, Variant(k));
        return true;
    }
    return false;
}

Variant applySetMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    if (m == "len" || m == "size" || m == "count")
    {
        if (!args.empty()) return Variant((long long)0LL);
        return Variant((long long)setOf(*slot).size());
    }
    if (m == "add" || m == "insert" || m == "push" || m == "put")
    {
        if (args.empty()) return bad("needs (value)");
        if (args.size() == 1 && (args[0].tag == Variant::TAG_ARRAY || args[0].tag == Variant::TAG_SET))
        {
            setAddFrom(*slot, args[0]);
            return Variant((long long)setOf(*slot).size());
        }
        return Variant::makeBool(setInsert(*slot, args[0]));
    }
    if (m == "has" || m == "contains" || m == "exists" || m == "includes")
    {
        if (args.empty()) return bad("needs (value)");
        return Variant::makeBool(setHas(*slot, args[0]));
    }
    if (m == "remove" || m == "del" || m == "delete" || m == "discard")
    {
        if (args.empty()) return bad("needs (value)");
        SetT &t = setOf(*slot);
        std::string k = setKeyOf(args[0]);
        if (t.find(k) == t.end()) return Variant::makeBool(false);
        t.erase(k);
        return Variant::makeBool(true);
    }
    if (m == "clear")
    {
        setOf(*slot).clear();
        return Variant(0LL);
    }
    if (m == "toArray" || m == "toarray" || m == "values" || m == "list" || m == "items")
    {
        return Variant(setToArray(*slot));
    }
    if (m == "clone" || m == "copy")
    {
        SetT out;
        for (auto &x : setToArray(*slot)) out[setKeyOf(x)] = x;
        return Variant(out);
    }
    if (m == "union" || m == "inter" || m == "intersect" || m == "diff" || m == "difference")
    {
        if (args.empty()) return bad("needs (another set or array)");
        SetT out;
        std::vector<Variant> mine = setToArray(*slot);
        if (m == "union")
        {
            for (auto &x : mine) out[setKeyOf(x)] = x;
            if (args[0].tag == Variant::TAG_SET)
                for (auto &x : setToArray(args[0])) out[setKeyOf(x)] = x;
            else if (args[0].tag == Variant::TAG_ARRAY)
                for (auto &x : arrOf(args[0])) out[setKeyOf(x)] = x;
            else return bad("needs a set or an array");
            return Variant(out);
        }
        for (auto &x : mine)
        {
            bool inOther = false;
            if (args[0].tag == Variant::TAG_SET) inOther = setHas(args[0], x);
            else if (args[0].tag == Variant::TAG_ARRAY)
                for (auto &y : arrOf(args[0]))
                    if (setKeyOf(y) == setKeyOf(x)) { inOther = true; break; }
            else if (args[0].tag == Variant::TAG_DICT) inOther = dictOf(args[0]).find(toStr(x)) != dictOf(args[0]).end();
            else return bad("needs a set or an array");

            if (m == "inter" || m == "intersect") { if (inOther) out[setKeyOf(x)] = x; }
            else { if (!inOther) out[setKeyOf(x)] = x; }
        }
        return Variant(out);
    }
    if (m == "join")
    {
        std::string sep = args.empty() ? "," : toStr(args[0]);
        std::string out;
        bool first = true;
        for (auto &x : setToArray(*slot))
        {
            if (!first) out += sep;
            first = false;
            out += toStr(x);
        }
        return Variant(out);
    }
    if (m == "map" || m == "filter" || m == "forEach" || m == "each")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        std::vector<Variant> mine = setToArray(*slot);
        if (m == "map")
        {
            ArrayT out;
            for (auto &x : mine)
            {
                std::vector<Variant> ca{x};
                bool found = false;
                out.push_back(callFuncByName(fname, ca, found));
                if (!found) break;
            }
            return Variant(out);
        }
        if (m == "filter")
        {
            SetT out;
            for (auto &x : mine)
            {
                std::vector<Variant> ca{x};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                if (isTruthy(r)) out[setKeyOf(x)] = x;
            }
            return Variant(out);
        }
        for (auto &x : mine)
        {
            std::vector<Variant> ca{x};
            bool found = false;
            callFuncByName(fname, ca, found);
            if (!found || g_flow != FLOW_NORMAL) break;
        }
        return Variant(0LL);
    }
    if (m == "sort" || m == "sorted")
    {
        ArrayT a = setToArray(*slot);
        std::sort(a.begin(), a.end(), [](const Variant &x, const Variant &y) { return toStr(x) < toStr(y); });
        return Variant(a);
    }

    {
        Variant eo;
        if (callExtFn("set", m, slot, args, eo)) { ok = true; return eo; }   // 用户挂的扩展方法
    }
    if (g_exec) perr("unknown set method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}

std::string evalSnippet(const std::string &code)
{
    // 片段前面常带空格（${ (a+b) * 2 } 这种写法），而 Lexer 会把行首空格当缩进 → INDENT token，
    // 所以先裁掉首尾空白再解析
    size_t b = code.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = code.find_last_not_of(" \t\r\n");
    std::string clean = code.substr(b, e - b + 1);
    Lexer lex(clean);
    Parser p(lex);
    return toStr(p.parseExpr());
}

Variant evalSnippetVar(const std::string &code)
{
    size_t b = code.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return Variant();
    size_t e = code.find_last_not_of(" \t\r\n");
    std::string clean = code.substr(b, e - b + 1);
    Lexer lex(clean);
    Parser p(lex);
    return p.parseExpr();
}

// f-string 里的格式说明符：{v:.2f} {v:8.2f} {v:<6} {v:,} {v:x} {v:%}
// 判断一段字符串像不像格式说明符（.2f / >8 / 05d / ,d …），
// 用来在 ${expr:spec} 里区分「格式说明符」和三元表达式的冒号
static bool isFmtSpecStr(const std::string &s)
{
    if (s.empty() || s.size() > 12) return false;
    int digits = 0;
    for (char c : s)
    {
        if (c >= '0' && c <= '9') { digits++; continue; }
        if (strchr(".<>^,+-#fsdxXeEgGob% ", c)) continue;
        return false;
    }
    return digits > 0 || s[0] == '.' || s[0] == '>' || s[0] == '<' || s[0] == '^' || s[0] == ',' ||
           (s.size() == 1 && strchr("dfsexXobg%", s[0]) != nullptr);
}

std::string applyFmtSpec(const Variant &v, const std::string &spec)
{
    if (spec.empty()) return toStr(v);

    char align = 0, fillc = ' ';
    size_t i = 0;
    if (spec.size() >= 2 && (spec[1] == '<' || spec[1] == '>' || spec[1] == '^'))
    {
        fillc = spec[0];
        align = spec[1];
        i = 2;
    }
    else if (spec[0] == '<' || spec[0] == '>' || spec[0] == '^')
    {
        align = spec[0];
        i = 1;
    }
    long long width = 0;
    bool hasWidth = false;
    while (i < spec.size() && isdigit((unsigned char)spec[i]))
    {
        width = width * 10 + (spec[i] - '0');
        hasWidth = true;
        i++;
    }
    bool comma = false;
    if (i < spec.size() && spec[i] == ',') { comma = true; i++; }
    int prec = -1;
    if (i < spec.size() && spec[i] == '.')
    {
        i++;
        prec = 0;
        while (i < spec.size() && isdigit((unsigned char)spec[i]))
        {
            prec = prec * 10 + (spec[i] - '0');
            i++;
        }
        if (prec < 0) prec = 0;
    }
    char type = 0;
    bool percent = false;
    if (i < spec.size())
    {
        type = spec[i];
        if (type == '%') percent = true;
        i++;
    }

    std::string body;
    char buf[160];
    bool isFloatVal = (v.tag == Variant::TAG_FLOAT);

    // 千分位分组：整数部分每三位插一个逗号，符号 / 小数 / 科学计数法指数都保留
    auto groupCommas = [](const std::string &s) -> std::string {
        std::string sign, t = s;
        if (!t.empty() && (t[0] == '-' || t[0] == '+')) { sign = t.substr(0, 1); t = t.substr(1); }
        std::string exp;
        size_t ep = t.find_first_of("eE");
        if (ep != std::string::npos) { exp = t.substr(ep); t = t.substr(0, ep); }
        std::string ip = t, fp;
        size_t dot = t.find('.');
        if (dot != std::string::npos) { ip = t.substr(0, dot); fp = t.substr(dot); }
        bool allDigits = true;
        for (char ch : ip) if (!isdigit((unsigned char)ch)) { allDigits = false; break; }
        if (!allDigits) return s;   // inf / nan / 别的东西原样返回
        std::string grouped;
        int c = 0;
        for (int k = (int)ip.size() - 1; k >= 0; k--)
        {
            grouped = ip[k] + grouped;
            if (++c % 3 == 0 && k > 0) grouped = "," + grouped;
        }
        return sign + grouped + fp + exp;
    };

    if (percent)
    {
        double d = toDouble(v) * 100.0;
        snprintf(buf, sizeof(buf), "%.*f%%", prec < 0 ? 1 : prec, d);
        body = buf;
        if (comma) body = groupCommas(body);
    }
    else if (type == 'd' || type == 'i')
    {
        snprintf(buf, sizeof(buf), "%lld", toInt(v));
        body = buf;
        if (comma) body = groupCommas(body);
    }
    else if (type == 'f' || type == 'e' || type == 'E' || type == 'g' || type == 'G')
    {
        double d = toDouble(v);
        std::string f = "%." + std::to_string(prec < 0 ? 6 : prec);
        f += type;
        snprintf(buf, sizeof(buf), f.c_str(), d);
        body = buf;
        if (comma) body = groupCommas(body);
    }
    else if (type == 'x' || type == 'X' || type == 'o' || type == 'b')
    {
        long long n = toInt(v);
        bool neg = n < 0;
        unsigned long long u = neg ? (unsigned long long)(-n) : (unsigned long long)n;
        std::string dg;
        if (type == 'b')
        {
            if (u == 0) dg = "0";
            while (u) { dg = char('0' + (u & 1)) + dg; u >>= 1; }
        }
        else
        {
            int base = (type == 'o') ? 8 : 16;
            const char *tab = (type == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            if (u == 0) dg = "0";
            while (u) { dg = tab[u % base] + dg; u /= base; }
        }
        if (prec > 0) while ((int)dg.size() < prec) dg = "0" + dg;
        body = (neg ? "-" : "") + dg;
    }
    else
    {
        if (prec >= 0)
        {
            snprintf(buf, sizeof(buf), "%.*f", prec, toDouble(v));
            body = buf;
        }
        else body = toStr(v);
        if (comma) body = groupCommas(body);
    }
    (void)isFloatVal;

    if (hasWidth && (long long)body.size() < width)
    {
        long long pad = width - (long long)body.size();
        if (align == '<') body = body + std::string(pad, fillc);
        else if (align == '^')
        {
            long long l = pad / 2;
            body = std::string(l, fillc) + body + std::string(pad - l, fillc);
        }
        else body = std::string(pad, fillc) + body;
    }
    return body;
}

// {name}、{a + 1}、{arr[0]}、{int(c)} 都支持；{{ }} 输出字面量花括号
std::string resolveFString(const std::string &raw)
{
    std::string out;
    int i = 0;
    int n = (int)raw.size();
    while (i < n)
    {
        // f"${x}" 和 f"{x}" 等价：$ 只是装饰，跳过它；\${ 输出字面 ${
        if (raw[i] == '\\' && i + 2 < n && raw[i + 1] == '$' && raw[i + 2] == '{')
        {
            out += "${";
            i += 3;
            continue;
        }
        if (raw[i] == '$' && i + 1 < n && raw[i + 1] == '{')
        {
            i++;
            continue;
        }
        if (raw[i] == '{')
        {
            if (i + 1 < n && raw[i + 1] == '{')
            {
                out += '{';
                i += 2;
                continue;
            }
            i++;
            std::string code;
            int depth = 0;
            while (i < n && !(raw[i] == '}' && depth == 0))
            {
                if (raw[i] == '{') depth++;
                else if (raw[i] == '}') depth--;
                code += raw[i];
                i++;
            }
            if (i < n) i++; // 吃掉 }
            // {expr:spec}：顶层冒号后面是格式说明符
            std::string spec;
            {
                int d2 = 0;
                bool inQ = false;
                char qc = 0;
                for (size_t k = 0; k < code.size(); k++)
                {
                    char ch = code[k];
                    if (inQ)
                    {
                        if (ch == qc && (k == 0 || code[k - 1] != '\\')) inQ = false;
                        continue;
                    }
                    if (ch == '"' || ch == '\'') { inQ = true; qc = ch; continue; }
                    if (ch == '(' || ch == '[' || ch == '{') d2++;
                    else if (ch == ')' || ch == ']' || ch == '}') d2--;
                    else if (ch == ':' && d2 == 0)
                    {
                        spec = code.substr(k + 1);
                        code = code.substr(0, k);
                        break;
                    }
                }
                if (spec.find('{') != std::string::npos) spec.clear();
            }
            if (spec.empty()) out += evalSnippet(code);
            else out += applyFmtSpec(evalSnippetVar(code), spec);
        }
        else if (raw[i] == '}' && i + 1 < n && raw[i + 1] == '}')
        {
            out += '}';
            i += 2;
        }
        else
        {
            out += raw[i];
            i++;
        }
    }
    return out;
}

// 普通字符串里的 ${expr} 插值：只有 ${...} 会被求值，其他字符（包括单独的 { }）原样保留。
// 想输出字面 ${ 就写 \${。
std::string resolveDollarInterp(const std::string &raw)
{
    std::string out;
    size_t i = 0, n = raw.size();
    while (i < n)
    {
        if (raw[i] == '\\' && i + 2 < n && raw[i + 1] == '$' && raw[i + 2] == '{')
        {
            out += "${";
            i += 3;
            continue;
        }
        if (raw[i] == '$' && i + 1 < n && raw[i + 1] == '{')
        {
            i += 2;
            std::string code;
            int depth = 1;
            bool inQ = false;
            char qc = 0;
            while (i < n)
            {
                char ch = raw[i];
                if (inQ)
                {
                    if (ch == '\\' && i + 1 < n) { code += ch; code += raw[i + 1]; i += 2; continue; }
                    if (ch == qc) inQ = false;
                    code += ch;
                    i++;
                    continue;
                }
                if (ch == '"' || ch == '\'') { inQ = true; qc = ch; code += ch; i++; continue; }
                if (ch == '{') depth++;
                else if (ch == '}')
                {
                    depth--;
                    if (depth == 0) { i++; break; }
                }
                code += ch;
                i++;
            }
            if (depth != 0) perr("unclosed ${ in string\n");
            // ${expr:spec}：顶层冒号后面是格式说明符（和 f"{expr:spec}" 同一套）
            std::string dspec;
            {
                int d2 = 0;
                bool inQ2 = false;
                char qc2 = 0;
                for (size_t k = 0; k < code.size(); k++)
                {
                    char ch = code[k];
                    if (inQ2)
                    {
                        if (ch == qc2 && (k == 0 || code[k - 1] != '\\')) inQ2 = false;
                        continue;
                    }
                    if (ch == '"' || ch == '\'') { inQ2 = true; qc2 = ch; continue; }
                    if (ch == '(' || ch == '[' || ch == '{') d2++;
                    else if (ch == ')' || ch == ']' || ch == '}') d2--;
                    else if (ch == ':' && d2 == 0 && code.find('?') == std::string::npos)
                    {
                        std::string cand = code.substr(k + 1);
                        if (isFmtSpecStr(cand))
                        {
                            dspec = cand;
                            code = code.substr(0, k);
                        }
                        break;
                    }
                }
            }
            if (dspec.empty()) out += evalSnippet(code);
            else out += applyFmtSpec(evalSnippetVar(code), dspec);
            continue;
        }
        out += raw[i];
        i++;
    }
    return out;
}

// ---------- 入口 ----------
std::string readFile(const char *path)
{
    std::ifstream f(ioPath(path));
    if (!f.is_open())
    {
        perr("cannot open file %s\n", path);
        exit(1);
    }
    std::string content;
    char ch;
    while (f.get(ch))
        content.push_back(ch);
    f.close();

    // 去掉 Windows 记事本/VS Code 可能写入的 UTF-8 BOM，否则第一个 token 会解析失败
    if (content.size() >= 3 &&
        (unsigned char)content[0] == 0xEF &&
        (unsigned char)content[1] == 0xBB &&
        (unsigned char)content[2] == 0xBF)
    {
        content.erase(0, 3);
    }
    return content;
}

#ifdef _WIN32
// 控制台里只有自己一个进程 => 这个窗口是系统为本次运行新建的
// （双击 / 把 .es 拖到 esc.exe 上就是这种情况），程序结束窗口会立刻消失，必须停住
static bool isOwnConsole()
{
    // stdout 不是字符设备（ConPTY / 管道 / 重定向），说明外面有人在接输出，
    // 不是「系统为本程序新建的控制台窗口」，不能停住等回车
    if (GetFileType(GetStdHandle(-11)) != 2 /* FILE_TYPE_CHAR */) return false;
    unsigned long list[16];
    unsigned long n = GetConsoleProcessList(list, 16);
    return n <= 1;
}
#endif

#ifdef ESC_EMBED_SCRIPT
// 打包模式：脚本内容编进 exe 里，运行时不再读文件
static const char *g_embedSrc = ESC_EMBED_SCRIPT;
#endif

static bool pathExists(const std::string &p)
{
    std::ifstream f(ioPath(p).c_str(), std::ios::binary);
    return f.good();
}

// 扫源码里的 import "x.esc"，把依赖文件内容收集起来（key = 文件名）
static void collectLibImports(const std::string &filePath,
                              std::map<std::string, std::string> &libs, int depth)
{
    if (depth > 6) return;
    std::string src = readFile(filePath.c_str());
    size_t pos = 0;
    while ((pos = src.find("import", pos)) != std::string::npos)
    {
        if (pos > 0)
        {
            char pc = src[pos - 1];
            if (isalnum((unsigned char)pc) || pc == '_') { pos += 6; continue; }
        }
        size_t q = pos + 6;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) q++;
        std::string rel;
        if (q < src.size() && src[q] == '"')
        {
            size_t e = src.find('"', q + 1);
            if (e == std::string::npos) break;
            rel = src.substr(q + 1, e - q - 1);
            pos = e + 1;
        }
        else
        {
            // 裸写法也要收：import lib/time.esc as tm / import io.esc
            // 以前只认 import "x.esc"，用裸写法的脚本打出来的 exe 里一个库都没有，
            // 运行时满屏 cannot open lib/xxx.esc
            size_t e = q;
            while (e < src.size() && !isspace((unsigned char)src[e]) && src[e] != ';' && src[e] != ',' && src[e] != '#')
                e++;
            rel = src.substr(q, e - q);
            pos = (e > q) ? e : q + 1;
        }
        if (rel.empty()) continue;

        // import "pkg:xxx"：把 ~/.esc/pkg 里那个文件也收进来（按文件名进内嵌表）
        if (rel.compare(0, 4, "pkg:") == 0)
        {
            std::string psrc, preal;
            if (resolvePkgImport(rel.substr(4), psrc, preal))
            {
                std::string pbase = pathBaseName(preal);
                if (!libs.count(pbase)) { libs[pbase] = psrc; collectLibImports(preal, libs, depth + 1); }
            }
            continue;
        }

        // 裸模块名（import math）运行期会自动补 .esc，收集时也得补，否则打出来的 exe 里缺这个库
        std::string relEsc = rel;
        bool hasEsc = relEsc.size() > 4 && relEsc.compare(relEsc.size() - 4, 4, ".esc") == 0;
        if (!hasEsc) relEsc += ".esc";
        std::vector<std::string> cands;
        cands.push_back(dirOfPath(filePath) + relEsc);
        cands.push_back(relEsc);
        // 兜底：按文件名去标准库目录找一遍（脚本被拷到别处时 import "../lib/x.esc" 也能打包）
        std::string base0 = pathBaseName(relEsc);
        cands.push_back(dirOfPath(filePath) + "lib/" + base0);
        cands.push_back(exeDirPath() + "lib/" + base0);
        cands.push_back(exeDirPath() + "../lib/" + base0);
        for (size_t i = 0; i < cands.size(); i++)
        {
            if (!pathExists(cands[i])) continue;
            std::string base = pathBaseName(cands[i]);
            if (libs.count(base)) break;        // 同名库只收一份
            libs[base] = readFile(cands[i].c_str());
            collectLibImports(cands[i], libs, depth + 1);
            break;
        }
    }
}

// ---------- 字节码编译 / 打包 ----------
static bool readBinaryAll(const std::string &path, std::string &out)
{
    std::ifstream f(ioPath(path).c_str(), std::ios::binary);
    if (!f.is_open()) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

static bool writeBinaryAll(const std::string &path, const std::string &data)
{
    std::ofstream f(ioPath(path).c_str(), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), (std::streamsize)data.size());
    return f ? true : false;
}

// 词法一把梭：源码 -> token 数组（末尾带 TOK_EOF）
static bool bcLexAll(const std::string &src, std::vector<Token> &out)
{
    Lexer lx(src);
    for (int guard = 0; guard < 40000000; guard++)
    {
        Token t = lx.nextToken();
        bool bad = (t.type == TOK_ERROR);
        out.push_back(t);
        if (bad) return false;
        if (t.type == TOK_EOF) return true;
    }
    return false;
}

static std::string bcDefaultOut(const std::string &scriptPath, const char *ext)
{
    std::string out = scriptPath;
    size_t dot = out.find_last_of('.');
    size_t sep = out.find_last_of("\\/");
    if (dot != std::string::npos && (sep == std::string::npos || dot > sep)) out = out.substr(0, dot);
    out += ext;
    return out;
}

// 编译：主脚本 + 它 import 的库（复用 collectLibImports），全词法化后序列化
// 增量：每个文件的 token 流按内容哈希缓存在脚本目录的 .esc_cache/ 下，没改过的直接读回
// （ESC_NO_CACHE=1 可关掉缓存，怀疑缓存坏了或要测纯词法速度时用）
static bool bcCompile(const std::string &scriptPath, std::string &blob)
{
    std::string src;
    if (!loadSourceFile(scriptPath, src))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return false;
    }
    std::map<std::string, std::string> libs;
    collectLibImports(scriptPath, libs, 0);

    const char *nc = getenv("ESC_NO_CACHE");
    bool useCache = !(nc && nc[0] && nc[0] != '0');
    // dirOfPath 带尾部分隔符，拼缓存目录前先削掉，免得出现 "test\/.esc_cache" 这种混斜杠路径
    std::string cbase = dirOfPath(scriptPath);
    while (!cbase.empty() && (cbase.back() == '/' || cbase.back() == '\\')) cbase.pop_back();
    std::string cacheDir = (cbase.empty() ? std::string(".") : cbase) + "/.esc_cache/";
    int hit = 0, total = 0;
    // token 缓存的格式版本：TokenType 枚举一变，旧缓存里存的编号就和新二进制对不上，
    // 必须换 key（改枚举时把这个数字加一），否则会出现「直接跑正常、读缓存报错」
    // escbc-7：0.64.9 加了 TOK_SAFECALL，枚举号又动了
    static const char *BC_FMT_VER = "escbc-7";

    g_bcUnits.clear();

    auto lexOne = [&](const std::string &s, std::vector<Token> &toks) -> bool
    {
        total++;
        // 小文件词法本来就毫秒级，读缓存的 IO 反而更贵，只给 2KB 以上的走缓存
        if (useCache && s.size() >= 2048)
        {
            std::string cf = cacheDir + bcHex64(bcHash64(std::string(BC_FMT_VER) + "|" + s)) + ".tok";
            if (bcCacheLoad(cf, toks)) { hit++; return true; }
            if (!bcLexAll(s, toks)) return false;
            if (makeDirsRec(cacheDir)) bcCacheSave(cf, toks);
            return true;
        }
        return bcLexAll(s, toks);
    };

    BcUnit main;
    main.path = scriptPath;
    main.base = pathBaseName(scriptPath);
    main.src = src;
    if (!lexOne(src, main.toks))
    {
        printf("词法错误，编译中止: %s\n", scriptPath.c_str());
        g_bcUnits.clear();
        return false;
    }
    g_bcUnits.push_back(main);
    for (auto &kv : libs)
    {
        BcUnit u;
        u.path = kv.first;
        u.base = kv.first;
        u.src = kv.second;
        if (!lexOne(u.src, u.toks))
        {
            printf("词法错误，编译中止: %s\n", kv.first.c_str());
            g_bcUnits.clear();
            return false;
        }
        g_bcUnits.push_back(u);
    }
    if (hit > 0) printf("字节码缓存：%d / %d 个文件命中（%s）\n", hit, total, cacheDir.c_str());
    blob = bcSerialize();
    return true;
}

// esc --bc script.esc [out.escb]：只编字节码，交给 esc 或别的机器跑
static int bcCommand(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("用法: esc --bc script.esc [输出.escb]\n");
        return 1;
    }
    std::string scriptPath = argv[2];
    if (!pathExists(scriptPath))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return 1;
    }
    std::string blob;
    if (!bcCompile(scriptPath, blob)) return 1;
    std::string outPath = (argc >= 4) ? std::string(argv[3]) : bcDefaultOut(scriptPath, ".escb");
    if (!writeBinaryAll(outPath, blob))
    {
        printf("写不了 %s\n", outPath.c_str());
        return 1;
    }
    printf("已生成: %s（%d 个单位，%d 字节）\n", outPath.c_str(), (int)g_bcUnits.size(), (int)blob.size());
    return 0;
}

// 自身尾部有没有 --pack 追加的字节码
static bool selfPackedBlob(std::string &blob)
{
    std::string self = selfExePath();
    if (self.empty()) return false;
    std::ifstream f(ioPath(self).c_str(), std::ios::binary);
    if (!f.is_open()) return false;
    f.seekg(0, std::ios::end);
    std::streamoff size = f.tellg();
    if (size < 24) return false;
    // 先只读尾部 8 字节：普通 esc.exe 走到这里就回退，不用把 1.5MB 读进来
    f.seekg(size - 8, std::ios::beg);
    char tail[8];
    f.read(tail, 8);
    if (f.gcount() != 8 || std::memcmp(tail, "ESCAPP00", 8) != 0) return false;
    f.seekg(size - 16, std::ios::beg);
    unsigned char lenb[8];
    f.read((char *)lenb, 8);
    if (f.gcount() != 8) return false;
    unsigned long long n = 0;
    for (int i = 0; i < 8; i++) n |= ((unsigned long long)lenb[i]) << (i * 8);
    if (n == 0 || (std::streamoff)n > size - 16) return false;
    f.seekg(size - 16 - (std::streamoff)n, std::ios::beg);
    blob.resize((size_t)n);
    f.read(&blob[0], (std::streamsize)n);
    return f.gcount() == (std::streamsize)n;
}

// esc --pack script.esc [out.exe]：复制解释器自己 + 尾部追加字节码（不需要编译器）
static int packExe(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("用法: esc --pack script.esc [输出.exe]\n");
        return 1;
    }
    std::string scriptPath = argv[2];
    if (!pathExists(scriptPath))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return 1;
    }
    std::string blob;
    if (!bcCompile(scriptPath, blob)) return 1;

    std::string outExe = (argc >= 4) ? std::string(argv[3]) : bcDefaultOut(scriptPath, ".exe");

    std::string self = selfExePath();
    std::string body;
    if (self.empty() || !readBinaryAll(self, body))
    {
        printf("读不了解释器自身（%s），--pack 需要能定位到自己\n", self.c_str());
        return 1;
    }

    std::string outData = body;
    outData += blob;
    unsigned long long n = (unsigned long long)blob.size();
    for (int i = 0; i < 8; i++) outData.push_back((char)((n >> (i * 8)) & 0xFFull));
    outData += "ESCAPP00";

    if (!writeBinaryAll(outExe, outData))
    {
        printf("写不了 %s\n", outExe.c_str());
        return 1;
    }
#ifndef _WIN32
    chmod(ioPath(outExe).c_str(), 0755);
#endif
    printf("已生成: %s\n", outExe.c_str());
    printf("  解释器 %d 字节 + 字节码 %d 字节（%d 个单位）\n", (int)body.size(), (int)blob.size(), (int)g_bcUnits.size());
    return 0;
}

// esc --build script.esc [out.exe]：把脚本 + 解释器一起编成独立 exe
static int buildExe(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("用法: esc --build script.esc [输出.exe]\n");
        return 1;
    }

    std::string scriptPath = argv[2];
    if (!pathExists(scriptPath))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return 1;
    }

    // 找 esc.cpp：先看 esc.exe 所在目录，再看当前目录，最后几个常见位置
    std::string escDir = dirOfPath(argv[0]);
    std::vector<std::string> cppCands;
    if (!escDir.empty()) cppCands.push_back(escDir + "esc.cpp");
    cppCands.push_back("esc.cpp");
    std::string escCpp;
    for (size_t i = 0; i < cppCands.size(); i++)
        if (pathExists(cppCands[i])) { escCpp = cppCands[i]; break; }
    if (escCpp.empty())
    {
        printf("找不到 esc.cpp（要跟 esc.exe 放在同一个目录里）\n");
        printf("  GitHub 发布包 zip 里已经带了 esc.cpp，把它放到 esc.exe 旁边即可\n");
        return 1;
    }
#ifdef _WIN32
    {
        // 变成绝对路径：生成的 cpp 在别的目录，相对 include 会找不到
        char full[4096];
        if (_fullpath(full, escCpp.c_str(), 4096)) escCpp = std::string(full);
    }
#endif
    for (size_t i = 0; i < escCpp.size(); i++)
        if (escCpp[i] == '\\') escCpp[i] = '/';

    // 找 g++：优先磁盘上确实存在的绝对路径，最后才靠 PATH
    std::vector<std::string> gxxCands;
    gxxCands.push_back("D:/Program Files/mingw64/bin/g++.exe");
    gxxCands.push_back("C:/mingw64/bin/g++.exe");
    gxxCands.push_back("C:/Program Files/mingw64/bin/g++.exe");
    gxxCands.push_back("C:/msys64/mingw64/bin/g++.exe");
    std::string gxx;
    for (size_t i = 0; i < gxxCands.size(); i++)
        if (pathExists(gxxCands[i])) { gxx = gxxCands[i]; break; }
    if (gxx.empty()) gxx = "g++";

    // 输出名：默认跟脚本同名 .exe
    std::string outExe;
    if (argc >= 4) outExe = argv[3];
    else
    {
        outExe = scriptPath;
        size_t dot = outExe.find_last_of('.');
        size_t sep = outExe.find_last_of("\\/");
        if (dot != std::string::npos && (sep == std::string::npos || dot > sep))
            outExe = outExe.substr(0, dot);
        outExe += ".exe";
    }

    // 读脚本，生成一个把脚本文本嵌进去的 cpp
    std::string src = readFile(scriptPath.c_str());
    std::string genPath = outExe + ".gen.cpp";

    // 把脚本 import 的 .esc 库也收进来：exe 目录不带 lib\ 也能跑
    std::map<std::string, std::string> libs;
    collectLibImports(scriptPath, libs, 0);
    if (!libs.empty())
    {
        printf("嵌入库: %d 个\n", (int)libs.size());
        for (auto &kv : libs) printf("  - %s\n", kv.first.c_str());
    }

    // 增量：源文件 + 依赖库 + 编译器路径都没变、exe 还在 → 直接跳过 g++
    std::string stamp = bcHex64(bcHash64(src + "|" + gxx + "|" + escCpp + "|" + outExe));
    for (auto &kv : libs) stamp += ":" + bcHex64(bcHash64(kv.first + "|" + kv.second));
    std::string stampFile = outExe + ".escbuild";
    {
        std::ifstream sf(ioPath(stampFile).c_str(), std::ios::binary);
        std::string got;
        if (sf) got.assign((std::istreambuf_iterator<char>(sf)), std::istreambuf_iterator<char>());
        while (!got.empty() && (got.back() == '\r' || got.back() == '\n' || got.back() == ' ')) got.pop_back();
        if (!got.empty() && got == stamp && pathExists(outExe))
        {
            printf("源文件没变，跳过编译：%s\n", outExe.c_str());
            return 0;
        }
    }

    // 选一个所有内容里都没出现过的 raw string 分隔符
    std::string delim = "ESCEMB";
    for (;;)
    {
        bool clash = src.find(")" + delim + "\"") != std::string::npos;
        if (!clash)
            for (auto &kv : libs)
                if (kv.second.find(")" + delim + "\"") != std::string::npos) { clash = true; break; }
        if (!clash) break;
        delim += "X";
    }

    {
        std::ofstream out(ioPath(genPath).c_str(), std::ios::binary);
        if (!out)
        {
            printf("写不了临时文件: %s\n", genPath.c_str());
            return 1;
        }
        out << "#define ESC_EMBED_SCRIPT R\"" << delim << "(\n";
        out << src;
        out << "\n)" << delim << "\"\n";
        out << "#define ESC_EMBED_LIBS 1\n";
        out << "const char *g_embedLibs[][2] = {\n";
        for (auto &kv : libs)
            out << "{\"" << kv.first << "\", R\"" << delim << "(\n"
                << kv.second << "\n)" << delim << "\"},\n";
        out << "{nullptr, nullptr}\n};\n";
        out << "#include \"" << escCpp << "\"\n";
    }

    // cmd 里路径用反斜杠才不会被当成开关
    std::string gxxCmd = gxx, outCmd = outExe, genCmd = genPath;
    for (size_t i = 0; i < gxxCmd.size(); i++) if (gxxCmd[i] == '/') gxxCmd[i] = '\\';
    for (size_t i = 0; i < outCmd.size(); i++) if (outCmd[i] == '/') outCmd[i] = '\\';
    for (size_t i = 0; i < genCmd.size(); i++) if (genCmd[i] == '/') genCmd[i] = '\\';

    // 图标资源：exe 旁边有 esc.res.o 就一起链进去，没有就算了
    std::string resObj = exeDirPath() + "esc.res.o";
    std::string resArg;
    if (pathExists(resObj))
    {
        std::string r = resObj;
        for (size_t i = 0; i < r.size(); i++) if (r[i] == '/') r[i] = '\\';
        resArg = " \"" + r + "\"";
    }

    // 注意 cmd 的怪癖：/c 后整条命令的首尾要再包一层引号，否则路径里的空格会把它拆开
    // 三个 -static* 不能省，少了打出来的 exe 换台机器就缺 libstdc++-6.dll
    std::string cmd = "\"\"" + gxxCmd + "\" -std=c++17 -O2 -static -static-libgcc -static-libstdc++ -Wl,--stack,33554432 -o \"" + outCmd + "\" \"" + genCmd + "\"" + resArg + " -lgdi32 -luser32\"";
    printf("编译中: %s\n", cmd.c_str());
    // system() 走的是 ANSI 代码页，中文路径要先转一次，否则 g++ 找不到文件
    int rc = std::system(ioPath(cmd).c_str());
    std::remove(ioPath(genPath).c_str());

    if (rc != 0)
    {
        printf("编译失败（返回码 %d）\n", rc);
        std::remove(ioPath(stampFile).c_str());   // 失败别留记录，下次照样重编
        printf("  --build 是现编 exe，需要两样东西：\n");
        printf("    1) esc.cpp 和 esc.exe 放同一个目录（发布 zip 里已经带了）\n");
        printf("    2) MinGW-w64 的 g++ 在 PATH 里（或装在 D:/Program Files/mingw64）\n");
        printf("  不想装编译器就别用 --build，直接 esc 脚本.esc 跑\n");
        return 1;
    }
    {
        std::ofstream sf(ioPath(stampFile).c_str(), std::ios::binary | std::ios::trunc);
        if (sf) sf << stamp << "\n";
    }
    printf("已生成: %s\n", outExe.c_str());
    return 0;
}

// ---------- --doc：把源码里的 class / struct / enum / func 连同上方 // 注释导成 markdown ----------
static std::vector<std::string> readLinesOf(const std::string &path);   // 定义在下面（--fmt 那一节）

// wasm playground：源码来自内存，用伪路径 mem://playground.esc 走通「读文件」这条接口；
// 打印给人看的时候把前缀摘掉，不要露出 mem://
static std::string displayPath(const std::string &p)
{
    if (p.rfind("mem://", 0) == 0) return p.substr(6);
    return p;
}

static std::string nowStampOf()
{
    std::time_t tt = std::time(nullptr);
    std::tm lt;
#ifdef _WIN32
    localtime_s(&lt, &tt);
#else
    localtime_r(&tt, &lt);
#endif
    char buf[32];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
    return std::string(buf);
}

static int docCommand(const std::string &file)
{
    std::vector<std::string> lines = readLinesOf(file);
    if (lines.empty())
    {
        printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), file.c_str());
        return 1;
    }
    printf("# %s\n", displayPath(file).c_str());
    std::string doc;        // 紧贴声明的连续 // 注释
    std::string curClass;
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::string raw = lines[i];
        size_t p0 = 0;
        while (p0 < raw.size() && (raw[p0] == ' ' || raw[p0] == '\t')) p0++;
        std::string t = raw.substr(p0);
        if (t.empty()) { doc.clear(); continue; }
        if (t.rfind("//", 0) == 0)
        {
            std::string d = t.substr(2);
            while (!d.empty() && (d[0] == ' ' || d[0] == '/')) d.erase(d.begin());
            doc += d + "\n";
            continue;
        }
        if (p0 == 0 && t[0] == '}') curClass.clear();

        const char *kws[] = {"class ", "struct ", "enum ", "interface "};
        size_t best = std::string::npos, kwLen = 0;
        for (size_t ki = 0; ki < 4; ki++)
        {
            size_t m = t.rfind(kws[ki]);
            if (m != std::string::npos && (best == std::string::npos || m > best))
            {
                best = m;
                kwLen = strlen(kws[ki]);
            }
        }
        bool isFunc = (t.rfind("func ", 0) == 0);
        if (isFunc || best != std::string::npos)
        {
            std::string nm;
            if (isFunc)
            {
                size_t q = 5;
                while (q < t.size() && !(isalnum((unsigned char)t[q]) || t[q] == '_')) q++;
                while (q < t.size() && (isalnum((unsigned char)t[q]) || t[q] == '_')) { nm += t[q]; q++; }
            }
            else
            {
                size_t q = best + kwLen;
                while (q < t.size() && (isalnum((unsigned char)t[q]) || t[q] == '_')) { nm += t[q]; q++; }
            }
            if (nm.empty()) { doc.clear(); continue; }
            if (isFunc)
            {
                std::string full = curClass.empty() ? nm : curClass + "." + nm;
                printf("\n### `%s`\n\n", full.c_str());
            }
            else
            {
                // 单行写完的 enum / class（{ 和 } 同一行）不进「当前类」，不然下面的顶层函数会被错归进去
                bool oneLine = (t.find('{') != std::string::npos && t.find('}') != std::string::npos);
                curClass = oneLine ? std::string() : nm;
                printf("\n## `%s`\n\n", nm.c_str());
            }
            if (!doc.empty()) printf("%s\n", doc.c_str());
            printf("```esc\n%s\n```\n", raw.c_str());
            doc.clear();
            continue;
        }
        doc.clear();
    }
    printf("\n");
    return 0;
}

// ---------- --watch：文件一改就重跑，重跑走独立进程，状态永远是干净的 ----------
static long long fileStampOf(const std::string &p)
{
    struct stat st;
    if (stat(ioPath(p).c_str(), &st) != 0) return -1;
    return (long long)st.st_mtime * 1000000007LL + (long long)st.st_size;
}

static int watchRun(const std::string &self, const std::string &file)
{
    if (fileStampOf(file) < 0)
    {
        printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), file.c_str());
        return 1;
    }
    std::string cmd = "\"" + self + "\" \"" + file + "\"";
    long long last = -1;
    while (true)
    {
        printf("\n=== [watch] 运行 %s @ %s ===\n", file.c_str(), nowStampOf().c_str());
        fflush(stdout);
#ifdef _WIN32
        // 走 _spawnvp 而不是 system：system 会经 cmd，路径里的引号会被 cmd 当语法报错
        const char *av[3];
        av[0] = self.c_str();
        av[1] = file.c_str();
        av[2] = nullptr;
        int rc = (int)_spawnvp(_P_WAIT, self.c_str(), av);
#else
        int rc = system(cmd.c_str());
#endif
        if (rc != 0) printf("[watch] 退出码 %d\n", rc);
        printf("[watch] 等待文件变化（Ctrl+C 退出）\n");
        fflush(stdout);
        last = fileStampOf(file);
        while (true)
        {
            escSleepMs(400);
            long long now2 = fileStampOf(file);
            if (now2 < 0) continue;                    // 编辑器中保存瞬间可能读不到，等下一轮
            if (now2 == last) continue;
            escSleepMs(150);   // 等写盘落定
            long long again = fileStampOf(file);
            if (again == now2) break;
            last = again;
        }
    }
    return 0;
}

// ---------- esc test：扫 test_*.esc / *_test.esc，逐个跑，汇总结果 ----------
static bool isEscFileName(const std::string &n)
{
    return n.size() > 4 && n.compare(n.size() - 4, 4, ".esc") == 0;
}
static bool isTestFileName(const std::string &n)
{
    if (!isEscFileName(n)) return false;
    if (n.rfind("test_", 0) == 0) return true;
    return n.size() > 9 && n.compare(n.size() - 9, 9, "_test.esc") == 0;
}
// 约定：*_error.esc 是负例，必须跑失败才算通过
static bool isErrorCaseName(const std::string &n)
{
    return n.size() > 10 && n.compare(n.size() - 10, 10, "_error.esc") == 0;
}

// wantAll=true：目录里所有 .esc 都算测试；false：只要 test_*.esc / *_test.esc
static void collectTestFiles(const std::string &dir, std::vector<std::string> &out, int depth, bool wantAll)
{
    if (depth > 6) return;
    std::vector<std::string> fs, ds;
    listDirNames(dir, fs, ds);
    for (size_t i = 0; i < fs.size(); i++)
    {
        if (wantAll ? isEscFileName(fs[i]) : isTestFileName(fs[i])) out.push_back(dir + "/" + fs[i]);
    }
    for (size_t i = 0; i < ds.size(); i++)
    {
        const std::string &d = ds[i];
        if (d == ".git" || d == "dist" || d == "_run" || d == "node_modules" ||
            d == ".esc_cache" || d == "wasm" || d == "docs" || d == "installer" || d == "_probe")
            continue;
        if (!d.empty() && d[0] == '_') continue;   // _mods 这类辅助目录不单独跑
        collectTestFiles(dir + "/" + d, out, depth + 1, wantAll);
    }
}

static int testRun(const std::string &self, std::vector<std::string> targets)
{
    std::vector<std::string> files;
    bool implicit = targets.empty();
    if (implicit)
    {
        // 先看 test/ 目录；没有再扫当前目录的 test_*.esc
        if (isDirPath("test")) { targets.push_back("test"); }
        else targets.push_back(".");
    }
    for (size_t i = 0; i < targets.size(); i++)
    {
        bool all = !implicit || targets[i] != ".";
        if (isDirPath(targets[i])) collectTestFiles(targets[i], files, 0, all);
        else files.push_back(targets[i]);
    }
    if (files.empty())
    {
        printf("%s", trMsg("no test files found (test_*.esc / *_test.esc)\n", "没找到测试文件（test_*.esc / *_test.esc）\n"));
        return 1;
    }

    printf(trMsg("run %d test files\n", "共 %d 个测试文件\n"), (int)files.size());
    int pass = 0, fail = 0;
    std::vector<std::string> failed;
    for (size_t i = 0; i < files.size(); i++)
    {
        const std::string &f = files[i];
        bool neg = isErrorCaseName(f);
        auto t0 = std::chrono::steady_clock::now();   // 别用 clock()：WASI 没有进程时钟，wasm 链不过
        int code = -1;
        // 工作目录切到脚本所在目录（和 run_all.ps1 一致：用例里的相对路径按 test/ 解析）
        std::string wd = dirOfPath(f);
        std::string base = pathBaseName(f);
#ifdef _WIN32
        std::string cmd = "cd /d \"" + wd + "\" && \"" + self + "\" \"" + base + "\"";
#else
        std::string cmd = "cd \"" + wd + "\" && \"" + self + "\" \"" + base + "\"";
#endif
        std::string out = runCapture(cmd, code);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        // 判定口径和 run_all.ps1 一致：正常用例看有没有「独立的错误行」，
        // 负例必须真的报错。脚本自己 catch 后打印的 "caught: line ..: error: .." 不算。
        bool hasErr = false;
        {
            size_t ps = 0;
            while (ps <= out.size())
            {
                size_t pe = out.find('\n', ps);
                std::string ln = out.substr(ps, (pe == std::string::npos ? out.size() : pe) - ps);
                size_t b = ln.find_first_not_of(" \t\r");
                if (b != std::string::npos)
                {
                    std::string t = ln.substr(b);
                    if (t.rfind("error:", 0) == 0) hasErr = true;
                    else if (t.rfind("line ", 0) == 0)
                    {
                        size_t c1 = t.find(':');
                        size_t c2 = (c1 == std::string::npos) ? std::string::npos : t.find(':', c1 + 1);
                        if (c2 != std::string::npos && t.compare(c2, 8, ": error:") == 0) hasErr = true;
                    }
                }
                if (pe == std::string::npos) break;
                ps = pe + 1;
            }
        }
        bool ok = neg ? hasErr : !hasErr;
        printf("[%d/%d] %-42s %s  (%.0f ms)\n", (int)i + 1, (int)files.size(), f.c_str(),
               ok ? "PASS" : "FAIL", ms);
        if (!ok)
        {
            fail++;
            failed.push_back(f);
            // 失败时把现场摆出来，最多 1200 字
            std::string show = out.size() > 1200 ? out.substr(0, 1200) + "\n  ...(truncated)" : out;
            if (!show.empty()) printf("%s\n", show.c_str());
        }
        else pass++;
        fflush(stdout);
    }

    printf("\n%s %d passed, %d failed, %d total\n",
           fail ? "FAIL" : "OK", pass, fail, (int)files.size());
    if (!failed.empty())
    {
        printf("failed:\n");
        for (size_t i = 0; i < failed.size(); i++) printf("  - %s\n", failed[i].c_str());
    }
    return fail ? 1 : 0;
}

// ---------- --fmt / --lint：只按行处理，不改语义 ----------
static std::vector<std::string> readLinesOf(const std::string &path)
{
    std::vector<std::string> out;
    std::string src;
#ifdef ESC_WASM
    // 浏览器里没有文件系统：前端把源码写进 wasm 内存，用伪路径 mem:// 指过来，
    // 于是 --doc / --fmt / --lint 在 playground 里能完整复用命令行那一套
    if (path.rfind("mem://", 0) == 0) src = g_wasmSrc ? g_wasmSrc : "";
    else if (!loadSourceFile(path, src)) return out;
#else
    if (!loadSourceFile(path, src)) return out;
#endif
    std::string cur;
    for (char c : src)
    {
        if (c == '\n')
        {
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            out.push_back(cur);
            cur.clear();
        }
        else cur += c;
    }
    if (!cur.empty())
    {
        if (cur.back() == '\r') cur.pop_back();
        out.push_back(cur);
    }
    return out;
}

// 保守格式化：行尾空白、TAB 缩进、连续空行、CRLF、文件末尾换行
// 一行里的「# 注释」拆出来（# 在字符串里不算注释）
static void splitCodeComment(const std::string &l, std::string &code, std::string &cmt)
{
    code = l;
    cmt.clear();
    bool inStr = false;
    char q = 0;
    for (size_t i = 0; i < l.size(); i++)
    {
        char c = l[i];
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) inStr = false;
            continue;
        }
        if (c == '"' || c == '\'') { inStr = true; q = c; continue; }
        if (c == '#') { code = l.substr(0, i); cmt = l.substr(i); return; }
        if (c == '/' && i + 1 < l.size() && l[i + 1] == '/')
        {
            code = l.substr(0, i);
            cmt = l.substr(i);
            return;
        }
    }
}

// --fmt 会统一空格的运算符：只挑「两边加空格一定不改变含义」的那些。
// 故意不碰 + - * / % < >（负号 / 指针 / 泛型 f<T> 都会歧义）和 => <=> =~（各自有语义）
static bool isFmtOp(const std::string &t)
{
    static const char *ops[] = {"**=", "<<=", ">>=", "==", "!=", "<=", ">=",
                                "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=",
                                "&&", "||", "??", "->", "=", nullptr};
    for (int i = 0; ops[i]; i++)
        if (t == ops[i]) return true;
    return false;
}

// 代码段的空格规范化：逗号后一个空格、上面那些运算符两边各一个空格、'{' 前一个空格。
// 字符串/字符字面量原样带走，所以不会动到文本内容。
static std::string fmtTidyCode(const std::string &code)
{
    std::string out;
    size_t i = 0;
    int inBracket = 0;   // [] 里面：切片的冒号不加空格
    auto isOpChar = [](char c) { return strchr("=!<>+-*/%&|^?", c) != nullptr; };
    while (i < code.size())
    {
        char c = code[i];
        if (c == '"' || c == '\'')
        {
            size_t j = i + 1;
            while (j < code.size())
            {
                if (code[j] == '\\') { j += 2; continue; }
                if (code[j] == c) { j++; break; }
                j++;
            }
            out += code.substr(i, j - i);
            i = j;
            continue;
        }
        if (c == '=' && i > 0 && code[i - 1] == '.')
        {
            out += c;   // 0..=5 / 0.. 这类区间运算符里的等号，别拆成「.. =」
            i++;
            continue;
        }
        if (isOpChar(c))
        {
            std::string op;
            for (size_t len = 3; len >= 1; len--)
            {
                if (i + len > code.size()) continue;
                std::string t = code.substr(i, len);
                if (!isFmtOp(t)) continue;
                if (t == "<=" && i + 2 < code.size() && code[i + 2] == '>') continue;   // <=>
                if (t == "=" && i + 1 < code.size() && (code[i + 1] == '>' || code[i + 1] == '~')) continue;   // => =~
                op = t;
                break;
            }
            if (op.empty()) { out += c; i++; continue; }
            while (!out.empty() && out.back() == ' ') out.pop_back();
            char prev = out.empty() ? '\0' : out.back();
            if (!out.empty() && prev != '(' && prev != '[' && prev != '{' && prev != ',' && !isOpChar(prev))
                out += ' ';
            out += op;
            i += op.size();
            while (i < code.size() && code[i] == ' ') i++;
            if (i < code.size() && code[i] != ')' && code[i] != ']' && code[i] != '}' && code[i] != ',')
                out += ' ';
            continue;
        }
        if (c == ',')
        {
            out += ',';
            i++;
            while (i < code.size() && code[i] == ' ') i++;
            if (i < code.size() && code[i] != ')' && code[i] != ']' && code[i] != '}')
                out += ' ';
            continue;
        }
        if (c == ':')
        {
            // 区间步长 0..10:2 / 0..10:-1：冒号两侧都是数字，紧凑着写
            char pch = out.empty() ? '\0' : out.back();
            size_t j = i + 1;
            if (inBracket == 0 && isdigit((unsigned char)pch))
            {
                while (j < code.size() && code[j] == ' ') j++;
                if (j < code.size() && (isdigit((unsigned char)code[j]) || code[j] == '-'))
                {
                    out += ':';
                    i = j;
                    continue;
                }
            }
            if (i + 1 < code.size() && code[i + 1] == '=') { out += ":="; i += 2; continue; }
            // 字典 {"a":1} / ["a":1]、三元 a ? b : c 后面补一个空格；
            // 切片 a[1:3]、a[st:en] 和块头 if x: 不动。方括号里只有字符串键才补空格
            // （["x": 1] 是字典，a[st:en] 是切片，靠前面的引号区分）
            const bool strKeyInBracket = (inBracket > 0 && !out.empty() &&
                                          (out.back() == '"' || out.back() == '\''));
            out += ':';
            i++;
            while (i < code.size() && code[i] == ' ') i++;
            if (i < code.size() && (inBracket == 0 || strKeyInBracket) && code[i] != '\n') out += ' ';
            continue;
        }
        if (c == '[') { inBracket++; out += c; i++; continue; }
        if (c == ']') { if (inBracket > 0) inBracket--; out += c; i++; continue; }
        if (c == '{')
        {
            char prev = out.empty() ? '\0' : out.back();
            if (!out.empty() && prev != ' ' && prev != '(' && prev != '[' && prev != '{')
                out += ' ';
            out += '{';
            i++;
            continue;
        }
        out += c;
        i++;
    }
    return out;
}

// 一行的「代码骨架」：注释去掉、字符串/字符字面量压成一个 Z（只看结构、不看内容）
static std::string fmtCodeShape(const std::string &line, bool &inBlock)
{
    std::string out;
    bool inStr = false;
    char q = 0;
    for (size_t i = 0; i < line.size(); i++)
    {
        char c = line[i];
        if (inBlock)
        {
            if (c == '*' && i + 1 < line.size() && line[i + 1] == '/') { inBlock = false; i++; }
            continue;
        }
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) { inStr = false; out += 'Z'; }
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '*') { inBlock = true; i++; continue; }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '#') break;
        if (c == '"' || c == '\'') { inStr = true; q = c; out += 'Z'; continue; }
        out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
    return out;
}

// 一行里代码部分的 { } 个数（跳过字符串、字符、// 与 # 行注释、/* */ 块注释）
static void fmtScanBraces(const std::string &line, bool &inBlock, int &opens, int &closes)
{
    opens = closes = 0;
    bool inStr = false;
    char q = 0;
    for (size_t i = 0; i < line.size(); i++)
    {
        char c = line[i];
        if (inBlock)
        {
            if (c == '*' && i + 1 < line.size() && line[i + 1] == '/') { inBlock = false; i++; }
            continue;
        }
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) inStr = false;
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '*') { inBlock = true; i++; continue; }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '#') break;
        if (c == '"' || c == '\'') { inStr = true; q = c; continue; }
        if (c == '{') opens++;
        else if (c == '}') closes++;
    }
}

// 文本层面的「块头行」判定：行首第一个词是块头词、且整行以 ':' 收尾（冒号后面还有内容的是单行块，不算）。
// case / default / switch / match 也算：它们不靠缩进分层，但格式化时给它们的体缩进一层是纯视觉的、不改语义。
static bool fmtIsBlockHeadLine(const std::string &code)
{
    if (code.empty()) return false;
    std::string w;
    for (size_t i = 0; i < code.size(); i++)
    {
        char c = code[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') w += c;
        else break;
    }
    static const char *KW[] = {"if", "elif", "else", "while", "until", "for", "foreach", "do",
                               "try", "catch", "finally", "func", "class", "struct", "enum",
                               "switch", "case", "default", "match", nullptr};
    bool isKw = false;
    for (int k = 0; KW[k]; k++)
        if (w == KW[k]) { isKw = true; break; }
    if (!isKw) return false;
    if (code.back() == ':') return true;
    // do / else / try / finally 后面可以不带冒号，直接下一行缩进当体（`do {` 这种花括号体不算）
    return code.size() == w.size();
}

static std::string fmtLines(const std::vector<std::string> &lines)
{
    std::string out;
    int blank = 0;
    int depth = 0;                     // 花括号层级
    std::vector<int> indStack{0};      // 缩进块的层级：存每层的原始行首宽度
    int prevInd = 0;                   // 上一行（非空、非纯注释）的行首宽度
    bool prevHead = false;             // 上一行是「块头 + 冒号」吗
    bool inBlock = false;              // 块注释跨行状态（原本就在注释里的行不重排缩进）
    bool inTriple = false;             // """ 多行字符串跨行状态：里面的内容一个字符都不动
    for (const auto &l0 : lines)
    {
        std::string l = l0;
        // """ 里的行原样输出（缩进、空格都是字符串内容的一部分）
        {
            int q3 = 0;
            size_t pq = 0;
            while ((pq = l0.find("\"\"\"", pq)) != std::string::npos) { q3++; pq += 3; }
            if (inTriple)
            {
                out += l0 + "\n";
                if (q3 % 2 == 1) inTriple = false;
                continue;
            }
            if (q3 % 2 == 1) inTriple = true;   // 本行开始一段 """，下一行起原样
        }
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t')) l.pop_back();
        std::string led, body;
        size_t i = 0;
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t'))
        {
            led += (l[i] == '\t' ? "    " : " ");   // TAB 一律按 4 空格
            i++;
        }
        body = l.substr(i);
        if (body.empty()) { blank++; if (blank >= 2) continue; out += "\n"; continue; }
        blank = 0;
        int origInd = (int)led.size();
        int opens = 0, closes = 0;
        bool wasInBlock = inBlock;
        fmtScanBraces(body, inBlock, opens, closes);
        // 代码部分统一空格，注释原样留着（和代码之间固定两个空格）
        std::string code, cmt;
        splitCodeComment(body, code, cmt);
        while (!code.empty() && code.back() == ' ') code.pop_back();
        size_t k = 0;
        while (k < code.size() && (code[k] == ' ' || code[k] == '\t')) k++;
        bool startsClose = (k < code.size() && code[k] == '}');
        if (!wasInBlock)
        {
            // 缩进块栈：先退回到本行所在的层，再看「上一行块头 + 本行更深」要不要新开一层
            while (indStack.size() > 1 && origInd < indStack.back()) indStack.pop_back();
            if (prevHead && origInd > prevInd) indStack.push_back(origInd);
            int show = depth - (startsClose ? 1 : 0) + (int)indStack.size() - 1;
            if (show < 0) show = 0;
            led.assign((size_t)show * 4, ' ');
        }
        depth += opens - closes;
        if (depth < 0) depth = 0;
        code = fmtTidyCode(code);
        if (code.empty() && !cmt.empty())
        {
            out += led + cmt + "\n";             // 整行只有注释：别在前面塞两个空格
            continue;                            // 注释行不参与结构判断
        }
        if (cmt.empty()) out += led + code + "\n";
        else out += led + code + "  " + cmt + "\n";
        if (!wasInBlock)
        {
            prevInd = origInd;
            prevHead = fmtIsBlockHeadLine(code);
        }
    }
    while (out.size() >= 2 && out[out.size() - 1] == '\n' && out[out.size() - 2] == '\n')
        out.pop_back();                              // 末尾最多留一个换行
    return out;
}

// lint 用的块头判定：只算真正靠缩进分层的块（case / default / switch / match 不吃缩进，不提示）
static bool lintBlockHead(const std::string &code)
{
    if (code.empty() || code.back() != ':') return false;
    std::string w;
    for (size_t i = 0; i < code.size(); i++)
    {
        char c = code[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') w += c;
        else break;
    }
    static const char *KW[] = {"if", "elif", "else", "while", "until", "for", "foreach", "do",
                               "try", "catch", "finally", "func", "class", "struct", "enum", nullptr};
    for (int k = 0; KW[k]; k++)
        if (w == KW[k]) return true;
    return false;
}

static int doLint(const std::string &path)
{
    std::vector<std::string> lines = readLinesOf(path);
    std::string raw;
#ifdef ESC_WASM
    // playground 里没有文件：mem:// 伪路径的「文件内容」就是前端塞进来的源码
    bool canRead = path.rfind("mem://", 0) == 0 ? true : loadSourceFile(path, raw);
    if (path.rfind("mem://", 0) == 0) raw = g_wasmSrc ? g_wasmSrc : "";
#else
    bool canRead = loadSourceFile(path, raw);
#endif
    if (!canRead)
    {
        printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), path.c_str());
        return 1;
    }

    int issues = 0, errs = 0, fixes = 0;
    auto say = [&](int ln, const char *lv, const std::string &m)
    {
        printf("%s:%d: %s %s\n", displayPath(path).c_str(), ln, lv, m.c_str());
        issues++;
        if (lv[0] == 'E') errs++;
        else if (lv[0] == 'F') fixes++;
    };

    if (!raw.empty() && (unsigned char)raw[0] == 0xEF &&
        raw.size() > 2 && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
        say(1, "F", "文件带 UTF-8 BOM，去掉更省事（--fmt 会处理）");
    if (raw.find("\r\n") != std::string::npos)
        say(1, "F", "CRLF 换行（--fmt 会统一成 LF）");
    if (!raw.empty() && raw.back() != '\n')
        say((int)lines.size(), "F", "文件末尾没有换行");

    int blankRun = 0;
    int prevInd = -1;            // 上一行（非空、非纯注释）的行首宽度
    bool prevHead = false;       // 上一行是「吃缩进的块头 + 冒号」吗
    int prevHeadLine = 0;
    for (size_t i = 0; i < lines.size(); i++)
    {
        int no = (int)i + 1;
        const std::string &l = lines[i];
        if (l.find_first_not_of(" \t") == std::string::npos)
        {
            blankRun++;
            if (blankRun >= 3) say(no, "F", "连续空行太多（--fmt 会压成一行）");
            continue;
        }
        blankRun = 0;

        std::string trimmed = l;
        while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t')) trimmed.pop_back();
        if (trimmed.size() != l.size()) say(no, "F", "行尾多余空白");

        if (l.find('\t') != std::string::npos) say(no, "F", "TAB 缩进（--fmt 会换成 4 空格）");
        if (utf8Len(l) > 100) say(no, "W", "这行超过 100 个字符");

        // 注释里的东西不算
        std::string code = l;
        for (size_t c = 0; c < code.size(); c++)
        {
            if (code[c] == '#') { code = code.substr(0, c); break; }
            if (code[c] == '"' || code[c] == '\'')
            {
                char q = code[c];
                for (size_t k = c + 1; k < code.size(); k++)
                {
                    if (code[k] == '\\') { k++; continue; }
                    if (code[k] == q) { c = k; break; }
                }
            }
        }
        if (code.find("else if") != std::string::npos) say(no, "W", "else if 能跑，风格上更常用 elif");

        // ---- 缩进块体检（和 --fmt 配套）----
        int ind = 0;
        for (size_t q2 = 0; q2 < l.size() && (l[q2] == ' ' || l[q2] == '\t'); q2++)
            ind += (l[q2] == '\t' ? 4 : 1);
        if (prevHead && ind <= prevInd)
            say(prevHeadLine, "E", "':' 后面应该是一个缩进块（下一行缩进没加深，运行会报错）");
        if (ind % 4 != 0)
            say(no, "W", "缩进宽度 " + std::to_string(ind) + " 不是 4 的倍数（--fmt 会按每层 4 空格重排）");
        {
            std::string c2 = code;
            while (!c2.empty() && (c2.back() == ' ' || c2.back() == '\t')) c2.pop_back();
            size_t b2 = 0;
            while (b2 < c2.size() && (c2[b2] == ' ' || c2[b2] == '\t')) b2++;
            c2 = c2.substr(b2);
            prevHead = lintBlockHead(c2);
            prevHeadLine = no;
            prevInd = ind;
        }
    }

    if (issues == 0) printf("lint OK: %s（%d 行）\n", displayPath(path).c_str(), (int)lines.size());
    else printf("lint: %d 个问题（%d 个必须改，%d 个可自动修）\n", issues, errs, fixes);
    return errs ? 1 : 0;
}

static const char *ESC_VERSION = "0.65.1";

static void printUsage()
{
    printf("EasyScript %s  ·  脚本解释器\n\n", ESC_VERSION);
    printf("用法:\n");
    printf("  esc <脚本.esc> [参数...]            运行脚本（脚本里可读 args / argc）\n");
    printf("  esc                                不带参数：交互模式（一行一条语句，exit 退出）\n");
    printf("  esc --pack  <脚本.esc> [输出.exe]   复制解释器 + 追加字节码，不需要编译器（毫秒级）\n");
    printf("  esc --bc    <脚本.esc> [输出.escb]  只编字节码，用 esc xxx.escb 跑（跳过词法分析）\n");
    printf("  esc --build <脚本.esc> [输出.exe]   把脚本和它 import 的库打包成独立 exe（需要 g++）\n");
    printf("  esc --check <脚本.esc>             只查语法（括号/关键字/结构），不执行、不查未定义变量\n");
    printf("  esc --diagnose <脚本.esc>          只查语法，把问题以 JSON 打出来（VS Code 扩展用）\n");
    printf("  esc --diagnose --run <脚本.esc>    再真跑一遍（不写盘/不开窗/不读输入，最多 3 秒），运行期错误一并进 JSON\n");
    printf("  esc --lint <脚本.esc>              按行查风格问题（TAB、行尾空白、缩进块没加深、缩进不是 4 的倍数 ...）\n");
    printf("  esc --fmt <脚本.esc> [--write]     格式化输出到屏幕；加 --write 原地重写\n");
    printf("  esc --fmt <脚本.esc> --verify      只判断是否已格式化（没格式化退出码 1，CI 里用）\n");
    printf("  esc --doc <脚本.esc>               把源码里的 class / struct / enum / func 连同上方的 // 注释导成 markdown\n");
    printf("  esc --watch <脚本.esc>             文件一改就重跑（每次起独立进程，状态不会串）\n");
    printf("  esc test [目录/文件...]            跑测试：默认扫 test/，test_*.esc、*_test.esc 为用例，*_error.esc 是负例\n");
    printf("  esc --stop-on-error <脚本.esc>     第一条错就停（默认是把错收齐再汇总）\n");
    printf("  esc --continue-on-error <脚本.esc> 兼容旧写法，等同默认行为\n");
    printf("  esc --trace <脚本.esc>             每条语句执行前打印它的行列位置\n");
    printf("  esc --debug <脚本.esc> [--break 行] 断点调试：--break 12,20 预置断点，进去后 h 看命令\n");
    printf("  esc --time <脚本.esc>              跑完打印总耗时（毫秒）\n");
    printf("  esc --errorlang ZH-CN <脚本.esc>   错误消息用中文（默认 EN-US；编辑器里由 esc.errorLang 控制）\n");
    printf("  esc --profile <脚本.esc>           跑完按函数打印耗时表（self / total / 调用次数 / 占比）\n\n");
    printf("包管理（包放在 ~/.esc/pkg/，脚本里 import \"pkg:名字\" 用）:\n");
    printf("  esc --add <owner/repo[@tag]>       从 GitHub 装一个包装到 ~/.esc/pkg/（不写 @tag 就是 latest）\n");
    printf("  esc --pkg list                     列出已装的包\n");
    printf("  esc --pkg search <kw>              在包索引里搜（第一次自动下载索引，ESC_PKG_INDEX 可换索引地址）\n");
    printf("  esc --pkg update                   强制刷新包索引\n");
    printf("  esc --pkg outdated                 查哪些 latest 包有新提交（对比本地记的 sha）\n");
    printf("  esc --pkg upgrade [名字]           把 latest 包重装成最新（固定 tag 的不动）\n");
    printf("  esc --pkg remove <名字>[@版本]      卸载\n\n");
    printf("  esc -v | --version                 显示版本\n");
    printf("  esc -h | --help                    显示本帮助\n\n");
    printf("退出码: 0 正常 · 1 有错误被收集 · 2 参数/文件错误（--stop-on-error 时的首错）· n 脚本 exit(n)\n");
}

// ---------- 交互模式的两个小工具 ----------
// 括号/引号/注释还没闭合，或者最后一行以 ':' 结尾 → 这条语句还没写完，继续收行
static bool needMoreInput(const std::string &txt)
{
    int depth = 0;
    bool inStr = false, inCom = false;
    char q = 0;
    for (size_t i = 0; i < txt.size(); i++)
    {
        char c = txt[i];
        if (inCom) { if (c == '\n') inCom = false; continue; }
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) inStr = false;
            continue;
        }
        if (c == '#') { inCom = true; continue; }
        if (c == '"' || c == '\'') { inStr = true; q = c; continue; }
        if (c == '{' || c == '(' || c == '[') depth++;
        else if (c == '}' || c == ')' || c == ']') depth--;
    }
    if (depth > 0 || inStr) return true;
    size_t e = txt.find_last_not_of(" \t\r\n");
    return e != std::string::npos && txt[e] == ':';
}

// :help / :funcs 的实现（:load 在 main 里直接读文件交给 replExec）
static void replMetaHelp()
{
    printf("\n  :help         这条帮助\n");
    printf("  :funcs        列出已定义的函数（def / func 都算）\n");
    printf("  :load 文件    执行一个 .esc 文件（相对当前目录，可写绝对路径）\n");
    printf("  :clear        清屏\n");
    printf("  :history [n]  看最近 n 条历史（默认 20），存在 ~/.esc_history\n");
    printf("  :!n           重放第 n 条历史\n");
    printf("  :version      版本号\n");
    printf("  :quit         退出（和 exit 一样）\n\n");
    printf("  其余输入按脚本语句执行：一行一条，括号/花括号没闭合或行尾是 ':' 会自动续行，空行收块。\n\n");
}

static void replListFuncs()
{
    int n = 0;
    for (size_t i = 0; i < funcs.size(); i++)
    {
        const FuncDef &fd = funcs[i];
        if (fd.name.rfind("__limit", 0) == 0) continue;      // limit 内部录的匿名函数不列出来
        if (isBuiltinName(fd.name)) continue;                // 内建也注册在 funcs 里，这里只列用户写的
        if (fd.name == "toString") continue;                  // REPL 内部注册的打印辅助
        std::string sig = fd.name + "(";
        for (size_t k = 0; k < fd.params.size(); k++)
        {
            if (k) sig += ", ";
            sig += fd.params[k].second;
        }
        sig += ")";
        printf("  %s\n", sig.c_str());
        n++;
    }
    if (n == 0) printf("  （还没有函数：def f(x) = x*x 定义一个试试）\n");
}

// 执行一条（可能多行的）输入；纯表达式会把结果直接回显，省得每次敲 print
static void replExec(const std::string &code)
{
    Lexer probe(code);
    Token t0 = probe.nextToken();
    bool stmtHead = false;
    switch (t0.type)
    {
        case TOK_PRINT: case TOK_IF: case TOK_ELIF: case TOK_ELSE: case TOK_WHILE: case TOK_UNTIL:
        case TOK_DO: case TOK_FOR: case TOK_FOREACH: case TOK_SWITCH: case TOK_CASE:
        case TOK_DEFAULT: case TOK_FUNC: case TOK_RETURN: case TOK_BREAK: case TOK_CONTINUE:
        case TOK_PASS: case TOK_IMPORT: case TOK_TRY: case TOK_CATCH: case TOK_STRUCT:
        case TOK_CONST: case TOK_VAR: case TOK_LET: case TOK_INT: case TOK_FLOAT:
        case TOK_CHR: case TOK_STR: case TOK_ARRAY: case TOK_DICT: case TOK_PTR:
        case TOK_VOID: case TOK_GLOBAL: case TOK_FALLTHROUGH:
            stmtHead = true;
            break;
        default:
            break;
    }

    if (!stmtHead && t0.type == TOK_IDENT && (t0.strVal == "using" || t0.strVal == "def")) stmtHead = true;

    // `name = ...` / `name := ...` 是赋值语句，别当成表达式试跑一遍：
    // 否则表达式试探会把赋值当"完整表达式"吞掉，语句根本没执行（REPL 里 y = 5 不生效的老坑）
    if (!stmtHead && t0.type == TOK_IDENT)
    {
        size_t q = 0;
        while (q < code.size() && (code[q] == ' ' || code[q] == '\t')) q++;
        while (q < code.size() && (isalnum((unsigned char)code[q]) || code[q] == '_')) q++;
        while (q < code.size() && (code[q] == ' ' || code[q] == '\t')) q++;
        if (q < code.size())
        {
            if (code[q] == '=') stmtHead = true;
            else if (code[q] == ':' && q + 1 < code.size() && code[q + 1] == '=') stmtHead = true;
        }
    }

    if (!stmtHead && t0.type != TOK_NEWLINE && t0.type != TOK_EOF)
    {
        Lexer le(code);
        Parser pe(le);
        g_voidCall = false;              // 动作类内置（system/sleep/win*…）会把这里置 true
        g_methodCall = false;
        Variant v = pe.parseExpr();
        if (pe.current.type == TOK_NEWLINE || pe.current.type == TOK_SEMI ||
            pe.current.type == TOK_EOF)
        {
            if (v.tag != Variant::TAG_NULL && !g_voidCall && !g_methodCall)
                printf("%s\n", toStr(v).c_str());
            return;
        }
        // 不是完整表达式（例如 x = 1）：下面按整句重新执行，这次读变量没有副作用
    }

    Lexer lex(code);
    Parser p(lex);
    p.parseProgram();
}

