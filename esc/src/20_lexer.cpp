class Lexer {
public:
    std::string src;
    int mySrcId = -1;    // 在 g_srcPool 里的编号，Token 靠它回溯源码行
    int pos = 0;
    int line = 1;
    int col = 1;

    // 缩进栈 / 行首标记 / 待发 token（NEWLINE、INDENT、DEDENT）
    std::vector<int> indents{0};
    std::vector<bool> indColon{false};  // 每层缩进是怎么来的：true = 冒号块，false = {} 内的基准层
    std::vector<int> braceIndents;      // 每进一个 '{' 记下当时缩进栈深度，配对的 '}' 原样退回去
    bool prevLineColon = false;         // 上一行是「块头关键字 … 冒号」结尾（下一行可能是缩进块）
    int prevLineCol = 0;                // 上一行行首缩进
    int curLineCol = 0;                 // 本行行首缩进
    TokenType lastNonNl = TOK_NEWLINE;  // 上一个非换行 token（用来判断行尾是不是冒号）
    bool firstTokOfLine = true;         // 本行还没出过真 token
    bool firstTokBlockHead = false;     // 本行第一个 token 是 if/foreach/... 这类块头
    bool atLineStart = true;
    TokenType prevTok = TOK_NEWLINE;    // 上一次吐出去的 token（区分 a?[i] 和三元 a ? [..]）
    std::deque<Token> pending;
    int bracketDepth = 0;   // 括号内换行不算语句结束
    int braceDepth = 0;     // {} 块里不产生 INDENT / DEDENT（块内靠换行分句，不靠缩进）
    bool rawOpNext = false; // 刚读到 operator：下一个符号整串原样当一个 token
    int lineIndentCol = -1; // 行首缩进缓存：-1 表示这一行的缩进还没算（跳注释后要沿用同一个值）

    // ---------- token 录制 / 回放（while 用） ----------
    // recording 时，所有吐出去的 token 追加进 recFrames 里的每个缓冲
    // （用「追加到所有帧」而不是只追加最上层，这样外层块的录制能完整包含嵌套 while 的 token）
    bool recording = false;
    std::vector<std::vector<Token> *> recFrames;

    // 回放模式：不读 src，直接把 token 一个个吐出去（只存指针，避免每轮拷贝整个块）
    bool replayMode = false;
    size_t replayIdx = 0;
    std::vector<Token> replayTokens;
    const std::vector<Token> *replaySrc = nullptr;

    Lexer(std::string s) : src(s) { mySrcId = registerSrc(src); }

    // 位置保存/回滚：回放模式下必须回到 replayIdx 上，光改 pos 没用
    int getPos() const { return replayMode ? (int)replayIdx : pos; }
    void setPos(int p)
    {
        if (replayMode) replayIdx = (size_t)p;
        else pos = p;
    }

    // 当前 token 之后的那个 token 大概长什么样，用来决定还要不要做「调用 / 静态调用」探测：
    //   '(' '.' '<' → 确定是这三个；1 → 确定是别的字符；0 → 拿不准（走原来的完整探测）
    // 只在能确定时才给答案，判断不了就返回 0，语义上永远不回退。
    int peekSigChar() const
    {
        // 回放模式一律走原来的完整探测：回放序列是走「快路径」时另存的 token，
        // 和源缓冲里的位置不一定对得上，这里的便宜不值得冒险。
        if (replayMode) return 0;
        if (!pending.empty()) return 0;
        int p = pos;
        int n = (int)src.size();
        while (p < n)
        {
            char c = src[p];
            if (c == ' ' || c == '\t' || c == '\r') { p++; continue; }
            if (c == '\n') return 1;        // 下一步是 NEWLINE / INDENT，不可能是调用
            if (c == '#') return 1;         // 行注释
            if (c == '/' && p + 1 < n)
            {
                if (src[p + 1] == '/') return 1;
                if (src[p + 1] == '*')
                {
                    size_t e = src.find("*/", (size_t)p + 2);
                    if (e == std::string::npos) return 0;
                    p = (int)e + 2;
                    continue;
                }
            }
            if (c == '\\') return 0;        // 续行这类特殊写法交给原来的探测
            return c;
        }
        return 1;
    }

    // 完整的词法状态快照（括号深度 / 缩进 / 待发队列都得一起回滚）
    struct Snap
    {
        int pos;
        size_t replayIdx;
        int bracketDepth;
        int braceDepth;
        // 用 vector 而不是 deque：vector 默认构造不分配内存（deque 会分配 map + 一个块）。
        // 回放模式下 pending 永远是空的，这时连这次分配都省掉。
        std::vector<Token> pending;
        bool atLineStart;
        std::vector<int> indents;
        std::vector<bool> indColon;
        std::vector<int> braceIndents;
        int line;
        int col;
        bool rawOpNext;   // operator 后面等符号的状态也得能回滚，否则探测/回退会把它吃掉
        bool prevLineColon;
        int prevLineCol;
        int curLineCol;
        int lastNonNl;
        bool firstTokOfLine;
        bool firstTokBlockHead;
    };
    Snap snapshot() const
    {
        Snap s;
        s.pos = pos;
        s.replayIdx = replayIdx;
        s.bracketDepth = bracketDepth;
        s.braceDepth = braceDepth;
        s.line = line;
        s.col = col;
        s.rawOpNext = rawOpNext;
        // 回放模式（循环体 / 条件的 token 回放）不碰源缓冲：pending 恒空、indents 恒 {0}、
        // atLineStart 恒 false，所以这三样不用存，省掉每次快照的两笔内存分配
        if (!replayMode)
        {
            s.pending.assign(pending.begin(), pending.end());
            s.atLineStart = atLineStart;
            s.indents = indents;
            s.indColon = indColon;
            s.braceIndents = braceIndents;
            s.prevLineColon = prevLineColon;
            s.prevLineCol = prevLineCol;
            s.curLineCol = curLineCol;
            s.firstTokOfLine = firstTokOfLine;
            s.firstTokBlockHead = firstTokBlockHead;
        }
        s.lastNonNl = (int)lastNonNl;
        return s;
    }
    void restore(const Snap &s)
    {
        pos = s.pos;
        replayIdx = s.replayIdx;
        bracketDepth = s.bracketDepth;
        braceDepth = s.braceDepth;
        if (!replayMode)
        {
            pending.assign(s.pending.begin(), s.pending.end());
            atLineStart = s.atLineStart;
            indents = s.indents;
            indColon = s.indColon;
            braceIndents = s.braceIndents;
            prevLineColon = s.prevLineColon;
            prevLineCol = s.prevLineCol;
            curLineCol = s.curLineCol;
            firstTokOfLine = s.firstTokOfLine;
            firstTokBlockHead = s.firstTokBlockHead;
        }
        lastNonNl = (TokenType)s.lastNonNl;
        line = s.line;
        col = s.col;
        rawOpNext = s.rawOpNext;
        g_tokLine = line;
        g_tokCol = col;
    }

    char peek()
    {
        if (pos >= (int)src.size()) return '\0';
        return src[pos];
    }
    char peekNext()
    {
        if (pos + 1 >= (int)src.size()) return '\0';
        return src[pos + 1];
    }
    char advance()
    {
        char c = src[pos++];
        g_tokSrcId = mySrcId;      // 后面的 Token 构造要用它记来源
        if (c == '\n')
        {
            line++;
            g_tokLine = line;
            col = 1;
            g_tokCol = col;
        }
        else
        {
            col++;
            g_tokCol = col;
        }
        return c;
    }
    void skipLineComment()
    {
        while (peek() != '\n' && peek() != '\0') advance();
    }

    void skipBlockComment()
    {
        advance(); // '/'
        advance(); // '*'
        int depth = 1;   // 支持嵌套：/* 外层 /* 内层 */ 还在外层 */ 整体算一个注释
        while (peek() != '\0')
        {
            if (peek() == '/' && peekNext() == '*') { advance(); advance(); depth++; continue; }
            if (peek() == '*' && peekNext() == '/')
            {
                advance();
                advance();
                if (--depth == 0) return;
                continue;
            }
            advance();
        }
        if (lexErrOnce("unclosed", mySrcId, line, col)) perr("unclosed /* block comment\n");
    }

    Token popPending()
    {
        Token t = pending.front();
        pending.pop_front();
        return t;
    }

    // 文件结束：把剩余 DEDENT 吐完，再给 EOF
    Token endOfFile()
    {
        while (indents.size() > 1)
        {
            indents.pop_back();
            pending.push_back(Token(TOK_DEDENT));
        }
        if (!pending.empty()) return popPending();
        return Token(TOK_EOF);
    }

    Token readIdent()
    {
        int start = pos;
        while (isalnum((unsigned char)peek()) || peek() == '_' || (unsigned char)peek() >= 0x80)
            advance();
        std::string name = src.substr(start, pos - start);
        if (name == "true")  { Token t(TOK_NUMBER, 1.0, "true"); t.isFloatLit = false; return t; }
        if (name == "false") { Token t(TOK_NUMBER, 0.0, "false"); t.isFloatLit = false; return t; }
        TokenType t = checkKeyword(name);
        // 类型关键字后面紧跟 '.'：那是模块命名空间（str.upper(...) / array.len(...)），
        // 类型声明里不会出现 "str." 这种写法，所以这里放宽成普通标识符是安全的
        if (isTypeKwToken(t) && peek() == '.' && peekNext() != '.') t = TOK_IDENT;
        // operator 后面那个符号要原样读（哪怕组合还不认识），留给下一次取 token 时处理
        rawOpNext = (name == "operator");
        return Token(t, 0, name);
    }

    Token readNumber()
    {
        int start = pos;
        // 0x / 0b 进制前缀
        if (peek() == '0' && (peekNext() == 'x' || peekNext() == 'X' ||
                              peekNext() == 'b' || peekNext() == 'B' ||
                              peekNext() == 'o' || peekNext() == 'O'))
        {
            advance();                  // 0
            char baseCh = advance();    // x / b / o
            bool hex = (baseCh == 'x' || baseCh == 'X');
            bool oct = (baseCh == 'o' || baseCh == 'O');
            std::string digits;
            while ((hex ? isxdigit((unsigned char)peek())
                        : oct ? (peek() >= '0' && peek() <= '7')
                              : (peek() == '0' || peek() == '1')) ||
                   peek() == '_')
            {
                char d0 = advance();
                if (d0 != '_') digits.push_back(d0);
            }
            long long v = 0;
            bool huge = false;
            for (char d : digits)
            {
                int dv = hex ? (isdigit((unsigned char)d) ? d - '0' : (tolower((unsigned char)d) - 'a' + 10)) : (d - '0');
                long long nv = 0;
                if (__builtin_mul_overflow(v, (long long)(hex ? 16 : (oct ? 8 : 2)), &nv) ||
                    __builtin_add_overflow(nv, (long long)dv, &nv)) { huge = true; break; }
                v = nv;
            }
            Token t(TOK_NUMBER, (double)v, src.substr(start, pos - start));
            t.isFloatLit = false;
            if (huge)
            {
                t.hasInt = false;       // 交给 parseAtom 按任意精度解析
                return t;
            }
            t.intVal = v;
            t.hasInt = true;
            return t;
        }
        bool isFloat = false;
        while (isdigit(peek()) || peek() == '_') advance();
        if (peek() == '.' && isdigit(peekNext()))
        {
            isFloat = true;
            advance();
            while (isdigit(peek()) || peek() == '_') advance();
        }
        // 科学计数法：1e3 / 1.5e-3 / 2E+8
        char pn = peekNext();
        bool expSigned = (pn == '+' || pn == '-');
        bool hasExp = (peek() == 'e' || peek() == 'E') &&
                      (isdigit((unsigned char)pn) ||
                       (expSigned && pos + 2 < (int)src.size() &&
                        isdigit((unsigned char)src[pos + 2])));
        if (hasExp)
        {
            isFloat = true;
            advance();                      // e
            if (peek() == '+' || peek() == '-') advance();
            while (isdigit(peek())) advance();
        }
        // 小数后缀 m：1.5m 是 decimal 字面量（和 1.5 的 float 分开）
        if ((peek() == 'm' || peek() == 'M') && !(isalnum((unsigned char)peekNext()) || peekNext() == '_')) advance();
        // 百分比字面量：37% → 0.37，12.5% → 0.125
        // % 后面紧跟数字 / 字母 / 下划线 / 左括号 / 引号 / 负号 / 点时仍然当二元取模，
        // 所以 5 % 2、5%2、a % b 都是取模，只有 37%、50% + 1、0% 这种才是百分比
        bool pct = false;
        if (peek() == '%')
        {
            size_t q = pos + 1;
            while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) q++;
            char c2 = (q < src.size()) ? src[q] : '\0';
            bool binary = isdigit((unsigned char)c2) || isalpha((unsigned char)c2) || c2 == '_' ||
                          c2 == '(' || c2 == '"' || c2 == '\'' || c2 == '-' || c2 == '.' || c2 == '%';
            if (!binary)
            {
                advance();                 // 吃掉 %
                isFloat = true;
                pct = true;
            }
        }
        std::string numStr = src.substr(start, pos - start);
        std::string clean;
        for (char ch : numStr) if (ch != '_' && ch != '%') clean += ch;
        if (clean.empty() || clean == ".") clean = "0";
        double v = std::stod(clean);
        if (pct) v /= 100.0;
        Token t(TOK_NUMBER, v, numStr);
        t.isFloatLit = isFloat;
        if (!isFloat)
        {
            // 整数按 64 位精确解析：9223372036854775807 走 double 会变成 2^63
            // 超过 long long 的字面量不报错：标记成「大整数」，留给 parseAtom 按任意精度解析
            errno = 0;
            long long iv = std::strtoll(clean.c_str(), nullptr, 10);
            if (errno == ERANGE)
            {
                t.hasInt = false;
                t.isFloatLit = false;
                t.numberVal = std::stod(clean);
                return t;
            }
            t.intVal = iv;
            t.hasInt = true;
            t.numberVal = (double)iv;
        }
        return t;
    }

    // 从当前引号位置读到下一个引号，返回内容；pos 停在结束引号之后
    // r"" 不处理转义，其余都处理
    Token readQuoted(TokenType type)
    {
        advance(); // 吃掉 "
        std::string raw;
        while (peek() != '"' && peek() != '\0')
        {
            if (peek() == '\\' && peekNext() != '\0')
            {
                raw += advance(); // 反斜杠
                raw += advance(); // 被转义的字符
                continue;
            }
            raw += advance();
        }
        if (peek() == '"') advance();
        else perr("unclosed string\n");

        if (type == TOK_RSTRING)
            return Token(type, 0, raw);
        return Token(type, 0, processEscapes(raw));
    }

    // """...""" 跨行字符串：原样保留换行和缩进（只处理转义）
    Token readTriple()
    {
        advance(); advance(); advance(); // 吃掉三个 "
        std::string raw;
        while (true)
        {
            if (peek() == '\0')
            {
                perr("unclosed \"\"\" string\n");
                break;
            }
            if (peek() == '"' && peekNext() == '"' && pos + 2 < (int)src.size() && src[pos + 2] == '"')
            {
                advance(); advance(); advance();
                break;
            }
            if (peek() == '\\' && peekNext() != '\0')
            {
                raw += advance();
                raw += advance();
                continue;
            }
            raw += advance();
        }
        return Token(TOK_STRING, 0, processEscapes(raw));
    }

    // 'a' 字符字面量
    Token readChar()
    {
        advance(); // 吃掉 '
        std::string raw;
        while (peek() != '\'' && peek() != '\0' && peek() != '\n')
        {
            if (peek() == '\\' && peekNext() != '\0')
            {
                raw += advance();
                raw += advance();
                continue;
            }
            raw += advance();
        }
        if (peek() == '\'') advance();
        else perr("unclosed ' literal\n");

        std::string text = processEscapes(raw);
        if (utf8Len(text) != 1)
        {
            perr("char literal must contain exactly one character\n");
            text = text.empty() ? std::string(1, '\0')
                                : text.substr(0, utf8CharLen((unsigned char)text[0]));
        }
        return Token(TOK_CHAR, 0, text);
    }

    // 统一出口：回放模式直接吐录好的 token（录制由 Parser::advance 做）
    Token nextToken()
    {
        if (replayMode)
        {
            const std::vector<Token> &toks = replaySrc ? *replaySrc : replayTokens;
            return (replayIdx < toks.size()) ? toks[replayIdx++] : Token(TOK_EOF);
        }
        // Token 构造时取的是全局 g_tokLine / g_tokCol，而字符级 advance 只在换行时更新行号。
        // 这里每次取 token 前先对齐到本 lexer 的真实位置：
        // 否则 import 完另一个文件（另一份 lexer 把全局行号顶到那个文件末尾）之后，
        // 主脚本同一行的报错会显示成被导入文件的行号。
        g_tokLine = line;
        g_tokCol = col;
        Token t = fetchToken();
        // 记「上一行是不是『块头 … 冒号』」：下一行的缩进块要靠这个判断（{} 块里也一样）
        if (t.type == TOK_NEWLINE)
        {
            prevLineColon = (lastNonNl == TOK_COLON && firstTokBlockHead);
            prevLineCol = curLineCol;
            if (prevLineColon) g_colonIndent = prevLineCol;
            firstTokOfLine = true;
            firstTokBlockHead = false;
        }
        else if (t.type != TOK_INDENT && t.type != TOK_DEDENT)
        {
            if (firstTokOfLine)
            {
                firstTokBlockHead = isBlockHeadTok(t.type);
                firstTokOfLine = false;
            }
            lastNonNl = t.type;
        }
        prevTok = t.type;
        return t;
    }

    Token fetchToken()
    {
        if (!pending.empty()) return popPending();

        // ---------- 行首：缩进 / 空行 / 整行注释 ----------
        while (atLineStart)
        {
            // 行首缩进只在「这一行的第一个非注释字符」处算一次：
            // /* c */ print(1) 里注释的宽度不算缩进，不能因此多发一个 INDENT
            if (lineIndentCol < 0)
            {
                int col0 = 0;
                while (true)
                {
                    if (peek() == ' ')       { col0 += 1; advance(); }
                    else if (peek() == '\t') { col0 += 4; advance(); }
                    else break;
                }
                lineIndentCol = col0;
            }
            int col = lineIndentCol;

            if (peek() == '\n') { advance(); lineIndentCol = -1; continue; }   // 空行
            if (peek() == '\r') { advance(); lineIndentCol = -1; continue; }
            if (peek() == '#') { skipLineComment(); lineIndentCol = -1; continue; }
            if (peek() == '/' && peekNext() == '/') { skipLineComment(); lineIndentCol = -1; continue; }
            if (peek() == '/' && peekNext() == '*')
            {
                int ln0 = line;
                skipBlockComment();
                if (line != ln0) lineIndentCol = -1;   // 跨行注释：后面那行重新算缩进
                continue;
            }

            if (peek() == '\0')
            {
                atLineStart = false;
                lineIndentCol = -1;
                return endOfFile();
            }

            atLineStart = false;
            lineIndentCol = -1;
            curLineCol = col;
            g_lineIndent = col;

            // 缩进回退：{} 内的基准层静默丢掉（那是给冒号块垫的台阶），冒号层照常发 DEDENT
            if (col < indents.back())
            {
                while (indents.size() > 1 && col < indents.back())
                {
                    bool wasColon = indColon.size() > 1 ? indColon.back() : true;
                    indents.pop_back();
                    if (indColon.size() > 1) indColon.pop_back();
                    if (wasColon) pending.push_back(Token(TOK_DEDENT));
                }
                if (!pending.empty()) return popPending();
            }

            if (braceDepth > 0)
            {
                // {} 块里一般不发缩进 token（块内靠换行分句）；
                // 但「块头 + 冒号」的下一行是缩进块，只要比冒号那行更深，就照常深入一层
                bool inColon = indColon.size() > 1 && indColon.back();
                if (!inColon)
                {
                    if (!prevLineColon || col <= prevLineCol) break;
                    indents.push_back(col);
                    indColon.push_back(true);
                    return Token(TOK_INDENT);
                }
            }

            if (col > indents.back())
            {
                indents.push_back(col);
                indColon.push_back(true);
                return Token(TOK_INDENT);
            }
            break;
        }

        // ---------- 行内扫描：空白 / 换行 / 注释 ----------
        while (true)
        {
            char cc = peek();
            if (cc == '\0') return endOfFile();
            if (cc == '\n')
            {
                advance();
                if (bracketDepth == 0)
                {
                    atLineStart = true;
                    return Token(TOK_NEWLINE);
                }
                continue;
            }
            if (cc == ' ' || cc == '\t' || cc == '\r') { advance(); continue; }
            // 反斜杠续行：\ 后面直接换行，不产生 NEWLINE
            if (cc == '\\' && (peekNext() == '\n' || peekNext() == '\r'))
            {
                advance();
                if (peek() == '\r') advance();
                if (peek() == '\n') advance();
                continue;
            }
            if (cc == '#') { skipLineComment(); continue; }
            if (cc == '/' && peekNext() == '/') { skipLineComment(); continue; }
            if (cc == '/' && peekNext() == '*') { skipBlockComment(); continue; }
            // 孤立的 */：前面没有配对的 /*（* 后面跟 /* 是「乘号 + 块注释」，不算孤立）
            if (cc == '*' && peekNext() == '/' && !(pos + 2 < (int)src.size() && src[pos + 2] == '*'))
            {
                if (lexErrOnce("stray", mySrcId, line, col))
                {
                    g_errLine = line;
                    g_errCol = col;
                    perr("stray '*/' (no matching /*)\n");
                }
                advance();
                advance();
                continue;
            }
            break;
        }

        char c = peek();

        // r"..." / f"..." 前缀
        if ((c == 'r' || c == 'f') && peekNext() == '"')
        {
            advance(); // 吃掉前缀字母
            return readQuoted(c == 'r' ? TOK_RSTRING : TOK_FSTRING);
        }
        if (c == '"')
        {
            if (peekNext() == '"' && pos + 2 < (int)src.size() && src[pos + 2] == '"')
                return readTriple();
            return readQuoted(TOK_STRING);
        }
        if (c == '\'')
            return readChar();
        // @memo / @deprecated：装饰器，整个 "@名字" 当一个 token（strVal 存 "@memo"）
        // 只认 @ 后面紧跟标识符的情况；@@ / @= 这类仍走自定义运算符那条路
        if (c == '@' && (isalpha((unsigned char)peekNext()) || peekNext() == '_' ||
                         (unsigned char)peekNext() >= 0x80))
        {
            advance();
            std::string nm;
            while (pos < (int)src.size() &&
                   (isalnum((unsigned char)peek()) || peek() == '_' || (unsigned char)peek() >= 0x80))
            {
                nm.push_back(peek());
                advance();
            }
            return Token(TOK_USEROP, 0.0, "@" + nm);
        }
        if (isalpha((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80)
            return readIdent();
        // .5 这种省略整数部分的小数照旧；但 t.0 / xs.1 这种「. 紧跟数字」属于
        // 成员访问下标，前面的字符是名字/右括号时不能当小数读进来
        bool dotAfterExpr = (c == '.' && pos > 0 &&
                             (isalnum((unsigned char)src[pos - 1]) || src[pos - 1] == '_' ||
                              src[pos - 1] == ')' || src[pos - 1] == ']'));
        if (isdigit(c) || (c == '.' && !dotAfterExpr && isdigit(peekNext())))
            return readNumber();

        // operator 后面那一个符号：整串原样吃进来（还没注册也认得）
        if (rawOpNext && isUserOpChar(c))
        {
            rawOpNext = false;
            std::string sym;
            while (pos < (int)src.size() && isUserOpChar(peek()))
            {
                sym.push_back(peek());
                advance();
            }
            return Token(TOK_USEROP, 0.0, sym);
        }
        rawOpNext = false;

        // 已注册的自定义运算符：取最长匹配。必须排在标准 token 之前，
        // 否则 <=> 会先被 <= 吃掉
        if (!g_userOpSyms.empty() && isUserOpChar(c))
        {
            int savePos = pos, saveCol = col, saveLine = line;
            std::string acc, best;
            int bestPos = pos, bestCol = col, bestLine = line;
            while (pos < (int)src.size() && isUserOpChar(peek()))
            {
                acc.push_back(peek());
                advance();
                if (g_userOpSyms.count(acc))
                {
                    best = acc;
                    bestPos = pos; bestCol = col; bestLine = line;
                }
                if (!userOpHasPrefix(acc)) break;
            }
            if (!best.empty() && !isStdOpSym(best))
            {
                pos = bestPos; col = bestCol; line = bestLine;
                return Token(TOK_USEROP, 0.0, best);
            }
            pos = savePos; col = saveCol; line = saveLine;   // 没命中（或本来就是标准符号）：照旧走标准规则
        }

        advance();
        switch (c)
        {
            case '+':
                if (peek() == '=') { advance(); return Token(TOK_PLUS_EQ); }
                if (peek() == '+') { advance(); return Token(TOK_PLUSPLUS); }
                return Token(TOK_PLUS);
            case '-':
                if (peek() == '-' && peekNext() == '>') { advance(); advance(); return Token(TOK_LIMITARROW); }
                if (peek() == '=') { advance(); return Token(TOK_MINUS_EQ); }
                if (peek() == '-') { advance(); return Token(TOK_MINUSMINUS); }
                if (peek() == '>') { advance(); return Token(TOK_ARROW); }
                return Token(TOK_MINUS);
            case '*':
                if (peek() == '=') { advance(); return Token(TOK_STAR_EQ); }
                if (peek() == '*') { advance(); return Token(TOK_POW); }
                return Token(TOK_STAR);
            case '/':
                if (peek() == '=') { advance(); return Token(TOK_SLASH_EQ); }
                return Token(TOK_SLASH);
            case '%':
                if (peek() == '=') { advance(); return Token(TOK_PERCENT_EQ); }
                return Token(TOK_PERCENT);
            case '(': bracketDepth++; return Token(TOK_LPAREN);
            case ')': if (bracketDepth > 0) bracketDepth--; return Token(TOK_RPAREN);
            case '[': bracketDepth++; return Token(TOK_LBRACK);
            case ']': if (bracketDepth > 0) bracketDepth--; return Token(TOK_RBRACK);
            // 花括号既是语句块也是字面量：这里不压括号深度，
            // 否则块里的换行会被当成「括号内换行」吞掉，两句会粘成一句
            case '{': braceDepth++; braceIndents.push_back((int)indents.size()); return Token(TOK_LBRACE);
            case '}':
                if (braceDepth > 0) braceDepth--;
                // 花括号块结束：块里为冒号块垫的缩进层一起退回去（不配对时也不会把外层搞乱）
                if (!braceIndents.empty())
                {
                    int depth0 = braceIndents.back();
                    braceIndents.pop_back();
                    while ((int)indents.size() > depth0)
                    {
                        indents.pop_back();
                        if (indColon.size() > 1) indColon.pop_back();
                    }
                }
                return Token(TOK_RBRACE);
            case ',': return Token(TOK_COMMA);
            case '.':
                if (peek() == '.')
                {
                    advance();
                    if (peek() == '.') { advance(); return Token(TOK_ELLIPSIS); }
                    if (peek() == '=') { advance(); return Token(TOK_DOTDOTEQ); }
                    return Token(TOK_DOTDOT);
                }
                return Token(TOK_DOT);
            case ':':
                if (peek() == '=') { advance(); return Token(TOK_COLONEQ); }   // name := value
                return Token(TOK_COLON);
            case ';': return Token(TOK_SEMI);
            case '&':
                if (peek() == '=') { advance(); return Token(TOK_BITAND_EQ); }
                if (peek() == '&') { advance(); return Token(TOK_AND); }
                return Token(TOK_BITAND);
            case '|':
                if (peek() == '=') { advance(); return Token(TOK_BITOR_EQ); }
                if (peek() == '|') { advance(); return Token(TOK_OR); }
                if (peek() == '>') { advance(); return Token(TOK_PIPE); }   // x |> f
                return Token(TOK_BITOR);
            case '!':
                if (peek() == '=') { advance(); if (peek() == '=') advance(); return Token(TOK_NEQ); }   // !== 同 !=
                if (peek() == '~') { advance(); return Token(TOK_NMATCH); }
                return Token(TOK_NOT);
            case '>':
                if (peek() == '=') { advance(); return Token(TOK_GE); }
                if (peek() == '>')
                {
                    advance();
                    if (peek() == '=') { advance(); return Token(TOK_SHR_EQ); }
                    return Token(TOK_SHR);
                }
                return Token(TOK_GT);
            case '<':
                if (peek() == '=')
                {
                    advance();
                    if (peek() == '>') { advance(); return Token(TOK_CMP3); }   // <=> 三路比较
                    return Token(TOK_LE);
                }
                if (peek() == '<')
                {
                    advance();
                    if (peek() == '=') { advance(); return Token(TOK_SHL_EQ); }
                    return Token(TOK_SHL);
                }
                return Token(TOK_LT);
            case '^':
                if (peek() == '=') { advance(); return Token(TOK_XOR_EQ); }
                return Token(TOK_XOR);
            case '~':
                return Token(TOK_TILDE);
            case '?':
                if (peek() == '?')
                {
                    advance();
                    if (peek() == '=') { advance(); return Token(TOK_NCASSIGN); }
                    return Token(TOK_NULLCOALESCE);
                }
                if (peek() == '.') { advance(); return Token(TOK_SAFEDOT); }
                // esc 里没有 [ 开头的表达式（数组/字典字面量用 { }），所以 ?[ 一定就是安全下标
                if (peek() == '[')
                {
                    advance();
                    return Token(TOK_SAFELBRACK);
                }
                return Token(TOK_QUESTION);
            case '=':
                // === 与 !== 当同类型比较用（语言里没有区分类型的相等，直接归到 == / !=）
                if (peek() == '=') { advance(); if (peek() == '=') advance(); return Token(TOK_EQEQ); }
                if (peek() == '>') { advance(); return Token(TOK_FATARROW); }
                if (peek() == '~') { advance(); return Token(TOK_MATCH); }
                return Token(TOK_EQ);
            case '\\':
                return Token(TOK_BACKSLASH);   // 路径分隔符（import lib\foo.esc 这种写法；续行在行内扫描那段已经处理）
            default:
                return Token(TOK_ERROR);
        }
    }
};

// ---------- f-string 展开 ----------
// 真正定义放在 Parser 之后：{...} 里要递归调用解析器，支持表达式
std::string resolveFString(const std::string &raw);

// ---------- 普通字符串里的 ${expr} 插值 ----------
// 定义同样放在 Parser 之后；其余字符原样，\${ 输出字面 ${
std::string resolveDollarInterp(const std::string &raw);

// 内置函数分派 / 按名调函数（callBuiltin 里 sorted(arr, cmp) 要用，得先声明）
bool isFuncName(const std::string &nm);
Variant interpTemplate(const std::string &tpl, const DictT &vars);
Variant callFuncByName(const std::string &nm, std::vector<Variant> &args, bool &found, const std::vector<char> *given = nullptr);

// 比较器语义探测（bool 谓词 or 三路），定义在数组方法一节
static bool cmpIsThreeWay(const std::string &fname, const ArrayT &arr);

// ---------- 语法 ----------
// 顶层运算符重载：operator+ (int a, int b) -> int { ... }
// 符号 → 候选函数名（按元数分组：同一符号可以既有一元又有二元）
std::map<std::string, std::vector<std::string>> g_userOps;

// 实参能不能填进这个形参位置（类型写空 = 什么都收）
static bool argFitsParam(const Variant &a, TokenType t, const std::string &ptd)
{
    // 联合类型 int|str：任一支匹配即可
    if (ptd.find('|') != std::string::npos)
    {
        size_t b = 0;
        while (b <= ptd.size())
        {
            size_t e = ptd.find('|', b);
            std::string one = (e == std::string::npos) ? ptd.substr(b) : ptd.substr(b, e - b);
            if (!one.empty() && argFitsParam(a, TOK_IDENT, one)) return true;
            if (e == std::string::npos) break;
            b = e + 1;
        }
        return false;
    }
    if (!ptd.empty())
    {
        if (ptd == "int" || ptd == "bool") return a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        if (ptd == "float") return a.tag == Variant::TAG_FLOAT || a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        if (ptd == "str" || ptd == "string") return a.tag == Variant::TAG_STR;
        if (ptd == "chr") return a.tag == Variant::TAG_CHR;
        if (ptd == "array") return a.tag == Variant::TAG_ARRAY;
        if (ptd == "dict") return a.tag == Variant::TAG_DICT;
        if (a.tag != Variant::TAG_OBJ) return false;
        return objRef(a).type == ptd;
    }
    switch (t)
    {
        case TOK_INT: return a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        case TOK_FLOAT: return a.tag == Variant::TAG_FLOAT || a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        case TOK_STR: return a.tag == Variant::TAG_STR;
        case TOK_CHR: return a.tag == Variant::TAG_CHR;
        case TOK_ARRAY: return a.tag == Variant::TAG_ARRAY;
        case TOK_DICT: return a.tag == Variant::TAG_DICT;
        case TOK_PTR: return a.tag == Variant::TAG_PTR;
        default: return true;
    }
}

// 正在执行的用户运算符符号：同名符号在它自己的函数体里不再重载，
// 否则 operator+(int a, int b) { return a + b } 会无限递归
static std::vector<std::string> g_userOpStack;

// 按符号 + 参数个数找一个能接住这组实参的用户运算符，找到就调用
static bool tryUserOp(const std::string &sym, std::vector<Variant> &args, Variant &out)
{
    if (!g_exec) return false;
    for (auto &s : g_userOpStack)
        if (s == sym) return false;          // 自己体内：退回内置语义
    auto it = g_userOps.find(sym + "#" + std::to_string(args.size()));
    if (it == g_userOps.end()) return false;
    for (auto &fn : it->second)
    {
        size_t fi = funcs.size();
        for (size_t i = 0; i < funcs.size(); i++)
            if (funcs[i].name == fn) { fi = i; break; }
        if (fi >= funcs.size()) continue;
        const FuncDef &fd = funcs[fi];
        if (fd.params.size() != args.size()) continue;
        bool ok = true;
        for (size_t i = 0; i < args.size(); i++)
            if (!argFitsParam(args[i], fd.params[i].first, fd.paramTypeName[i])) { ok = false; break; }
        if (!ok) continue;
        bool found = false;
        Variant r;
        {
            // 用个守卫：函数体里 throw 时也能把栈清干净
            struct OpGuard
            {
                OpGuard() { g_userOpStack.push_back(std::string()); }
                ~OpGuard() { g_userOpStack.pop_back(); }
            } guard;
            g_userOpStack.back() = sym;
            r = callFuncByName(fn, args, found);
        }
        if (found) { out = r; return true; }
    }
    return false;
}

// 有没有这个符号的任何重载（“符号#元数” 打头）——下标/调用重载要先问一句，
// 没有就别去碰求值路径，免得普通 a[i] / f(x) 被探一次
static bool hasUserOp(const std::string &sym)
{
    std::string p = sym + "#";
    for (auto &kv : g_userOps)
        if (kv.first.compare(0, p.size(), p) == 0) return true;
    return false;
}

Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots,
                     const std::vector<char> *given);

static bool tryOpOverload(const Variant &a, const Variant &b, const char *op, Variant &out)
{
    if (!g_exec) return false;
    if (a.tag == Variant::TAG_OBJ)
    {
        Variant self = a;
        std::vector<Variant> args{b};
        bool found = false;
        Variant r = callMethodOn(objRef(a).type, op, &self, args, found, nullptr);
        if (found) { out = r; return true; }
    }
    if (b.tag == Variant::TAG_OBJ)
    {
        Variant self = b;
        std::vector<Variant> args{a};
        bool found = false;
        Variant r = callMethodOn(objRef(b).type, op, &self, args, found, nullptr);
        if (found) { out = r; return true; }
    }
    // 顶层 operator 定义（类方法没接住才走到这儿）
    {
        std::vector<Variant> args{a, b};
        if (tryUserOp(op, args, out)) return true;
    }
    return false;
}

// 一元运算符：先试类里的 func -() / func ~() / func !()，再试顶层 operator-(a)
static bool tryUnaryOp(const Variant &a, const char *op, Variant &out)
{
    if (!g_exec) return false;
    if (a.tag == Variant::TAG_OBJ)
    {
        Variant self = a;
        std::vector<Variant> noArgs;
        bool found = false;
        Variant r = callMethodOn(objRef(a).type, op, &self, noArgs, found, nullptr);
        if (found) { out = r; return true; }
    }
    std::vector<Variant> args{a};
    return tryUserOp(op, args, out);
}

// a[idx] / a(args...)：先试类里的 func [] / func ()，再试顶层 operator[] / operator()
// （base 是被下标的对象，args 是下标或实参）
static bool trySubscriptCall(const std::string &sym, const Variant &base,
                             std::vector<Variant> &args, Variant &out)
{
    if (!g_exec) return false;
    if (base.tag == Variant::TAG_OBJ)
    {
        Variant self = base;
        bool found = false;
        Variant r = callMethodOn(objRef(base).type, sym, &self, args, found, nullptr);
        if (found) { out = r; return true; }
    }
    std::vector<Variant> oa;
    oa.reserve(args.size() + 1);
    oa.push_back(base);
    for (auto &x : args) oa.push_back(x);
    return tryUserOp(sym, oa, out);
}

// 二元算术（表达式和复合赋值共用同一套语义，保证 a += b 和 a = a + b 完全一致）
// 整数不封顶：long long 算不下就升级成 BigInt 重算（不再回绕、不再报 overflow）
static Variant bigArith(const Variant &a, const Variant &b, char op)
{
    BigInt x = toBig(a), y = toBig(b), r;
    if (op == '+') r = BigInt::add(x, y);
    else if (op == '-') r = BigInt::sub(x, y);
    else if (op == '*') r = BigInt::mul(x, y);
    if (r.bits() > BigInt::MAX_BITS)
    {
        if (g_exec) perr("integer too large (%d bits, limit %d)\n", r.bits(), BigInt::MAX_BITS);
        return Variant(0LL);
    }
    return Variant::fromBig(r);
}

static bool isBigTag(const Variant &v) { return v.tag == Variant::TAG_BIG; }

// 声明成 int 的槽收值：大整数原样留着（toInt 会把它截成低位，那就不叫任意精度了），
// float / str 之类仍然照老规矩截断。
static Variant asIntSlot(const Variant &v)
{
    if (v.tag == Variant::TAG_BIG) return v;
    return Variant(toInt(v));
}

// 复合赋值里的移位：int 走原生，大整数走 BigInt（左移溢出就自动升成大整数）
static Variant shiftCalc(const Variant &v, long long n, bool left)
{
    if (n < 0) n = 0;
    if (n > 63) { if (g_exec) perr("shift count too large\n"); n = 0; }
    if (v.tag == Variant::TAG_INT)
    {
        long long a = std::get<long long>(v.data);
        if (left)
        {
            long long lim = (1LL << (63 - n)) - 1;
            if (a >= -lim - 1 && a <= lim) return Variant(a * (1LL << n));
            return Variant::fromBig(BigInt::shlBits(toBig(v), n));
        }
        return Variant(a >> n);
    }
    return Variant::fromBig(left ? BigInt::shlBits(toBig(v), n) : BigInt::shrBits(toBig(v), n));
}

// 复合赋值里的位运算（&= |= ^=）：大整数也认
static Variant bitCalc(const Variant &a, const Variant &b, char op)
{
    if (a.tag == Variant::TAG_BIG || b.tag == Variant::TAG_BIG)
        return Variant::fromBig(BigInt::bitOp(toBig(a), toBig(b), op));
    long long x = toInt(a), y = toInt(b);
    switch (op)
    {
    case '&': return Variant(x & y);
    case '|': return Variant(x | y);
    default:  return Variant(x ^ y);
    }
}

Variant opAdd(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "+", ov)) return ov; }
    // 两个字典 -> 合并成一个新字典（右边覆盖同名键，顺序先左后右，不动原来的）
    if (a.tag == Variant::TAG_DICT && b.tag == Variant::TAG_DICT)
    {
        DictT out;
        const DictT &da = dictOf(a), &db = dictOf(b);
        for (size_t i = 0; i < da.order.size(); i++) out[da.order[i]] = da.at(da.order[i]);
        for (size_t i = 0; i < db.order.size(); i++) out[db.order[i]] = db.at(db.order[i]);
        out.keyKind = (da.keyKind > db.keyKind) ? da.keyKind : db.keyKind;
        return Variant(out);
    }
    // 字典和别的类型混着加没有定义，明确报错（以前会一路落到 toInt 变成静默 0）
    if (a.tag == Variant::TAG_DICT || b.tag == Variant::TAG_DICT)
    {
        if (g_exec) perr("dict can only be merged with another dict ('+')\n");
        return Variant(0LL);
    }
    // 两个数组 -> 拼接成一个新数组（值语义，不会动原来的）
    if (a.tag == Variant::TAG_ARRAY && b.tag == Variant::TAG_ARRAY)
    {
        ArrayT out = arrOf(a);
        const ArrayT &bb = arrOf(b);
        out.insert(out.end(), bb.begin(), bb.end());
        return Variant(out);
    }
    // 左是数组、右不是数组：追加一个元素（值语义，返回新数组）
    // 以前这里会掉进下面的字符串拼接，a += 2 把 a 静默变成 "[1]2" 这种 str
    if (a.tag == Variant::TAG_ARRAY)
    {
        ArrayT out = arrOf(a);
        out.push_back(b);
        return Variant(out);
    }
    // 任一是字符串 / 右边是数组 -> 拼接
    if (a.tag == Variant::TAG_STR || b.tag == Variant::TAG_STR ||
        b.tag == Variant::TAG_ARRAY)
        return Variant(toStr(a) + toStr(b));
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decAdd(a, b, false);
    if (anyFloat(a, b)) return Variant(toDouble(a) + toDouble(b));
    if (isBigTag(a) || isBigTag(b)) return bigArith(a, b, '+');
    long long x = toInt(a), y = toInt(b), r;
    if (__builtin_add_overflow(x, y, &r)) return bigArith(a, b, '+');
    return Variant(r);
}

Variant opSub(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "-", ov)) return ov; }
    // 字典 - 字典：按键删除（返回新字典，原来的不动）
    if (a.tag == Variant::TAG_DICT && b.tag == Variant::TAG_DICT)
    {
        DictT out;
        const DictT &da = dictOf(a), &db = dictOf(b);
        for (size_t i = 0; i < da.order.size(); i++)
        {
            const std::string &k = da.order[i];
            if (db.find(k) == db.end()) out[k] = da.at(k);
        }
        out.keyKind = da.keyKind;
        return Variant(out);
    }
    if (a.tag == Variant::TAG_DICT || b.tag == Variant::TAG_DICT)
    {
        if (g_exec) perr("dict can only subtract another dict ('-')\n");
        return Variant(0LL);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decAdd(a, b, true);
    if (anyFloat(a, b)) return Variant(toDouble(a) - toDouble(b));
    if (isBigTag(a) || isBigTag(b)) return bigArith(a, b, '-');
    long long x = toInt(a), y = toInt(b), r;
    if (__builtin_sub_overflow(x, y, &r)) return bigArith(a, b, '-');
    return Variant(r);
}

Variant opMul(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "*", ov)) return ov; }
    // 字典没有「乘」的语义，别让它静默变成 0
    if (a.tag == Variant::TAG_DICT || b.tag == Variant::TAG_DICT)
    {
        if (g_exec) perr("dict does not support '*' (use '+' to merge)\n");
        return Variant(0LL);
    }
    // 字符串 * 整数 = 重复： "ab" * 3 / 3 * "ab"
    bool aStr = (a.tag == Variant::TAG_STR || a.tag == Variant::TAG_CHR);
    bool bStr = (b.tag == Variant::TAG_STR || b.tag == Variant::TAG_CHR);
    bool aNum = (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_FLOAT || a.tag == Variant::TAG_BIG);
    bool bNum = (b.tag == Variant::TAG_INT || b.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_BIG);
    if (aStr && bNum)
    {
        long long n = (b.tag == Variant::TAG_BIG) ? ((std::get<std::shared_ptr<BigInt>>(b.data)->sign > 0) ? LLONG_MAX : 0) : toInt(b);
        if (n < 0) n = 0;
        std::string out, unit = toStr(a);
        if (unit.size() * (size_t)n > 64u * 1024u * 1024u) { if (g_exec) perr("string too long\n"); return Variant(std::string("")); }
        for (long long i = 0; i < n; i++) out += unit;
        return Variant(out);
    }
    if (bStr && aNum)
    {
        long long n = (a.tag == Variant::TAG_BIG) ? ((std::get<std::shared_ptr<BigInt>>(a.data)->sign > 0) ? LLONG_MAX : 0) : toInt(a);
        if (n < 0) n = 0;
        std::string out, unit = toStr(b);
        if (unit.size() * (size_t)n > 64u * 1024u * 1024u) { if (g_exec) perr("string too long\n"); return Variant(std::string("")); }
        for (long long i = 0; i < n; i++) out += unit;
        return Variant(out);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decMulDec(a, b);
    if (anyFloat(a, b)) return Variant(toDouble(a) * toDouble(b));
    if (isBigTag(a) || isBigTag(b)) return bigArith(a, b, '*');
    long long x = toInt(a), y = toInt(b), r;
    if (__builtin_mul_overflow(x, y, &r)) return bigArith(a, b, '*');
    return Variant(r);
}

// ** 幂：整数底数 + 非负整数指数 -> 整数结果（任意精度），其余走 double
Variant opPow(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "**", ov)) return ov; }
    bool intBase = (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG || a.tag == Variant::TAG_CHR);
    bool intExp = (b.tag == Variant::TAG_INT || b.tag == Variant::TAG_CHR);
    if (intBase && intExp)
    {
        long long e = toInt(b);
        if (e < 0) return Variant(std::pow(toDouble(a), toDouble(b)));
        if (e > 4000000) { if (g_exec) perr("exponent too large\n"); return Variant(0LL); }
        BigInt base = toBig(a);
        // 估算结果位宽，太夸张就先挡掉，别把内存吃满
        if (base.bits() * e > BigInt::MAX_BITS)
        {
            if (g_exec) perr("integer too large (%lld bits, limit %d)\n", (long long)base.bits() * e, BigInt::MAX_BITS);
            return Variant(0LL);
        }
        return Variant::fromBig(BigInt::powLL(base, e));
    }
    if (isDec(a) && b.tag != Variant::TAG_FLOAT) return decPowDec(a, b);
    return Variant(std::pow(toDouble(a), toDouble(b)));
}

// a ?? b：左侧是 null（或空指针）就取右侧
Variant opNullCoalesce(Variant a, Variant b)
{
    bool isNull = (a.tag == Variant::TAG_NULL) ||
                  (a.tag == Variant::TAG_PTR && std::get<PtrT>(a.data).isNull);
    return isNull ? b : a;
}

Variant opDiv(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "/", ov)) return ov; }
    if (b.tag == Variant::TAG_BIG && std::get<std::shared_ptr<BigInt>>(b.data)->sign == 0)
    {
        if (g_exec) perr("divide by zero\n");
        return Variant(0LL);
    }
    double d = toDouble(b);
    if (d == 0.0)
    {
        if (!g_exec) return Variant(0LL);   // 仅录制/解析阶段（变量尚未就绪）不报错
        perr("divide by zero\n");
        return Variant(0LL);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decDivDec(a, b);
    if (anyFloat(a, b)) return Variant(toDouble(a) / d);
    if (isBigTag(a) || isBigTag(b))
    {
        BigInt rem;
        BigInt q = BigInt::divMod(toBig(a), toBig(b), rem);
        return Variant::fromBig(q);
    }
    return Variant(toInt(a) / toInt(b));   // 整除，向零截断
}

Variant fmtArgs(std::vector<Variant> &args);   // 定义在后面（format 内置）

Variant opMod(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "%", ov)) return ov; }
    // 字符串 % 值：C 风格格式化（"%d" % 5 / "%s-%d" % {"a", 2} / "{}" % 3）
    if (a.tag == Variant::TAG_STR)
    {
        std::vector<Variant> fargs;
        fargs.push_back(a);
        if (b.tag == Variant::TAG_ARRAY)
        {
            ArrayT &ba = arrOf(b);
            for (size_t i = 0; i < ba.size(); i++) fargs.push_back(ba[i]);
        }
        else fargs.push_back(b);
        return fmtArgs(fargs);
    }
    if (b.tag == Variant::TAG_BIG && std::get<std::shared_ptr<BigInt>>(b.data)->sign == 0)
    {
        if (g_exec) perr("modulo by zero\n");
        return Variant(0LL);
    }
    double d = toDouble(b);
    if (d == 0.0)
    {
        if (!g_exec) return Variant(0LL);
        perr("modulo by zero\n");
        return Variant(0LL);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return Variant(std::fmod(toDouble(a), d));
    if (anyFloat(a, b)) return Variant(std::fmod(toDouble(a), d));
    if (isBigTag(a) || isBigTag(b))
    {
        BigInt rem;
        BigInt::divMod(toBig(a), toBig(b), rem);
        return Variant::fromBig(rem);
    }
    return Variant(toInt(a) % toInt(b));
}

Variant makeChr(Variant v);   // 定义在后面

// 负下标：a[-1] 取最后一个
long long normIdx(long long i, long long n)
{
    return (i < 0) ? i + n : i;
}

// 取「容器 + 键」指向的元素引用：数组按整数下标，字典按字符串键
// forWrite=true 时字典缺键会直接建出来
Variant *elemRef(Variant *slot, const Variant &key, bool forWrite)
{
    if (!slot) return nullptr;
    if (slot->tag == Variant::TAG_ARRAY)
    {
        ArrayT &a = arrOf(*slot);
        long long i = normIdx(toInt(key), (long long)a.size());
        if (i < 0 || i >= (long long)a.size()) return nullptr;
        return &a[i];
    }
    if (slot->tag == Variant::TAG_DICT)
    {
        DictT &d = dictOf(*slot);
        std::string k = toStr(key);
        if (forWrite) return &d[k];
        auto it = d.find(k);
        if (it == d.end()) return nullptr;
        return &it->second;
    }
    if (slot->tag == Variant::TAG_OBJ)
    {
        const std::string &cls = objRef(slot).type;
        std::string k = toStr(key);
        if (!fieldAccessible(cls, k))
        {
            if (g_exec) perr("%s.%s is private\n", cls.c_str(), k.c_str());
            return nullptr;
        }
        // static 字段：读写都落到类级共享槽
        const StructDef *sd = findStruct(cls);
        if (sd)
        {
            for (size_t i = 0; i < sd->fields.size(); i++)
                if (sd->fields[i].first == k && i < sd->fieldStatic.size() && sd->fieldStatic[i])
                    return &g_statics[cls + "." + k];
        }
        DictT &f = objRef(slot).fields;
        if (forWrite) return &f[k];
        auto it = f.find(k);
        if (it == f.end()) return nullptr;
        return &it->second;
    }
    return nullptr;
}

// ---------- 指针 ----------
// 找到名字所在的栈帧：-1 = 全局 scope，>=0 = frames 的下标，-2 = 没定义
int findFrameOfVar(const std::string &name)
{
    if (g_globalDecls.count(name)) return -3;   // global 名下：住在跨文件共享表 g_shared 里
    for (int f = (int)frames.size() - 1; f >= 0; f--)
        for (auto &x : frames[f])
            if (x.name == name) return f;
    for (auto &x : scope)
        if (x.name == name) return -1;
    return -2;
}

PtrT makePtrTo(const std::string &name, std::vector<Variant> path)
{
    PtrT p;
    p.isNull = false;
    p.frame = findFrameOfVar(name);
    p.name = name;
    p.path = std::move(path);
    return p;
}

// &this字段[i]：指向值内部元素（容器共享，写回得住）
PtrT makeSlotPtr(const Variant &base, std::vector<Variant> path)
{
    PtrT p;
    p.isNull = false;
    p.frame = -2;
    p.holder = std::make_shared<Variant>(base);
    p.path = std::move(path);
    return p;
}

// 解出指针指向的那个槽；写字典缺键时（forWrite）会顺手建键
Variant *ptrSlot(const PtrT &p, bool forWrite)
{
    if (p.isNull) return nullptr;
    Variant *slot = nullptr;
    if (p.holder) slot = p.holder.get();          // 值槽：直接盯着持有的那份值
    else if (p.frame >= 0)
    {
        if (p.frame >= (int)frames.size()) return nullptr;   // 指到的帧已经出栈了
        for (auto &x : frames[p.frame])
            if (x.name == p.name) { slot = varSlot(x); break; }
    }
    else if (p.frame == -3)
    {
        auto it = g_shared.find(p.name);          // global 名下的变量
        if (it != g_shared.end()) slot = varSlot(it->second);
    }
    else if (p.frame == -1)
    {
        for (auto &x : scope)
            if (x.name == p.name) { slot = varSlot(x); break; }
    }
    if (!slot) return nullptr;
    for (size_t k = 0; k < p.path.size(); k++)
    {
        bool last = (k + 1 == p.path.size());
        Variant *nx = elemRef(slot, p.path[k], forWrite && last);
        if (!nx) return nullptr;
        slot = nx;
    }
    return slot;
}

// *p 取值
Variant ptrRead(const Variant &pv, bool report)
{
    if (pv.tag != Variant::TAG_PTR)
    {
        if (report && g_exec) perr("deref needs a pointer\n");
        return Variant::makeNull();
    }
    const PtrT &p = std::get<PtrT>(pv.data);
    if (p.isNull)
    {
        if (report && g_exec) perr("null pointer dereference\n");
        return Variant::makeNull();
    }
    Variant *slot = ptrSlot(p, false);
    if (!slot)
    {
        if (report && g_exec) perr("dangling pointer %s\n", p.name.c_str());
        return Variant::makeNull();
    }
    return *slot;
}

// operator[] 返回 ptr 时，读位置把指针当槽用（自动 *）
// 读不到不吭声：字典缺键的写回要等 ptrWrite 去建键
static Variant slotValue(const Variant &v)
{
    if (v.tag != Variant::TAG_PTR) return v;
    return ptrRead(v, false);
}

// *p = v 写值
bool ptrWrite(const Variant &pv, Variant v, bool report)
{
    if (pv.tag != Variant::TAG_PTR)
    {
        if (report && g_exec) perr("deref needs a pointer\n");
        return false;
    }
    const PtrT &p = std::get<PtrT>(pv.data);
    if (p.isNull)
    {
        if (report && g_exec) perr("null pointer dereference\n");
        return false;
    }
    Variant *slot = ptrSlot(p, true);
    if (!slot)
    {
        if (report && g_exec) perr("dangling pointer %s\n", p.name.c_str());
        return false;
    }
    *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(v) : v;
    return true;
}
Variant elemCopyKey(Variant *slot, const Variant &key, const std::string &name, bool quiet = false);

// 按同样的规则写回
bool elemWriteKey(Variant *slot, const Variant &key, Variant val);

// for / foreach 用的小工具
// 按声明的类型把值转一下（没写类型就原样保留）
Variant typedByDecl(TokenType t, Variant v)
{
    if (t == TOK_INT)   return asIntSlot(v);
    if (t == TOK_FLOAT) return Variant(toDouble(v));
    if (t == TOK_STR)   return Variant(toStr(v));
    if (t == TOK_CHR)   return makeChr(v);
    if (t == TOK_DICT)  return (v.tag == Variant::TAG_DICT) ? v : Variant::makeDict(DictT{});
    if (t == TOK_PTR)   return (v.tag == Variant::TAG_PTR) ? v : Variant::makeNullPtr();
    if (t == TOK_VOID)  return Variant::makeNull();
    return v;
}

// 按声明的类型转换实参 / 返回值；nullable（int? x）时 null 原样穿过，不当成 0
// asBool：声明写的是 bool（retTypeName == "bool"）时，按真值转成 true/false 而不是 1/0
Variant convByDecl(TokenType t, Variant v, bool nullable, bool asBool = false)
{
    if (nullable && v.tag == Variant::TAG_NULL) return v;
    if (asBool && t == TOK_INT) return Variant::makeBool(isTruthy(v));
    return typedByDecl(t, v);
}

// ---------- 字符（chr）相关 ----------
// chr 存的是「一个字符」的 UTF-8 串：'a' 是 1 字节，'中' 是 3 字节。
// 取第 i 个字符：单字节和多字节都返回 chr
Variant utf8AtVariant(const std::string &s, long long i)
{
    size_t pos = utf8Offset(s, i);
    if (pos == (size_t)-1) return Variant(0LL);
    return Variant::makeChar(s.substr(pos, utf8CharLen((unsigned char)s[pos])));
}

// 把第 i 个字符替换成 repl（repl 只取第一个字符）
bool utf8Set(std::string &s, long long i, const std::string &repl)
{
    size_t pos = utf8Offset(s, i);
    if (pos == (size_t)-1) return false;
    s.replace(pos, utf8CharLen((unsigned char)s[pos]), repl);
    return true;
}

// 把值当成一个字符（字符串）用：写字符串元素时用
std::string toCharString(Variant v)
{
    if (v.tag == Variant::TAG_CHR) return std::get<std::string>(v.data);
    if (v.tag == Variant::TAG_STR)
    {
        const std::string &s = std::get<std::string>(v.data);
        if (s.empty()) return std::string();
        return s.substr(0, utf8CharLen((unsigned char)s[0]));
    }
    return utf8Encode(toInt(v));
}

// 把一段 token 当表达式求值（默认参数、f-string 之类的「延迟求值」用）
Variant evalTokenExpr(const std::vector<Token> &toks, bool &ok);

// 按参数表建一帧：默认值 / 可变参数打包 / lambda 捕获的变量垫在后面（参数优先）
// given 非空时表示「哪些实参真的给了」（命名实参允许中间空着，走默认值）
std::vector<Var> buildFrame(const FuncDef &def, const std::vector<Variant> &args,
                            const std::vector<char> *given = nullptr)
{
    std::vector<Var> fr;
    size_t fixedNp = def.varargs ? (def.params.size() ? def.params.size() - 1 : 0) : def.params.size();
    auto hasArg = [&](size_t k) {
        if (given) return k < given->size() && (*given)[k];
        return k < args.size();
    };
    for (size_t k = 0; k < fixedNp; k++)
    {
        Variant av(0LL);
        if (hasArg(k)) av = args[k];
        else if (k < def.hasDefault.size() && def.hasDefault[k])
        {
            // 默认值在「已经填好前面参数」的帧里现场算，所以能写 int b = a * 2
            if (k < def.defaultToks.size() && !def.defaultToks[k].empty())
            {
                frames.push_back(fr);
                frameLevel.push_back(false);
                bool ok = false;
                av = evalTokenExpr(def.defaultToks[k], ok);
                frames.pop_back();
                frameLevel.pop_back();
            }
            else av = def.defaults[k];
        }
        bool uniP = (k < def.paramTypeName.size() && def.paramTypeName[k].find('|') != std::string::npos);
        fr.push_back(makeVar(def.params[k].second,
                             uniP ? av : convByDecl(def.params[k].first, av,
                                        k < def.paramNullable.size() && def.paramNullable[k])));
    }
    if (def.varargs && !def.params.empty())
    {
        ArrayT rest;
        for (size_t k = fixedNp; k < args.size(); k++)
        {
            if (given && !(k < given->size() && (*given)[k])) continue;
            rest.push_back(args[k]);
        }
        fr.push_back(makeVar(def.params.back().second, Variant(rest)));
    }
    // 闭包：引用捕获的走盒子（和外层是同一份），其余老路径按值塞进来
    for (auto &kv : def.capBox)
    {
        Var v;
        v.name = kv.first;
        v.box = kv.second;
        fr.push_back(std::move(v));
    }
    for (auto &kv : def.captured)
        if (def.capBox.find(kv.first) == def.capBox.end())
            fr.push_back(makeVar(kv.first, kv.second));
    return fr;
}

// ---------- 下标统一读写（数组 / 字典 / 字符串通吃）----------
Variant elemCopyKey(Variant *slot, const Variant &key, const std::string &name, bool quiet)
{
    if (!slot) return Variant(0LL);
    if (slot->tag == Variant::TAG_ARRAY)
    {
        ArrayT &a = arrOf(*slot);
        long long i = normIdx(toInt(key), (long long)a.size());
        if (i < 0 || i >= (long long)a.size())
        {
            if (g_exec && !quiet) perr("index %lld out of range (size %d)\n", toInt(key), (int)a.size());
            return Variant(0LL);
        }
        return a[i];
    }
    if (slot->tag == Variant::TAG_DICT)
    {
        Variant *p = elemRef(slot, key, false);
        return p ? *p : Variant::makeNull();
    }
    if (slot->tag == Variant::TAG_OBJ)
    {
        Variant *p = elemRef(slot, key, false);
        return p ? *p : Variant::makeNull();
    }
    if (slot->tag == Variant::TAG_STR)
    {
        std::string &s = std::get<std::string>(slot->data);
        long long i = normIdx(toInt(key), (long long)utf8Len(s));
        if (i < 0 || i >= (long long)utf8Len(s))
        {
            if (g_exec && !quiet) perr("index %lld out of range (size %d)\n", toInt(key), utf8Len(s));
            return Variant(0LL);
        }
        return utf8AtVariant(s, i);
    }
    if (g_exec) perr("%s is not indexable\n", name.c_str());
    return Variant(0LL);
}

bool elemWriteKey(Variant *slot, const Variant &key, Variant val)
{
    if (!slot) return false;
    if (slot->tag == Variant::TAG_ARRAY)
    {
        ArrayT &a = arrOf(*slot);
        long long n0 = (long long)a.size();
        long long i = toInt(key);
        if (i < 0) i = normIdx(i, n0);
        // a[len] = v 当作压入：按行构造二维表、DP 表全靠它，否则得先 push 占位
        if (i == n0) { a.push_back(std::move(val)); return true; }
        if (i < 0 || i > n0) return false;
        a[i] = std::move(val);
        return true;
    }
    if (slot->tag == Variant::TAG_DICT)
    {
        dictOf(*slot)[toStr(key)] = std::move(val);
        return true;
    }
    if (slot->tag == Variant::TAG_OBJ)
    {
        objRef(slot).fields[toStr(key)] = std::move(val);
        return true;
    }
    if (slot->tag == Variant::TAG_STR)
        return utf8Set(std::get<std::string>(slot->data), normIdx(toInt(key), (long long)utf8Len(std::get<std::string>(slot->data))), toCharString(val));
    return false;
}

// 把任意值当成一个字符：数字 -> 码点，字符串 -> 首字符，chr -> 原样
Variant makeChr(Variant v)
{
    if (v.tag == Variant::TAG_CHR) return v;
    if (v.tag == Variant::TAG_ARRAY)
    {
        if (g_exec) perr("cannot convert array to chr\n");
        return Variant::makeChar(std::string(1, '\0'));
    }
    if (v.tag == Variant::TAG_STR)
        return Variant::makeChar(toCharString(v));
    return Variant::makeChar(utf8Encode(toInt(v)));
}

// ---------- TCP socket ----------
#ifndef ESC_WASM
#ifdef _WIN32
typedef SOCKET EscSock;
#define ESC_BAD_SOCK INVALID_SOCKET
#else
typedef int EscSock;
#define ESC_BAD_SOCK (-1)
#endif

static std::map<long long, EscSock> g_socks;
static long long g_sockSeq = 0;

static void escSockInit()
{
#ifdef _WIN32
    static bool done = false;
    if (!done)
    {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
        done = true;
    }
#endif
}

static long long sockRegister(EscSock s)
{
    if (s == ESC_BAD_SOCK) return -1;
    long long id = ++g_sockSeq;
    g_socks[id] = s;
    return id;
}

static EscSock sockGet(long long id)
{
    std::map<long long, EscSock>::iterator it = g_socks.find(id);
    if (it == g_socks.end()) return ESC_BAD_SOCK;
    return it->second;
}

static void sockHardClose(EscSock s)
{
#ifdef _WIN32
    closesocket(s);
#else
    ::close(s);
#endif
}

static void sockCloseId(long long id)
{
    std::map<long long, EscSock>::iterator it = g_socks.find(id);
    if (it == g_socks.end()) return;
    sockHardClose(it->second);
    g_socks.erase(it);
}

static void sockSetTimeout(EscSock s, int ms)
{
#ifdef _WIN32
    DWORD tv = (DWORD)(ms > 0 ? ms : 1);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));
#else
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    if (ms <= 0) { tv.tv_sec = 0; tv.tv_usec = 1000; }
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}
#endif

// ---------- 跨进程文件锁（async / thread 都是独立进程，互斥要靠它） ----------
#ifndef ESC_WASM
static std::map<long long, long long> g_locks;
static long long g_lockSeq = 0;

// 返回锁句柄（>=1），拿不到返回 -1。timeoutMs <= 0 表示一直等到拿到
static long long escLockFile(const std::string &path, int timeoutMs)
{
#ifdef _WIN32
    // 独占打开：能打开=拿到锁，关句柄=释放。跨进程可靠，不依赖 LockFileEx 的区域锁
    DWORD t0 = GetTickCount();
    HANDLE h = INVALID_HANDLE_VALUE;
    for (;;)
    {
        h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        if (timeoutMs > 0 && (int)(GetTickCount() - t0) > timeoutMs)
        {
            if (getenv("ESC_LOCK_DEBUG"))
                fprintf(stderr, "[lock] open failed, err=%lu path=%s\n", (unsigned long)GetLastError(), path.c_str());
            return -1;
        }
        Sleep(5);
    }
    {
        long long id = ++g_lockSeq;
        g_locks[id] = (long long)(intptr_t)h;
        return id;
    }
#else
    int fd = open(path.c_str(), O_RDWR | O_CREAT, 0666);
    if (fd < 0) return -1;
    long long waited = 0;
    for (;;)
    {
        // 用 fcntl 记录锁而不是 flock()：macOS 的 <sys/file.h> 把 struct flock 提到了普通命名空间，
        // 同一个名字的 flock() 函数会被类型名遮蔽，clang 直接报 "no matching constructor"。
        struct flock fl;
        memset(&fl, 0, sizeof(fl));
        fl.l_type = F_WRLCK;
        fl.l_whence = SEEK_SET;
        fl.l_start = 0;
        fl.l_len = 0;
        if (fcntl(fd, F_SETLK, &fl) == 0)
        {
            long long id = ++g_lockSeq;
            g_locks[id] = (long long)fd;
            return id;
        }
        if (timeoutMs > 0 && waited > timeoutMs) { ::close(fd); return -1; }
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 5000000;
        nanosleep(&ts, NULL);
        waited += 5;
    }
#endif
}

static bool escUnlockFile(long long id)
{
    std::map<long long, long long>::iterator it = g_locks.find(id);
    if (it == g_locks.end()) return false;
#ifdef _WIN32
    HANDLE h = (HANDLE)(intptr_t)it->second;
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    UnlockFileEx(h, 0, 1, 0, &ov);
    CloseHandle(h);
#else
    int fd = (int)it->second;
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_UNLCK;
    fl.l_whence = SEEK_SET;
    fl.l_start = 0;
    fl.l_len = 0;
    fcntl(fd, F_SETLK, &fl);
    ::close(fd);
#endif
    g_locks.erase(it);
    return true;
}
#endif

// ---------- HTTPS：Windows 走 WinHTTP、Linux/macOS 走 libcurl，全是动态加载 ----------
// 内置 tcp* 只到明文。为了守住「单文件、零依赖」，这里不静态链接任何 TLS 库：
// 用到时 LoadLibrary / dlopen 拿函数指针，缺库就返回一句人话，不崩。
// 只做一次请求、不跟重定向（跟随交给 lib/http.esc 的循环，那边已经有 3xx 处理）。
#ifndef ESC_WASM

struct HttpsResp {
    bool ok = false;
    int status = 0;
    std::string headers;        // 原始响应头（CRLF 分隔）
    std::string body;
    std::string err;
};

struct HsUrl {
    bool https = false;
    std::string host;
    int port = 80;
    std::string target;
};

static bool hsParseUrl(const std::string &url, HsUrl &o)
{
    size_t sp = url.find("://");
    if (sp == std::string::npos) return false;
    std::string scheme = url.substr(0, sp);
    for (size_t i = 0; i < scheme.size(); i++)
        scheme[i] = (char)tolower((unsigned char)scheme[i]);
    if (scheme == "https") o.https = true;
    else if (scheme == "http") o.https = false;
    else return false;
    std::string rest = url.substr(sp + 3);
    size_t hash = rest.find('#');
    if (hash != std::string::npos) rest = rest.substr(0, hash);
    size_t slash = rest.find('/');
    std::string hp = (slash == std::string::npos) ? rest : rest.substr(0, slash);
    o.target = (slash == std::string::npos) ? "/" : rest.substr(slash);
    size_t at = hp.rfind('@');
    if (at != std::string::npos) hp = hp.substr(at + 1);
    o.port = o.https ? 443 : 80;
    size_t colon = hp.rfind(':');
    if (colon != std::string::npos && colon + 1 < hp.size())
    {
        bool digits = true;
        for (size_t i = colon + 1; i < hp.size(); i++)
            if (!isdigit((unsigned char)hp[i])) { digits = false; break; }
        if (digits)
        {
            o.port = atoi(hp.c_str() + colon + 1);
            hp = hp.substr(0, colon);
        }
    }
    o.host = hp;
    return !o.host.empty();
}

#ifdef _WIN32
typedef void *HINTERNET_;
typedef HINTERNET_ (__stdcall *pFnHsOpen)(const wchar_t *, unsigned long, const wchar_t *, const wchar_t *, unsigned long);
typedef HINTERNET_ (__stdcall *pFnHsConnect)(HINTERNET_, const wchar_t *, unsigned short, unsigned long);
typedef HINTERNET_ (__stdcall *pFnHsOpenReq)(HINTERNET_, const wchar_t *, const wchar_t *, const wchar_t *, const wchar_t *, const wchar_t **, unsigned long);
typedef int (__stdcall *pFnHsAddHdr)(HINTERNET_, const wchar_t *, unsigned long, unsigned long);
typedef int (__stdcall *pFnHsSend)(HINTERNET_, const wchar_t *, unsigned long, void *, unsigned long, unsigned long, size_t);
typedef int (__stdcall *pFnHsRecv)(HINTERNET_, void *);
typedef int (__stdcall *pFnHsQueryHdr)(HINTERNET_, unsigned long, const wchar_t *, void *, unsigned long *, unsigned long *);
typedef int (__stdcall *pFnHsRead)(HINTERNET_, void *, unsigned long, unsigned long *);
typedef int (__stdcall *pFnHsClose)(HINTERNET_);
typedef int (__stdcall *pFnHsTimeouts)(HINTERNET_, int, int, int, int);

struct HsWinApi {
    bool ok = false;
    pFnHsOpen open = nullptr;
    pFnHsConnect connect = nullptr;
    pFnHsOpenReq openReq = nullptr;
    pFnHsAddHdr addHdr = nullptr;
    pFnHsSend send = nullptr;
    pFnHsRecv recv = nullptr;
    pFnHsQueryHdr queryHdr = nullptr;
    pFnHsRead read = nullptr;
    pFnHsClose close = nullptr;
    pFnHsTimeouts timeouts = nullptr;
};

static HsWinApi g_hsWin;
static bool g_hsWinTried = false;

static void hsWinLoad()
{
    if (g_hsWinTried) return;
    g_hsWinTried = true;
    HMODULE lib = LoadLibraryA("winhttp.dll");
    if (!lib) return;
    g_hsWin.open = (pFnHsOpen)GetProcAddress(lib, "WinHttpOpen");
    g_hsWin.connect = (pFnHsConnect)GetProcAddress(lib, "WinHttpConnect");
    g_hsWin.openReq = (pFnHsOpenReq)GetProcAddress(lib, "WinHttpOpenRequest");
    g_hsWin.addHdr = (pFnHsAddHdr)GetProcAddress(lib, "WinHttpAddRequestHeaders");
    g_hsWin.send = (pFnHsSend)GetProcAddress(lib, "WinHttpSendRequest");
    g_hsWin.recv = (pFnHsRecv)GetProcAddress(lib, "WinHttpReceiveResponse");
    g_hsWin.queryHdr = (pFnHsQueryHdr)GetProcAddress(lib, "WinHttpQueryHeaders");
    g_hsWin.read = (pFnHsRead)GetProcAddress(lib, "WinHttpReadData");
    g_hsWin.close = (pFnHsClose)GetProcAddress(lib, "WinHttpCloseHandle");
    g_hsWin.timeouts = (pFnHsTimeouts)GetProcAddress(lib, "WinHttpSetTimeouts");
    g_hsWin.ok = g_hsWin.open && g_hsWin.connect && g_hsWin.openReq && g_hsWin.send &&
                 g_hsWin.recv && g_hsWin.queryHdr && g_hsWin.read && g_hsWin.close;
}

static bool hsWinHttp(const HsUrl &u, const std::string &method,
                      const std::vector<std::pair<std::string, std::string>> &hdrs,
                      const std::string &body, int timeoutMs, HttpsResp &out)
{
    hsWinLoad();
    if (!g_hsWin.ok)
    {
        out.err = "winhttp.dll 加载失败";
        return false;
    }
    int wn = MultiByteToWideChar(65001, 0, u.host.c_str(), (int)u.host.size(), nullptr, 0);
    std::wstring hostW((size_t)(wn > 0 ? wn : 0), L'\0');
    if (wn > 0) MultiByteToWideChar(65001, 0, u.host.c_str(), (int)u.host.size(), &hostW[0], wn);

    int mn = MultiByteToWideChar(65001, 0, method.c_str(), (int)method.size(), nullptr, 0);
    std::wstring methodW((size_t)(mn > 0 ? mn : 0), L'\0');
    if (mn > 0) MultiByteToWideChar(65001, 0, method.c_str(), (int)method.size(), &methodW[0], mn);

    int tn = MultiByteToWideChar(65001, 0, u.target.c_str(), (int)u.target.size(), nullptr, 0);
    std::wstring targetW((size_t)(tn > 0 ? tn : 0), L'\0');
    if (tn > 0) MultiByteToWideChar(65001, 0, u.target.c_str(), (int)u.target.size(), &targetW[0], tn);

    std::wstring hdrW;
    for (size_t i = 0; i < hdrs.size(); i++)
    {
        std::string line = hdrs[i].first + ": " + hdrs[i].second + "\r\n";
        int n = MultiByteToWideChar(65001, 0, line.c_str(), (int)line.size(), nullptr, 0);
        if (n > 0)
        {
            std::wstring w((size_t)n, L'\0');
            MultiByteToWideChar(65001, 0, line.c_str(), (int)line.size(), &w[0], n);
            hdrW += w;
        }
    }

    HINTERNET_ ses = g_hsWin.open(L"EasyScript/1.0", 0 /*DEFAULT_PROXY*/, nullptr, nullptr, 0);
    if (!ses) { out.err = "WinHttpOpen 失败"; return false; }
    if (g_hsWin.timeouts) g_hsWin.timeouts(ses, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    HINTERNET_ con = g_hsWin.connect(ses, hostW.c_str(), (unsigned short)u.port, 0);
    if (!con)
    {
        g_hsWin.close(ses);
        out.err = "连接 " + u.host + ":" + std::to_string(u.port) + " 失败";
        return false;
    }

    unsigned long flags = u.https ? 0x00800000UL /*SECURE*/ : 0UL;
    HINTERNET_ req = g_hsWin.openReq(con, methodW.c_str(), targetW.c_str(), nullptr, nullptr, nullptr, flags);
    if (!req)
    {
        g_hsWin.close(con);
        g_hsWin.close(ses);
        out.err = "WinHttpOpenRequest 失败";
        return false;
    }
    if (g_hsWin.addHdr && !hdrW.empty())
        g_hsWin.addHdr(req, hdrW.c_str(), (unsigned long)-1, 0x20000000UL /*ADD*/);

    void *bodyPtr = body.empty() ? nullptr : (void *)body.data();
    unsigned long bodyLen = (unsigned long)body.size();
    if (!g_hsWin.send(req, nullptr, (unsigned long)-1, bodyPtr, bodyLen, bodyLen, 0))
    {
        g_hsWin.close(req);
        g_hsWin.close(con);
        g_hsWin.close(ses);
        out.err = "WinHttpSendRequest 失败（域名解析 / TLS 握手 / 连接被拒）";
        return false;
    }
    if (!g_hsWin.recv(req, nullptr))
    {
        g_hsWin.close(req);
        g_hsWin.close(con);
        g_hsWin.close(ses);
        out.err = "WinHttpReceiveResponse 失败";
        return false;
    }

    unsigned long code = 0;
    unsigned long len = sizeof(code);
    // dwInfoLevel 里带 WINHTTP_QUERY_FLAG_NUMBER，第 6 个参数是 lpdwIndex（不用，给 nullptr）
    g_hsWin.queryHdr(req, 19 /*STATUS_CODE*/ | 0x20000000UL /*NUMBER*/, nullptr, &code, &len, nullptr);
    out.status = (int)code;

    unsigned long hlen = 0;
    g_hsWin.queryHdr(req, 22 /*RAW_HEADERS_CRLF*/, nullptr, nullptr, &hlen, nullptr);
    if (hlen > 4)
    {
        std::wstring wh(hlen / sizeof(wchar_t) + 1, L'\0');
        unsigned long got = hlen;
        if (g_hsWin.queryHdr(req, 22, nullptr, &wh[0], &got, nullptr) && got > 0)
        {
            int n = WideCharToMultiByte(65001, 0, wh.c_str(), (int)(got / sizeof(wchar_t)), nullptr, 0, nullptr, nullptr);
            if (n > 0)
            {
                std::string h8((size_t)n, '\0');
                WideCharToMultiByte(65001, 0, wh.c_str(), (int)(got / sizeof(wchar_t)), &h8[0], n, nullptr, nullptr);
                out.headers = h8;
            }
        }
    }

    char buf[8192];
    while (true)
    {
        unsigned long n = 0;
        if (!g_hsWin.read(req, buf, sizeof(buf), &n)) break;
        if (n == 0) break;
        out.body.append(buf, n);
    }

    g_hsWin.close(req);
    g_hsWin.close(con);
    g_hsWin.close(ses);
    out.ok = true;
    return true;
}
#else
// Linux / macOS：dlopen libcurl，只用到 easy 接口那几个函数
#include <dlfcn.h>

typedef void CURL_;
struct curl_slist;
typedef int (*pFnCurlInit)(void **);
typedef int (*pFnCurlSetopt)(CURL_ *, int, ...);
typedef int (*pFnCurlPerform)(CURL_ *);
typedef int (*pFnCurlGetinfo)(CURL_ *, int, ...);
typedef void (*pFnCurlCleanup)(CURL_ *);
typedef struct curl_slist *(*pFnCurlSlistAppend)(struct curl_slist *, const char *);
typedef void (*pFnCurlSlistFreeAll)(struct curl_slist *);

struct HsCurlApi {
    bool ok = false;
    pFnCurlInit init = nullptr;
    pFnCurlSetopt setopt = nullptr;
    pFnCurlPerform perform = nullptr;
    pFnCurlGetinfo getinfo = nullptr;
    pFnCurlCleanup cleanup = nullptr;
    pFnCurlSlistAppend slistAppend = nullptr;
    pFnCurlSlistFreeAll slistFree = nullptr;
};

static HsCurlApi g_hsCurl;
static bool g_hsCurlTried = false;

static void hsCurlLoad()
{
    if (g_hsCurlTried) return;
    g_hsCurlTried = true;
    void *lib = dlopen("libcurl.so.4", RTLD_LAZY);
    if (!lib) lib = dlopen("libcurl.so", RTLD_LAZY);
    if (!lib) lib = dlopen("libcurl.dylib", RTLD_LAZY);
    if (!lib) return;
    g_hsCurl.init = (pFnCurlInit)dlsym(lib, "curl_easy_init");
    g_hsCurl.setopt = (pFnCurlSetopt)dlsym(lib, "curl_easy_setopt");
    g_hsCurl.perform = (pFnCurlPerform)dlsym(lib, "curl_easy_perform");
    g_hsCurl.getinfo = (pFnCurlGetinfo)dlsym(lib, "curl_easy_getinfo");
    g_hsCurl.cleanup = (pFnCurlCleanup)dlsym(lib, "curl_easy_cleanup");
    g_hsCurl.slistAppend = (pFnCurlSlistAppend)dlsym(lib, "curl_slist_append");
    g_hsCurl.slistFree = (pFnCurlSlistFreeAll)dlsym(lib, "curl_slist_free_all");
    g_hsCurl.ok = g_hsCurl.init && g_hsCurl.setopt && g_hsCurl.perform &&
                  g_hsCurl.getinfo && g_hsCurl.cleanup;
}

static size_t hsCurlWrite(char *ptr, size_t size, size_t nmemb, void *ud)
{
    std::string *s = (std::string *)ud;
    s->append(ptr, size * nmemb);
    return size * nmemb;
}

static bool hsCurl(const HsUrl &u, const std::string &method,
                   const std::vector<std::pair<std::string, std::string>> &hdrs,
                   const std::string &body, int timeoutMs, HttpsResp &out)
{
    hsCurlLoad();
    if (!g_hsCurl.ok)
    {
        out.err = "找不到 libcurl（装 curl 或改用 download / fetch）";
        return false;
    }
    CURL_ *h = nullptr;
    if (g_hsCurl.init((void **)&h) != 0 || !h)
    {
        out.err = "curl_easy_init 失败";
        return false;
    }
    g_hsCurl.setopt(h, 10002 /*URL*/, u.https ? ("https://" + u.host + (u.port == 443 ? "" : ":" + std::to_string(u.port)) + u.target).c_str()
                                              : ("http://" + u.host + (u.port == 80 ? "" : ":" + std::to_string(u.port)) + u.target).c_str());
    g_hsCurl.setopt(h, 20011 /*WRITEFUNCTION*/, hsCurlWrite);
    g_hsCurl.setopt(h, 10001 /*WRITEDATA*/, &out.body);
    g_hsCurl.setopt(h, 52 /*FOLLOWLOCATION*/, 0L);
    g_hsCurl.setopt(h, 155 /*TIMEOUT_MS*/, (long)timeoutMs);
    if (method != "GET") g_hsCurl.setopt(h, 10036 /*CUSTOMREQUEST*/, method.c_str());
    if (!body.empty())
    {
        g_hsCurl.setopt(h, 10015 /*POSTFIELDS*/, body.c_str());
        g_hsCurl.setopt(h, 60 /*POSTFIELDSIZE*/, (long)body.size());
    }
    struct curl_slist *slist = nullptr;
    if (g_hsCurl.slistAppend)
        for (size_t i = 0; i < hdrs.size(); i++)
            slist = g_hsCurl.slistAppend(slist, (hdrs[i].first + ": " + hdrs[i].second).c_str());
    if (slist) g_hsCurl.setopt(h, 10023 /*HTTPHEADER*/, slist);

    int rc = g_hsCurl.perform(h);
    long code = 0;
    g_hsCurl.getinfo(h, 0x200002 /*RESPONSE_CODE*/, &code);
    out.status = (int)code;
    if (slist && g_hsCurl.slistFree) g_hsCurl.slistFree(slist);
    g_hsCurl.cleanup(h);
    if (rc != 0)
    {
        out.err = "curl 错误码 " + std::to_string(rc);
        return false;
    }
    out.ok = true;
    return true;
}
#endif

static bool hsDo(const std::string &url, const std::string &method,
                 const std::vector<std::pair<std::string, std::string>> &hdrs,
                 const std::string &body, int timeoutMs, HttpsResp &out)
{
    HsUrl u;
    if (!hsParseUrl(url, u))
    {
        out.err = "not an http(s) url: " + url;
        return false;
    }
    if (!u.https)
    {
        out.err = "use tcp* or lib/http.esc for plain http";
        return false;
    }
#ifdef _WIN32
    return hsWinHttp(u, method, hdrs, body, timeoutMs, out);
#else
    return hsCurl(u, method, hdrs, body, timeoutMs, out);
#endif
}

#endif   // ESC_WASM

// ---------- sqlite3：动态加载，缺 dll 只是不可用，不占解释器体积 ----------
#ifndef ESC_WASM
#ifdef _WIN32
typedef HMODULE SqlLibH;
#else
#include <dlfcn.h>
typedef void *SqlLibH;
#endif

struct SqlApi {
    bool ok = false;
    int (*open)(const char *, void **) = nullptr;
    int (*close)(void *) = nullptr;
    int (*exec)(void *, const char *, void *, void *, char **) = nullptr;
    int (*prepare)(void *, const char *, int, void **, const char **) = nullptr;
    int (*step)(void *) = nullptr;
    int (*finalize)(void *) = nullptr;
    int (*colCount)(void *) = nullptr;
    const char *(*colName)(void *, int) = nullptr;
    int (*colType)(void *, int) = nullptr;
    long long (*colInt)(void *, int) = nullptr;
    double (*colDouble)(void *, int) = nullptr;
    const unsigned char *(*colText)(void *, int) = nullptr;
    int (*changes)(void *) = nullptr;
};

static SqlApi g_sql;
static bool g_sqlTried = false;

static void *sqlSym(SqlLibH lib, const char *name)
{
#ifdef _WIN32
    return (void *)GetProcAddress(lib, name);
#else
    return dlsym(lib, name);
#endif
}

static void sqlLoad()
{
    if (g_sqlTried) return;
    g_sqlTried = true;
    SqlLibH lib = nullptr;
#ifdef _WIN32
    lib = LoadLibraryA("sqlite3.dll");
    if (!lib) lib = LoadLibraryA("sqlite3_x64.dll");
#else
#ifdef __APPLE__
    lib = dlopen("libsqlite3.dylib", RTLD_LAZY);
    if (!lib) lib = dlopen("/usr/lib/libsqlite3.dylib", RTLD_LAZY);
#else
    lib = dlopen("libsqlite3.so.0", RTLD_LAZY);
    if (!lib) lib = dlopen("libsqlite3.so", RTLD_LAZY);
#endif
#endif
    if (!lib) return;
    g_sql.open = (int (*)(const char *, void **))sqlSym(lib, "sqlite3_open");
    g_sql.close = (int (*)(void *))sqlSym(lib, "sqlite3_close");
    g_sql.exec = (int (*)(void *, const char *, void *, void *, char **))sqlSym(lib, "sqlite3_exec");
    g_sql.prepare = (int (*)(void *, const char *, int, void **, const char **))sqlSym(lib, "sqlite3_prepare_v2");
    g_sql.step = (int (*)(void *))sqlSym(lib, "sqlite3_step");
    g_sql.finalize = (int (*)(void *))sqlSym(lib, "sqlite3_finalize");
    g_sql.colCount = (int (*)(void *))sqlSym(lib, "sqlite3_column_count");
    g_sql.colName = (const char *(*)(void *, int))sqlSym(lib, "sqlite3_column_name");
    g_sql.colType = (int (*)(void *, int))sqlSym(lib, "sqlite3_column_type");
    g_sql.colInt = (long long (*)(void *, int))sqlSym(lib, "sqlite3_column_int64");
    g_sql.colDouble = (double (*)(void *, int))sqlSym(lib, "sqlite3_column_double");
    g_sql.colText = (const unsigned char *(*)(void *, int))sqlSym(lib, "sqlite3_column_text");
    g_sql.changes = (int (*)(void *))sqlSym(lib, "sqlite3_changes");
    g_sql.ok = g_sql.open && g_sql.close && g_sql.exec && g_sql.prepare && g_sql.step &&
               g_sql.finalize && g_sql.colCount && g_sql.colName && g_sql.colType &&
               g_sql.colInt && g_sql.colDouble && g_sql.colText && g_sql.changes;
}

static std::map<long long, void *> g_dbs;
static long long g_dbSeq = 0;
#endif

// ---------- 字符串 / 通用内建 ----------
bool isBuiltinName(const std::string &n)
{
    // 以前是一长串 n == "..." 比较：每个标识符都要走 100 多次 strcmp，
    // 循环里逐个标识符探测时这是最大的一笔固定开销。改成哈希表查一次。
    static const std::unordered_set<std::string> kSet{
        "len", "substr", "upper", "lower",
        "split", "join", "find", "trim", "replace",
        "writeFile", "appendFile", "readText", "import", "readBin", "writeBin",
        "tcpConnect", "tcpListen", "tcpAccept", "tcpSend", "tcpRecv", "tcpClose", "tcpTimeout", "lockFile", "unlockFile", "sqliteOpen", "sqliteClose", "sqliteExec", "sqliteQuery", "sqliteErr", "sqliteChanges",
        "exit", "type", "typeof", "format", "tuple", "httpsRequest",
        "getenv", "readDir", "exists", "fileSize",
        "removeFile", "renameFile", "mkdir",
        "now", "nowMs", "timeParts", "sleep",
        "makeTime", "cwd", "isDir", "isFile", "ord",
        "abs", "min", "max", "pow", "decimal", "dec", "floor",
        "ceil", "round", "sqrt", "clamp", "assert", "panic",
        "sin", "cos", "tan", "asin", "acos", "atan",
        "atan2", "hypot",
        "ln", "log", "log2", "log10", "exp", "cbrt",
        "factorial", "fac", "gcd", "lcm", "comb", "binom",
        "perm", "isPrime", "nextPrime",
        "limit",
        "winSupported", "winOpen", "winClose", "winClosed", "winPoll", "winClear",
        "winRect", "winLine", "winCircle", "winText", "winFlip",
        "winKey", "winMouseX", "winMouseY", "winMouseDown", "winClick",
        "winWidth", "winHeight", "winTime", "winFps", "winTitle",
        "range", "enumerate", "zip", "sorted", "sum",
        "set", "deepCopy", "spawn", "execOut", "system", "execCode", "interp",
        "rand", "randInt", "lastError", "stackTrace",
        "reMatch", "reFullMatch", "reFind", "reFindAll",
        "reReplace", "reReplaceFirst", "reSplit", "reGroups",
        "gc", "thread", "threadWait", "threadRunning",
        "worker", "workerReady", "workerWait", "workerResult", "workerCancel",
        "lock", "lockAcquire", "lockRelease", "atomic", "atomicAdd", "atomicGet", "atomicSet",
        "channel", "chanSend", "chanRecv", "chanTryRecv", "chanClose", "chanLen",
        "download", "fetch", "write"};
    return kSet.find(n) != kSet.end();
}

// ---------- 子进程（thread：每个「线程」一个独立解释器）---------
// 解释器的执行状态全是全局变量（frames / g_* / 生成器栈），真开 std::thread 会互相踩。
// 所以 thread() 起的是独立的 esc 进程：状态天然隔离、输出直接进同一个控制台，
// 代价是每个线程一份解释器内存（几十 MB 级），换来的是零改动、零风险的真并行。
#if !defined(_WIN32) && !defined(ESC_WASM)
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

struct ChildProc
{
    bool used = false;
    bool reaped = false;
    int code = 0;
    long long h = 0;          // Windows 是进程 HANDLE，POSIX 是 pid
};
static std::vector<ChildProc> g_childs;

static bool childValid(int id) { return id >= 1 && id <= (int)g_childs.size() && g_childs[id - 1].used; }

// 解释器自己的完整路径（子进程用它重启自己）
static std::string childSelfPath()
{
    char buf[4096];
#ifdef ESC_WASM
    (void)buf;   // 浏览器里没有「可执行的自己」，thread/async 用不了
#elif defined(_WIN32)
    unsigned long n = GetModuleFileNameA(nullptr, buf, sizeof(buf) - 1);
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)sizeof(buf) - 1;
    long n = (_NSGetExecutablePath(buf, &sz) == 0) ? (long)strlen(buf) : -1;
#else
    long n = (long)readlink("/proc/self/exe", buf, sizeof(buf) - 1);
#endif
#if !defined(ESC_WASM)
    if (n <= 0) return std::string();
    buf[n] = 0;
    return ansiToUtf8(std::string(buf));
#else
    return std::string();
#endif
}

static int childSpawn(const std::string &script, const std::vector<std::string> &extra)
{
    std::string self = childSelfPath();
    if (self.empty()) return -1;
#ifdef _WIN32
    std::string cmd = "\"" + ioPath(self) + "\" \"" + ioPath(script) + "\"";
    for (size_t i = 0; i < extra.size(); i++) cmd += " \"" + ioPath(extra[i]) + "\"";
    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return -1;
    CloseHandle(pi.hThread);
    g_childs.push_back(ChildProc{true, false, 0, (long long)(intptr_t)pi.hProcess});
#elif defined(ESC_WASM)
    (void)script; (void)extra;
    return -1;   // wasm 里起不了子进程
#else
    std::vector<char *> av;
    av.push_back((char *)self.c_str());
    av.push_back((char *)script.c_str());
    for (size_t i = 0; i < extra.size(); i++) av.push_back((char *)extra[i].c_str());
    av.push_back(nullptr);
    int pid = 0;
    if (posix_spawn(&pid, self.c_str(), nullptr, nullptr, av.data(), environ) != 0) return -1;
    g_childs.push_back(ChildProc{true, false, 0, (long long)pid});
#endif
    return (int)g_childs.size();
}

// 等某个子进程结束，返回退出码；重复调用返回同一个值
static int childWait(int id)
{
    if (!childValid(id)) return -1;
    ChildProc &c = g_childs[id - 1];
    if (c.reaped) return c.code;
    int code = -1;
#ifdef ESC_WASM
    (void)code;   // wasm 里根本起不了子进程
#elif defined(_WIN32)
    HANDLE hp = (HANDLE)(intptr_t)c.h;
    WaitForSingleObject(hp, INFINITE);
    DWORD rc = 0;
    if (GetExitCodeProcess(hp, &rc)) code = (int)rc;
    CloseHandle(hp);
#else
    int st = 0;
    if (waitpid((pid_t)c.h, &st, 0) != -1) code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
#endif
    c.code = code;
    c.reaped = true;
    return code;
}

// 还没结束就说 true；顺带把已结束的收掉
static bool childRunning(int id)
{
    if (!childValid(id)) return false;
    ChildProc &c = g_childs[id - 1];
    if (c.reaped) return false;
#ifdef ESC_WASM
    return false;
#elif defined(_WIN32)
    HANDLE hp = (HANDLE)(intptr_t)c.h;
    if (WaitForSingleObject(hp, 0) == WAIT_TIMEOUT) return true;
    DWORD rc = 0;
    if (GetExitCodeProcess(hp, &rc)) c.code = (int)rc;
    CloseHandle(hp);
    c.reaped = true;
#else
    int st = 0;
    pid_t r = waitpid((pid_t)c.h, &st, WNOHANG);
    if (r == 0) return true;
    c.code = (r == -1) ? -1 : (WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    c.reaped = true;
#endif
    return false;
}

// ---------- async 真并发 ----------
// 解释器状态全是全局变量，开 std::thread 会互相踩，所以 async 调用也走「独立进程」：
// 子进程带上 --async-run <函数> --async-out <临时文件> 运行同一份脚本（只解析不执行顶层），
// 单独调目标函数，把结果写进临时文件；父进程的 await 等到它结束再把结果读回来。
struct AsyncTask
{
    bool used = false;
    bool done = false;
    int childId = 0;
    std::string outFile;
};
static std::vector<AsyncTask> g_asyncTasks;

static std::string asyncTempFile()
{
    const char *t = getenv("TEMP");
    if (!t) t = getenv("TMPDIR");
    if (!t) t = "/tmp";
    static int seq = 0;
    seq++;
    return std::string(t) + "/esc_async_" + std::to_string((long long)seq) + "_" + std::to_string((long long)(size_t)&g_asyncTasks) + ".txt";
}

// 实参按 "类型:值" 编码成命令行字符串；只支持基本类型（进程间没法搬引用/对象图）
static std::string asyncEncArg(const Variant &v)
{
    if (v.tag == Variant::TAG_NULL) return "z:";
    if (v.tag == Variant::TAG_INT) return "i:" + std::to_string(std::get<long long>(v.data));
    if (v.tag == Variant::TAG_FLOAT)
    {
        char b[64];
        snprintf(b, sizeof b, "%.17g", std::get<double>(v.data));
        return "d:" + std::string(b);
    }
    if (v.tag == Variant::TAG_STR) return "s:" + std::get<std::string>(v.data);
    if (v.tag == Variant::TAG_CHR) return "s:" + std::get<std::string>(v.data);
    return "?";   // 数组/字典/对象这类跨进程搬不动
}

Variant asyncDecArg(const std::string &s)
{
    if (s.size() < 2) return Variant(std::string(""));
    std::string body = s.substr(2);
    if (s[0] == 'i') return Variant((long long)strtoll(body.c_str(), nullptr, 10));
    if (s[0] == 'd') return Variant(strtod(body.c_str(), nullptr));
    if (s[0] == 'z') return Variant::makeNull();
    return Variant(body);
}

// 结果文件格式：第一行是类型标记，后面是值
std::string asyncEncResult(const Variant &v)
{
    if (v.tag == Variant::TAG_NULL) return "z:\n";
    if (v.tag == Variant::TAG_INT) return "i\n" + std::to_string(std::get<long long>(v.data));
    if (v.tag == Variant::TAG_FLOAT)
    {
        char b[64];
        snprintf(b, sizeof b, "%.17g", std::get<double>(v.data));
        return "d\n" + std::string(b);
    }
    if (v.tag == Variant::TAG_STR) return "s\n" + std::get<std::string>(v.data);
    if (v.tag == Variant::TAG_CHR) return "s\n" + std::get<std::string>(v.data);
    return "s\n" + toStr(v);   // 别的类型按文本回传
}

Variant asyncDecResult(const std::string &txt)
{
    if (txt.empty()) return Variant::makeNull();
    size_t nl = txt.find('\n');
    std::string tag = txt.substr(0, nl);
    std::string body = (nl == std::string::npos) ? std::string() : txt.substr(nl + 1);
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) body.pop_back();
    if (tag == "i") return Variant((long long)strtoll(body.c_str(), nullptr, 10));
    if (tag == "d") return Variant(strtod(body.c_str(), nullptr));
    if (tag == "z") return Variant::makeNull();
    return Variant(body);
}

int asyncSpawn(const std::string &fn, const std::vector<Variant> &args)
{
    std::string self = childSelfPath();
    if (self.empty() || g_scriptFile.empty()) return -1;
    std::string outFile = asyncTempFile();
    std::vector<std::string> extra;
    extra.push_back("--async-run");
    extra.push_back(fn);
    extra.push_back("--async-out");
    extra.push_back(outFile);
    for (size_t i = 0; i < args.size(); i++) extra.push_back(asyncEncArg(args[i]));
#ifdef ESC_WASM
    return -1;
#elif defined(_WIN32)
    std::string cmd = "\"" + ioPath(self) + "\" \"" + ioPath(g_scriptFile) + "\"";
    for (size_t i = 0; i < extra.size(); i++) cmd += " \"" + ioPath(extra[i]) + "\"";
    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return -1;
    CloseHandle(pi.hThread);
    g_childs.push_back(ChildProc{true, false, 0, (long long)(intptr_t)pi.hProcess});
#else
    std::vector<char *> av;
    av.push_back((char *)self.c_str());
    av.push_back((char *)g_scriptFile.c_str());
    for (size_t i = 0; i < extra.size(); i++) av.push_back((char *)extra[i].c_str());
    av.push_back(nullptr);
    int pid = 0;
    if (posix_spawn(&pid, self.c_str(), nullptr, nullptr, av.data(), environ) != 0) return -1;
    g_childs.push_back(ChildProc{true, false, 0, (long long)pid});
#endif
    g_asyncTasks.push_back(AsyncTask{true, false, (int)g_childs.size(), outFile});
    return (int)g_asyncTasks.size();
}

// await 一个任务：等子进程结束，读结果文件
Variant asyncAwait(int id)
{
    if (id < 1 || id > (int)g_asyncTasks.size() || !g_asyncTasks[id - 1].used) return Variant::makeNull();
    AsyncTask &tk = g_asyncTasks[id - 1];
    if (!tk.done)
    {
        childWait(tk.childId);
        tk.done = true;
    }
    std::string txt;
    {
        std::ifstream f(ioPath(tk.outFile).c_str(), std::ios::binary);
        if (f) txt.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    std::string logTxt;
    {
        std::ifstream f(ioPath(tk.outFile + ".log").c_str(), std::ios::binary);
        if (f) logTxt.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    std::remove(ioPath(tk.outFile).c_str());
    std::remove(ioPath(tk.outFile + ".log").c_str());
    // 子进程里报错：把错误原文搬回父进程抛出去，别静默变成默认值
    if (!txt.empty() && txt[0] == 'e' && (txt.size() == 1 || txt[1] == '\n'))
    {
        std::string msg = txt.size() > 2 ? txt.substr(2) : std::string("async worker failed");
        EvalError er;
        er.msg = msg;
        throw er;
    }
    // 函数里打的 print 攒在日志里，到 await 这一行才吐出来（顺序和 await 对齐）
    if (!logTxt.empty())
    {
        // 子进程在 Windows 上写的是 CRLF，这里统一成 LF，跨平台 baseline 才一致
        std::string fixed;
        fixed.reserve(logTxt.size());
        for (size_t i = 0; i < logTxt.size(); i++)
        {
            if (logTxt[i] == '\r')
            {
                if (i + 1 < logTxt.size() && logTxt[i + 1] == '\n') continue;
                fixed += '\n';
            }
            else fixed += logTxt[i];
        }
        outEmit(fixed, 1);
    }
    return asyncDecResult(txt);
}

// str / int / float / chr 在语法里是关键字，但别名解析后要能当函数调，单独列出来
bool isCastName(const std::string &n)
{
    return n == "str" || n == "int" || n == "float" || n == "chr";
}

// 按字符取子串：从 start 开始取 count 个字符（count < 0 表示到结尾）
std::string utf8Substr(const std::string &s, long long start, long long count)
{
    long long n = utf8Len(s);
    if (start < 0) start = 0;
    if (start >= n) return "";
    long long end = (count < 0) ? n : start + count;
    if (end > n) end = n;
    if (end <= start) return "";
    size_t a = utf8Offset(s, start);
    if (a == (size_t)-1) return "";
    size_t b = (end >= n) ? s.size() : utf8Offset(s, end);
    if (b == (size_t)-1) b = s.size();
    return s.substr(a, b - a);
}

bool isBlankChar(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// a[st:en]：end 不含，负值从尾部算（Python 风格），越界自动夹紧
// 实现放在 Parser 之后（要 utf8Substr）

// switch 的 case 比较：数字之间按数值，字符串之间按文本
// 能按数值比大小的类型；指针 / 字典 / 函数只按文本比，
// 否则指针和 null 都会被 toInt 成 0，`p == null` 就永远成立了
bool isNumericKind(const Variant &v)
{
    return v.tag == Variant::TAG_INT || v.tag == Variant::TAG_FLOAT ||
           v.tag == Variant::TAG_BIG || v.tag == Variant::TAG_DEC ||
           v.tag == Variant::TAG_CHR || v.tag == Variant::TAG_NULL;
}

// 有一边是任意精度整数：走 BigInt 比较
static bool anyBig(const Variant &a, const Variant &b)
{
    return a.tag == Variant::TAG_BIG || b.tag == Variant::TAG_BIG;
}

bool eqVariant(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "==", ov)) return toInt(ov) != 0; }
    // null 只等于 null（空指针也算）：不再和 0 / "" 混为一谈
    bool aNull = (a.tag == Variant::TAG_NULL) ||
                 (a.tag == Variant::TAG_PTR && std::get<PtrT>(a.data).isNull);
    bool bNull = (b.tag == Variant::TAG_NULL) ||
                 (b.tag == Variant::TAG_PTR && std::get<PtrT>(b.data).isNull);
    if (aNull || bNull) return aNull && bNull;
    bool numeric = isNumericKind(a) && isNumericKind(b);
    if (numeric)
    {
        if (a.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_FLOAT)
            return toDouble(a) == toDouble(b);
        if (isDec(a) || isDec(b))
        {
            BigInt A, B; int S;
            decAlign(a, b, A, B, S);
            return BigInt::cmp(A, B) == 0;
        }
        if (anyBig(a, b)) return BigInt::cmp(toBig(a), toBig(b)) == 0;
        return toInt(a) == toInt(b);
    }
    return toStr(a) == toStr(b);
}

// 排序用的大小比较：数字之间按数值，其余按文本
bool variantLess(const Variant &a, const Variant &b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "<", ov)) return toInt(ov) != 0; }
    bool numeric = isNumericKind(a) && isNumericKind(b);
    if (numeric)
    {
        if (a.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_FLOAT)
            return toDouble(a) < toDouble(b);
        if (isDec(a) || isDec(b))
        {
            BigInt A, B; int S;
            decAlign(a, b, A, B, S);
            return BigInt::cmp(A, B) < 0;
        }
        if (anyBig(a, b)) return BigInt::cmp(toBig(a), toBig(b)) < 0;
        return toInt(a) < toInt(b);
    }
    return toStr(a) < toStr(b);
}

// ---------- 文件读写（脚本里能直接用）----------
// 打包模式：--build 时把脚本 import 的 .esc 库也编进 exe，exe 目录里没有 lib\ 也能跑
static std::string pathBaseName(const std::string &p)
{
    size_t s = p.find_last_of("\\/");
    return (s == std::string::npos) ? p : p.substr(s + 1);
}

// ---------- 字节码（IR）：预编译的 token 流 ----------
// --pack 出来的 exe = 解释器本体 + 尾部追加这份 blob：不装编译器也能出包，跑起来跳过词法分析
// blob 格式 v1："ESCB" + u32 版本 + u32 单位数 + 单位*；单位 = 路径 源码 token 数 token*，字符串一律 u32 长度 + 字节
struct BcUnit
{
    std::string path;             // 编译期的路径
    std::string base;             // 文件名，磁盘上找不到时按它兜底
    std::string src;              // 源码：报错要显示那一行
    std::vector<Token> toks;      // 预编译 token 流（末尾带 TOK_EOF）
};
static std::vector<BcUnit> g_bcUnits;
static std::map<std::string, int> g_bcByBase;
static std::map<std::string, int> g_bcByPath;
static int g_bcMainUnit = -1;     // 主脚本用第几个单位（-1 = 没走字节码）

static void bcPutU8(std::string &b, unsigned v) { b.push_back((char)(v & 0xFFu)); }
static void bcPutU32(std::string &b, unsigned v)
{
    for (int i = 0; i < 4; i++) b.push_back((char)((v >> (i * 8)) & 0xFFu));
}
static void bcPutU64(std::string &b, unsigned long long v)
{
    for (int i = 0; i < 8; i++) b.push_back((char)((v >> (i * 8)) & 0xFFull));
}
static void bcPutStr(std::string &b, const std::string &s)
{
    bcPutU32(b, (unsigned)s.size());
    b += s;
}

struct BcReader
{
    const std::string &b;
    size_t p;
    bool ok;
    explicit BcReader(const std::string &s) : b(s), p(0), ok(true) {}
    unsigned u8()
    {
        if (p + 1 > b.size()) { ok = false; return 0; }
        return (unsigned)(unsigned char)b[p++];
    }
    unsigned u32()
    {
        if (p + 4 > b.size()) { ok = false; return 0; }
        unsigned v = 0;
        for (int i = 0; i < 4; i++) v |= ((unsigned)(unsigned char)b[p + i]) << (i * 8);
        p += 4;
        return v;
    }
    unsigned long long u64()
    {
        if (p + 8 > b.size()) { ok = false; return 0; }
        unsigned long long v = 0;
        for (int i = 0; i < 8; i++) v |= ((unsigned long long)(unsigned char)b[p + i]) << (i * 8);
        p += 8;
        return v;
    }
    std::string str()
    {
        unsigned n = u32();
        if (!ok || p + n > b.size()) { ok = false; return std::string(); }
        std::string r = b.substr(p, n);
        p += n;
        return r;
    }
};

// 单个 token / 整条流：字节码和增量缓存共用一套字节格式
static void bcPutTok(std::string &out, const Token &t)
{
    bcPutU8(out, (unsigned)t.type);
    unsigned fl = 0;
    if (t.hasInt) fl |= 1u;
    if (t.isFloatLit) fl |= 2u;
    bcPutU8(out, fl);
    bcPutU32(out, (unsigned)t.line);
    bcPutU32(out, (unsigned)t.col);
    unsigned long long bits = 0;
    std::memcpy(&bits, &t.numberVal, sizeof(double));   // 存位模式，别走文本
    bcPutU64(out, bits);
    bcPutU64(out, (unsigned long long)t.intVal);
    bcPutStr(out, t.strVal);
}

static void bcPutToks(std::string &out, const std::vector<Token> &toks)
{
    bcPutU32(out, (unsigned)toks.size());
    for (size_t k = 0; k < toks.size(); k++) bcPutTok(out, toks[k]);
}

// 必须在 BcReader 定义之后调用
static bool bcGetToks(BcReader &r, std::vector<Token> &toks, unsigned tc)
{
    if (!r.ok || tc > 20000000u) return false;
    toks.clear();
    toks.reserve(tc);
    for (unsigned k = 0; k < tc; k++)
    {
        Token t;
        t.type = (TokenType)r.u8();
        unsigned fl = r.u8();
        t.hasInt = (fl & 1u) != 0;
        t.isFloatLit = (fl & 2u) != 0;
        t.line = (int)r.u32();
        t.col = (int)r.u32();
        unsigned long long bits = r.u64();
        std::memcpy(&t.numberVal, &bits, sizeof(double));
        t.intVal = (long long)r.u64();
        t.strVal = r.str();
        t.srcId = 0;
        if (!r.ok) return false;
        toks.push_back(t);
    }
    return true;
}

static std::string bcSerialize()
{
    std::string out;
    out += "ESCB";
    // 3：0.64.8 加了 TOK_UNTIL，TokenType 编号后移，旧 .escb 一律拒收
    bcPutU32(out, 3);
    bcPutU32(out, (unsigned)g_bcUnits.size());
    for (size_t i = 0; i < g_bcUnits.size(); i++)
    {
        BcUnit &u = g_bcUnits[i];
        bcPutStr(out, u.path);
        bcPutStr(out, u.src);
        bcPutToks(out, u.toks);
    }
    return out;
}

static bool bcDeserialize(const std::string &blob)
{
    if (blob.size() < 12 || blob.compare(0, 4, "ESCB") != 0) return false;
    BcReader r(blob);
    r.p = 4;
    if (r.u32() != 3) return false;
    unsigned n = r.u32();
    if (!r.ok || n == 0 || n > 100000) return false;
    g_bcUnits.clear();
    g_bcByBase.clear();
    g_bcByPath.clear();
    for (unsigned i = 0; i < n && r.ok; i++)
    {
        BcUnit u;
        u.path = r.str();
        u.src = r.str();
        unsigned tc = r.u32();
        if (!bcGetToks(r, u.toks, tc)) return false;
        u.base = pathBaseName(u.path);
        g_bcUnits.push_back(u);
    }
    if (!r.ok) return false;
    for (size_t i = 0; i < g_bcUnits.size(); i++)
        if (!g_bcUnits[i].base.empty() && !g_bcByBase.count(g_bcUnits[i].base))
            g_bcByBase[g_bcUnits[i].base] = (int)i;
    return !g_bcUnits.empty();
}

// ---------- 增量缓存：一个文件的 token 流按内容哈希落盘，改过的才重新词法化 ----------
static unsigned long long bcHash64(const std::string &s)
{
    unsigned long long h = 1469598103934665603ull;
    for (size_t i = 0; i < s.size(); i++)
    {
        h ^= (unsigned long long)(unsigned char)s[i];
        h *= 1099511628211ull;
    }
    h ^= (unsigned long long)s.size();
    h *= 1099511628211ull;
    return h;
}

static std::string bcHex64(unsigned long long v)
{
    char buf[24];
    snprintf(buf, sizeof buf, "%016llx", v);
    return std::string(buf);
}

// 缓存文件：ESCT + 版本 + token 数 + token 流
static bool bcCacheSave(const std::string &path, const std::vector<Token> &toks)
{
    std::string out = "ESCT";
    bcPutU32(out, 3);   // 3：TOK_UNTIL 之后 token 编号变了，旧缓存不能再读
    bcPutToks(out, toks);
    std::ofstream f(ioPath(path).c_str(), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(out.data(), (std::streamsize)out.size());
    return f.good();
}

static bool bcCacheLoad(const std::string &path, std::vector<Token> &toks)
{
    std::ifstream f(ioPath(path).c_str(), std::ios::binary);
    if (!f) return false;
    std::string blob((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (blob.size() < 12 || blob.compare(0, 4, "ESCT") != 0) return false;
    BcReader r(blob);
    r.p = 4;
    if (r.u32() != 3) return false;
    unsigned tc = r.u32();
    if (!bcGetToks(r, toks, tc)) return false;
    return r.p <= blob.size() && !toks.empty();
}

// token 里的 srcId 要跟着这次运行重新绑（跨进程的编号没意义）
static void bcBindSrcId(int unitIdx, int srcId)
{
    if (unitIdx < 0 || unitIdx >= (int)g_bcUnits.size()) return;
    for (size_t i = 0; i < g_bcUnits[unitIdx].toks.size(); i++)
        g_bcUnits[unitIdx].toks[i].srcId = srcId;
}

// 按文件名找单位；skipMain = 不要把主脚本当成被 import 的库
static int findBcUnitByBase(const std::string &base, bool skipMain)
{
    std::map<std::string, int>::iterator it = g_bcByBase.find(base);
    if (it == g_bcByBase.end()) return -1;
    if (skipMain && it->second == 0) return -1;
    return it->second;
}
#ifdef ESC_EMBED_LIBS
extern const char *g_embedLibs[][2];

static bool findEmbeddedLib(const std::string &path, std::string &out)
{
    std::string base = pathBaseName(path);
    for (int i = 0; g_embedLibs[i][0] != nullptr; i++)
        if (base == std::string(g_embedLibs[i][0]))
        {
            out = std::string(g_embedLibs[i][1]);
            return true;
        }
    return false;
}
#endif

bool loadSourceFile(const std::string &path, std::string &out)
{
    std::ifstream f(ioPath(path));
    if (!f.is_open())
    {
        // 磁盘上没有：先看字节码里有没有这个文件（--pack 出来的 exe 靠这个跑 import）
        {
            int bu = findBcUnitByBase(pathBaseName(path), true);
            if (bu >= 0) { out = g_bcUnits[bu].src; return true; }
        }
#ifdef ESC_EMBED_LIBS
        // 磁盘上没有这个 .esc，就用编进 exe 的那份
        if (path.size() > 4 && path.compare(path.size() - 4, 4, ".esc") == 0 &&
            findEmbeddedLib(path, out))
            return true;
#endif
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF &&
        (unsigned char)out[1] == 0xBB && (unsigned char)out[2] == 0xBF)
        out.erase(0, 3);
    return true;
}

bool saveTextFile(const std::string &path, const std::string &text, bool append)
{
    std::ofstream f(ioPath(path), append ? (std::ios::out | std::ios::app) : std::ios::out);
    if (!f.is_open()) return false;
    f << text;
    f.close();
    return true;
}

// 在「当前作用域」里跑一个文件（import / include 用），定义在 Parser 之后
void runFileInCurrentScope(const std::string &path);
// import "x.esc" as ns：把模块的变量/函数收进一个字典，不污染当前作用域
void importAsNamespace(const std::string &path, const std::string &alias, bool injectScope = false);
std::string dirOfPath(const std::string &p);
bool isAbsPath(const std::string &p);
bool resolveImportPath(const std::string &path, std::string &src, std::string &real);
static std::string moduleBaseName(const std::string &path);
extern int g_importDepth;
extern std::string g_scriptDir;

// format("%d-%s", 5, "x")：%d/%i/%s/%f/%x/%X/%o/%c/%%，
// 支持宽度和精度：%5.2f、%-8s、%05d、%.3s
Variant fmtArgs(std::vector<Variant> &args)
{
    if (args.empty()) return Variant(std::string(""));
    std::string f = toStr(args[0]);
    std::string out;
    size_t ai = 1;                       // 从第二个参数开始取
    size_t seq = 0;                      // {} 顺序占位符用到第几个
    for (size_t i = 0; i < f.size(); i++)
    {
        // {} / {0} / {{ / }} 风格的占位符
        if (f[i] == '{')
        {
            if (i + 1 < f.size() && f[i + 1] == '{') { out += '{'; i++; continue; }
            size_t j = i + 1;
            std::string num;
            while (j < f.size() && isdigit((unsigned char)f[j])) num += f[j++];
            if (j < f.size() && f[j] == '}')
            {
                size_t k = num.empty() ? seq++ : (size_t)atoi(num.c_str());
                out += (k + 1 < args.size()) ? toStr(args[k + 1]) : std::string("{}");
                i = j;
                continue;
            }
            out += '{';
            continue;
        }
        if (f[i] == '}')
        {
            if (i + 1 < f.size() && f[i + 1] == '}') { out += '}'; i++; continue; }
            out += '}';
            continue;
        }
        if (f[i] != '%') { out += f[i]; continue; }
        if (i + 1 >= f.size()) { out += '%'; break; }
        if (f[i + 1] == '%') { out += '%'; i++; continue; }

        size_t j = i + 1;
        std::string flags;
        while (j < f.size() && (f[j] == '-' || f[j] == '0' || f[j] == '+' || f[j] == ' '))
        { flags += f[j]; j++; }
        std::string widthStr, precStr;
        while (j < f.size() && isdigit((unsigned char)f[j])) widthStr += f[j++];
        bool hasPrec = false;
        if (j < f.size() && f[j] == '.')
        {
            hasPrec = true;
            j++;
            while (j < f.size() && isdigit((unsigned char)f[j])) precStr += f[j++];
        }
        if (j >= f.size()) { out += f.substr(i); break; }

        char conv = f[j];
        Variant a = (ai < args.size()) ? args[ai] : Variant(0LL);
        if (ai < args.size()) ai++;

        std::string piece;
        char buf[512];
        // 超出 long long 的 int 是 BigInt，不能过 toInt（那条路会回绕：2^64 直接变 0）
        const BigInt *big = (a.tag == Variant::TAG_BIG)
            ? std::get<std::shared_ptr<BigInt>>(a.data).get() : nullptr;
        switch (conv)
        {
        case 'd': case 'i':
            if (big) { piece = big->str(); break; }
            snprintf(buf, sizeof(buf), "%lld", (long long)toInt(a)); piece = buf; break;
        case 'u':
            if (big) { piece = big->str(); break; }
            snprintf(buf, sizeof(buf), "%llu", (unsigned long long)(long long)toInt(a)); piece = buf; break;
        case 'x':
            if (big) { piece = bigToBase(*big, 16, false); break; }
            snprintf(buf, sizeof(buf), "%llx", (long long)toInt(a)); piece = buf; break;
        case 'X':
            if (big) { piece = bigToBase(*big, 16, true); break; }
            snprintf(buf, sizeof(buf), "%llX", (long long)toInt(a)); piece = buf; break;
        case 'o':
            if (big) { piece = bigToBase(*big, 8, false); break; }
            snprintf(buf, sizeof(buf), "%llo", (long long)toInt(a)); piece = buf; break;
        case 'f':
        {
            std::string pf = "%." + (hasPrec ? precStr : std::string("6")) + "f";
            snprintf(buf, sizeof(buf), pf.c_str(), toDouble(a));
            piece = buf;
            break;
        }
        case 's': piece = toStr(a); break;
        case 'c': piece = std::string(1, (char)toInt(a)); break;
        default: piece = std::string(1, conv); break;
        }

        if (conv == 's' && hasPrec && !precStr.empty())
        {
            size_t lim = (size_t)atoi(precStr.c_str());
            if (piece.size() > lim) piece = piece.substr(0, lim);
        }
        int w = widthStr.empty() ? 0 : atoi(widthStr.c_str());
        if (w > (int)piece.size())
        {
            bool left = flags.find('-') != std::string::npos;
            std::string pad((size_t)(w - piece.size()),
                            (flags.find('0') != std::string::npos && !left) ? '0' : ' ');
            piece = left ? piece + pad : pad + piece;
        }
        out += piece;
        i = j;
    }
    return Variant(out);
}

// ================= 图形窗口（Win32 GDI）=================
// lib/window.esc / lib/game.esc 的底座：开一个固定尺寸窗口，直接在内存位图上画，
// 每帧 BitBlt 到窗口。脚本侧 API 都在 callBuiltin 里以 win* 暴露。
#ifdef ESC_WIN_GUI
namespace escgui
{
HWND hwnd = nullptr;
HDC memDC = nullptr;
HBITMAP memBmp = nullptr, oldBmp = nullptr;
int gw = 800, gh = 600;
bool closedFlag = false;
bool opened = false;
unsigned char keys[256] = {0};
int mouseX = 0, mouseY = 0;
bool mouseDown = false;
bool clickPending = false;
double t0 = 0.0;
int frameCount = 0;
long long fpsStamp = 0;
double fpsVal = 0.0;
std::map<int, HFONT> fontCache;

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CLOSE:
        closedFlag = true;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        closedFlag = true;
        return 0;
    case WM_KEYDOWN:
        if (wp < 256) keys[wp] = 1;
        return 0;
    case WM_KEYUP:
        if (wp < 256) keys[wp] = 0;
        return 0;
    case WM_MOUSEMOVE:
        mouseX = (int)(short)LOWORD(lp);
        mouseY = (int)(short)HIWORD(lp);
        return 0;
    case WM_LBUTTONDOWN:
        mouseDown = true;
        clickPending = true;
        return 0;
    case WM_LBUTTONUP:
        mouseDown = false;
        return 0;
    case WM_ERASEBKGND:
        return 1;   // 自己画整屏，系统别插手（不然闪）
    }
    return DefWindowProc(h, msg, wp, lp);
}

static std::wstring wide(const std::string &s)
{
    if (s.empty()) return std::wstring();
    int n = (int)s.size() + 1;
    std::vector<wchar_t> buf((size_t)n * 2 + 8);
    int got = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), buf.data(), (int)buf.size());
    if (got <= 0) return std::wstring();
    return std::wstring(buf.data(), (size_t)got);
}

static HFONT fontOf(int size)
{
    if (size < 4) size = 4;
    if (size > 200) size = 200;
    auto it = fontCache.find(size);
    if (it != fontCache.end()) return it->second;
    HFONT f = CreateFontW(-size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    fontCache[size] = f;
    return f;
}

static double nowSec()
{
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
}

static COLORREF col(int rgb)
{
    int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return RGB(r, g, b);
}

bool open(const std::string &title, int w, int h)
{
    if (opened) return true;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    gw = w;
    gh = h;
    closedFlag = false;
    HINSTANCE inst = GetModuleHandleA(nullptr);

    static bool clsDone = false;
    if (!clsDone)
    {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = L"EscWindowClass";
        if (!RegisterClassExW(&wc)) return false;
        clsDone = true;
    }

    RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = w;
    rc.bottom = h;
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX), FALSE);

    std::wstring wt = wide(title.empty() ? "EasyScript" : title);
    hwnd = CreateWindowExW(0, L"EscWindowClass", wt.c_str(),
                           WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX) & ~WS_MAXIMIZEBOX,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           rc.right - rc.left, rc.bottom - rc.top,
                           nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    HDC wdc = GetDC(hwnd);
    memDC = CreateCompatibleDC(wdc);
    memBmp = CreateCompatibleBitmap(wdc, w, h);
    oldBmp = (HBITMAP)SelectObject(memDC, memBmp);
    ReleaseDC(hwnd, wdc);
    SetBkMode(memDC, TRANSPARENT);
    opened = true;
    t0 = nowSec();
    fpsStamp = (long long)(t0 * 1000.0);
    frameCount = 0;
    fpsVal = 0.0;
    return true;
}

void close()
{
    if (!opened) return;
    for (auto &kv : fontCache) DeleteObject(kv.second);
    fontCache.clear();
    if (memDC && oldBmp) SelectObject(memDC, oldBmp);
    if (memBmp) DeleteObject(memBmp);
    if (memDC) DeleteDC(memDC);
    memBmp = nullptr;
    memDC = nullptr;
    oldBmp = nullptr;
    if (hwnd) DestroyWindow(hwnd);
    hwnd = nullptr;
    opened = false;
    closedFlag = true;
}

// 抽消息：每帧调一次，窗口事件才会往下走
bool poll()
{
    if (!opened) return false;
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
    {
        if (m.message == WM_QUIT) { closedFlag = true; break; }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return !closedFlag;
}

void clear(int rgb)
{
    if (!memDC) return;
    HBRUSH br = CreateSolidBrush(col(rgb));
    RECT r;
    r.left = 0;
    r.top = 0;
    r.right = gw;
    r.bottom = gh;
    FillRect(memDC, &r, br);
    DeleteObject(br);
}

void rect(int x, int y, int w, int h, int rgb)
{
    if (!memDC) return;
    HBRUSH br = CreateSolidBrush(col(rgb));
    RECT r;
    r.left = x;
    r.top = y;
    r.right = x + w;
    r.bottom = y + h;
    FillRect(memDC, &r, br);
    DeleteObject(br);
}

void line(int x1, int y1, int x2, int y2, int rgb, int thick)
{
    if (!memDC) return;
    if (thick < 1) thick = 1;
    HPEN pen = CreatePen(PS_SOLID, thick, col(rgb));
    HPEN old = (HPEN)SelectObject(memDC, pen);
    MoveToEx(memDC, x1, y1, nullptr);
    LineTo(memDC, x2, y2);
    SelectObject(memDC, old);
    DeleteObject(pen);
}

void circle(int cx, int cy, int r, int rgb)
{
    if (!memDC) return;
    if (r < 1) r = 1;
    HBRUSH br = CreateSolidBrush(col(rgb));
    HBRUSH old = (HBRUSH)SelectObject(memDC, br);
    HPEN pen = CreatePen(PS_NULL, 0, col(rgb));
    HPEN oldp = (HPEN)SelectObject(memDC, pen);
    Ellipse(memDC, cx - r, cy - r, cx + r, cy + r);
    SelectObject(memDC, oldp);
    SelectObject(memDC, old);
    DeleteObject(pen);
    DeleteObject(br);
}

void text(int x, int y, const std::string &s, int rgb, int size)
{
    if (!memDC) return;
    HFONT f = fontOf(size);
    HFONT old = (HFONT)SelectObject(memDC, f);
    SetTextColor(memDC, col(rgb));
    std::wstring ws = wide(s);
    TextOutW(memDC, x, y, ws.c_str(), (int)ws.size());
    SelectObject(memDC, old);
}

void flip()
{
    if (!opened || !memDC) return;
    HDC wdc = GetDC(hwnd);
    BitBlt(wdc, 0, 0, gw, gh, memDC, 0, 0, SRCCOPY);
    ReleaseDC(hwnd, wdc);
    frameCount++;
    long long now = (long long)(nowSec() * 1000.0);
    if (now - fpsStamp >= 500)
    {
        fpsVal = (double)frameCount * 1000.0 / (double)(now - fpsStamp);
        fpsStamp = now;
        frameCount = 0;
    }
}

int key(int vk)
{
    if (vk < 0 || vk > 255) return 0;
    return keys[vk] ? 1 : 0;
}

double timeSec()
{
    return nowSec() - t0;
}

void setTitle(const std::string &t)
{
    if (hwnd) SetWindowTextW(hwnd, wide(t).c_str());
}

bool supported() { return true; }
}   // namespace escgui
#endif

#ifdef ESC_USE_X11
// ================= 图形窗口（X11）=================
// 和 Windows 段接口完全一致，lib/window.esc / lib/game.esc 不用知道底层是谁。
// 全部 dlopen：缺 libX11 时 winSupported() 回 0，其余窗口函数安静地什么都不做。
// 有没有 libXft 决定文字能不能画中文：有就画 UTF-8，没有就退到 core font 只画 ASCII。
namespace escgui
{
#include <dlfcn.h>

typedef struct _XDisplayX Display;
typedef unsigned long XIDX;
typedef XIDX XWin;
typedef XIDX XPix;
typedef XIDX XGC;
typedef XIDX XFont;
typedef XIDX XAtom;
typedef unsigned long XKeySym;

struct XAnyEv
{
    int type; unsigned long serial; int send_event; Display *display; XWin window;
};
struct XKeyEv
{
    int type; unsigned long serial; int send_event; Display *display; XWin window;
    XWin root, subwindow; unsigned long time; int x, y, x_root, y_root;
    unsigned int state; unsigned int keycode; int same_screen;
};
struct XBtnEv
{
    int type; unsigned long serial; int send_event; Display *display; XWin window;
    XWin root, subwindow; unsigned long time; int x, y, x_root, y_root;
    unsigned int state; unsigned int button; int same_screen;
};
struct XMotEv
{
    int type; unsigned long serial; int send_event; Display *display; XWin window;
    XWin root, subwindow; unsigned long time; int x, y, x_root, y_root;
    unsigned int state; int is_hint_pad; int same_screen;
};
union XEv { int type; XAnyEv any; XKeyEv key; XBtnEv button; XMotEv motion; long pad[24]; };

struct XVisualInfoX
{
    void *visual;
    XIDX visualid;
    int screen, depth, klass;
    unsigned long red_mask, green_mask, blue_mask;
    int colormap_size, bits_per_rgb;
};

struct XRenderColorX { unsigned short red, green, blue, alpha; };

Display *(*p_openDisplay)(const char *) = nullptr;
int (*p_closeDisplay)(Display *) = nullptr;
XWin (*p_defaultRootWindow)(Display *) = nullptr;
XWin (*p_createSimpleWindow)(Display *, XWin, int, int, unsigned, unsigned, unsigned, unsigned long,
                             unsigned long) = nullptr;
int (*p_selectInput)(Display *, XWin, long) = nullptr;
int (*p_mapWindow)(Display *, XWin) = nullptr;
int (*p_storeName)(Display *, XWin, const char *) = nullptr;
int (*p_flush)(Display *) = nullptr;
int (*p_pending)(Display *) = nullptr;
int (*p_nextEvent)(Display *, XEv *) = nullptr;
int (*p_destroyWindow)(Display *, XWin) = nullptr;
XGC (*p_createGC)(Display *, XWin, unsigned long, void *) = nullptr;
int (*p_freeGC)(Display *, XGC) = nullptr;
int (*p_setForeground)(Display *, XGC, unsigned long) = nullptr;
int (*p_fillRectangle)(Display *, XWin, XGC, int, int, unsigned, unsigned) = nullptr;
int (*p_drawLine)(Display *, XWin, XGC, int, int, int, int) = nullptr;
int (*p_fillArc)(Display *, XWin, XGC, int, int, unsigned, unsigned, int, int) = nullptr;
int (*p_setLineAttributes)(Display *, XGC, unsigned, int, int, int) = nullptr;
int (*p_drawString)(Display *, XWin, XGC, int, int, const char *, int) = nullptr;
XFont (*p_loadFont)(Display *, const char *) = nullptr;
int (*p_setFont)(Display *, XGC, XFont) = nullptr;
XPix (*p_createPixmap)(Display *, XWin, unsigned, unsigned, unsigned) = nullptr;
int (*p_copyArea)(Display *, XWin, XWin, XGC, int, int, unsigned, unsigned, int, int) = nullptr;
int (*p_freePixmap)(Display *, XPix) = nullptr;
int (*p_sync)(Display *, int) = nullptr;
XAtom (*p_internAtom)(Display *, const char *, int) = nullptr;
int (*p_setWMProtocols)(Display *, XWin, XAtom *, int) = nullptr;
int (*p_defaultScreen)(Display *) = nullptr;
int (*p_defaultDepth)(Display *, int) = nullptr;
int (*p_matchVisualInfo)(Display *, int, int, int, XVisualInfoX *) = nullptr;
XIDX (*p_createColormap)(Display *, XWin, void *, int) = nullptr;
XIDX (*p_defaultColormap)(Display *, int) = nullptr;
XKeySym (*p_lookupKeysym)(XKeyEv *, int) = nullptr;

void *(*p_xftFontOpenName)(Display *, int, const char *) = nullptr;
void *(*p_xftDrawCreate)(Display *, XWin, void *, XIDX) = nullptr;
void (*p_xftDrawStringUtf8)(void *, void *, void *, int, int, const unsigned char *, int) = nullptr;
int (*p_xftColorAllocValue)(Display *, void *, XIDX, void *, void *) = nullptr;
void (*p_xftDrawDestroy)(void *) = nullptr;
void (*p_xftFontClose)(Display *, void *) = nullptr;
bool xftReady = false;

void close();

Display *dpy = nullptr;
int scr = 0;
XWin win = 0;
XPix pix = 0;
XGC gc = 0;
XAtom wmDelete = 0;
void *xftDraw = nullptr;
void *xftFont = nullptr;
void *visual = nullptr;
XIDX cmap = 0;
int gw = 800, gh = 600;
bool closedFlag = false, opened = false;
bool keys[256] = {false};
int mouseX = 0, mouseY = 0;
bool mouseDown = false, clickPending = false;
double t0 = 0.0;
int frameCount = 0;
long long fpsStamp = 0;
double fpsVal = 0.0;
int textSize = 18;
bool coreFontLoaded = false;
bool libOk = false;

// X 的 keysym → Windows 虚拟键码（lib/window.esc 的 key() 传的是后者）
static int xkToVk(unsigned long ks)
{
    if (ks >= 'a' && ks <= 'z') return (int)(ks - 'a' + 'A');
    if (ks >= 'A' && ks <= 'Z') return (int)ks;
    if (ks >= '0' && ks <= '9') return (int)ks;
    if (ks == 0x20) return 32;
    switch (ks)
    {
    case 0xFF0D: return 13;      // Return
    case 0xFF1B: return 27;      // Escape
    case 0xFF08: return 8;       // BackSpace
    case 0xFF09: return 9;       // Tab
    case 0xFF51: return 37;      // Left
    case 0xFF52: return 38;      // Up
    case 0xFF53: return 39;      // Right
    case 0xFF54: return 40;      // Down
    case 0xFFE1: case 0xFFE2: return 16;
    case 0xFFE3: case 0xFFE4: return 17;
    case 0xFFE9: case 0xFFEA: return 18;
    case 0xFFFF: return 46;      // Delete
    case 0xFF50: return 36;      // Home
    case 0xFF57: return 35;      // End
    }
    if (ks >= 0xFFBE && ks <= 0xFFC9) return 112 + (int)(ks - 0xFFBE);   // F1..F12
    if (ks >= 0xFF95 && ks <= 0xFF9E) return 96 + (int)(ks - 0xFF95);    // 小键盘 0..9
    return 0;
}

static bool loadLib()
{
    if (libOk) return true;
    void *h = dlopen("libX11.so.6", RTLD_LAZY);
    if (!h) h = dlopen("libX11.so", RTLD_LAZY);
    if (!h) return false;

#define XS(field, name)                                  \
    field = (decltype(field))dlsym(h, name);              \
    if (!field) return false;
    XS(p_openDisplay, "XOpenDisplay")
    XS(p_closeDisplay, "XCloseDisplay")
    XS(p_defaultRootWindow, "XDefaultRootWindow")
    XS(p_createSimpleWindow, "XCreateSimpleWindow")
    XS(p_selectInput, "XSelectInput")
    XS(p_mapWindow, "XMapWindow")
    XS(p_storeName, "XStoreName")
    XS(p_flush, "XFlush")
    XS(p_pending, "XPending")
    XS(p_nextEvent, "XNextEvent")
    XS(p_destroyWindow, "XDestroyWindow")
    XS(p_createGC, "XCreateGC")
    XS(p_freeGC, "XFreeGC")
    XS(p_setForeground, "XSetForeground")
    XS(p_fillRectangle, "XFillRectangle")
    XS(p_drawLine, "XDrawLine")
    XS(p_fillArc, "XFillArc")
    XS(p_setLineAttributes, "XSetLineAttributes")
    XS(p_drawString, "XDrawString")
    XS(p_loadFont, "XLoadFont")
    XS(p_setFont, "XSetFont")
    XS(p_createPixmap, "XCreatePixmap")
    XS(p_copyArea, "XCopyArea")
    XS(p_freePixmap, "XFreePixmap")
    XS(p_sync, "XSync")
    XS(p_internAtom, "XInternAtom")
    XS(p_setWMProtocols, "XSetWMProtocols")
    XS(p_defaultScreen, "XDefaultScreen")
    XS(p_defaultDepth, "XDefaultDepth")
    XS(p_matchVisualInfo, "XMatchVisualInfo")
    XS(p_createColormap, "XCreateColormap")
    XS(p_defaultColormap, "XDefaultColormap")
    XS(p_lookupKeysym, "XLookupKeysym")
#undef XS

    // Xft 是可选件：缺了就退化到 core font
    void *hx = dlopen("libXft.so.2", RTLD_LAZY);
    if (hx)
    {
        p_xftFontOpenName = (decltype(p_xftFontOpenName))dlsym(hx, "XftFontOpenName");
        p_xftDrawCreate = (decltype(p_xftDrawCreate))dlsym(hx, "XftDrawCreate");
        p_xftDrawStringUtf8 = (decltype(p_xftDrawStringUtf8))dlsym(hx, "XftDrawStringUtf8");
        p_xftColorAllocValue = (decltype(p_xftColorAllocValue))dlsym(hx, "XftColorAllocValue");
        p_xftDrawDestroy = (decltype(p_xftDrawDestroy))dlsym(hx, "XftDrawDestroy");
        p_xftFontClose = (decltype(p_xftFontClose))dlsym(hx, "XftFontClose");
        bool all = p_xftFontOpenName && p_xftDrawCreate && p_xftDrawStringUtf8 &&
                   p_xftColorAllocValue && p_xftDrawDestroy && p_xftFontClose;
        xftReady = all;
    }
    libOk = true;
    return true;
}

bool open(const std::string &title, int w, int h)
{
    if (opened) return true;
    if (!loadLib()) return false;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    gw = w;
    gh = h;
    closedFlag = false;

    dpy = p_openDisplay(nullptr);
    if (!dpy) return false;   // 没有 DISPLAY：ssh / 容器里就是这样
    scr = p_defaultScreen(dpy);
    int depth = p_defaultDepth(dpy, scr);
    win = p_createSimpleWindow(dpy, p_defaultRootWindow(dpy), 0, 0, (unsigned)w, (unsigned)h, 0, 1, 0);
    if (!win) { close(); return false; }

    p_storeName(dpy, win, title.empty() ? "EasyScript" : title.c_str());
    long mask = (1L << 0) | (1L << 1) | (1L << 2) | (1L << 3) | (1L << 6) | (1L << 17) | (1L << 15);
    // Exposure | KeyPress | KeyRelease | ButtonPress | ButtonRelease | StructureNotify | VisibilityChange
    mask |= (1L << 9);   // PointerMotion
    p_selectInput(dpy, win, mask);
    wmDelete = p_internAtom(dpy, "WM_DELETE_WINDOW", 0);
    if (wmDelete) { XAtom a = wmDelete; p_setWMProtocols(dpy, win, &a, 1); }

    // 真彩色 24 位 visual，拿不到就用默认
    XVisualInfoX vi;
    memset(&vi, 0, sizeof(vi));
    if (p_matchVisualInfo(dpy, scr, depth, 4, &vi) && vi.visual)
    {
        visual = vi.visual;
        cmap = p_createColormap(dpy, p_defaultRootWindow(dpy), visual, 0);
    }
    else
    {
        visual = nullptr;
        cmap = p_defaultColormap(dpy, scr);
    }

    pix = p_createPixmap(dpy, win, (unsigned)w, (unsigned)h, (unsigned)depth);
    if (!pix) { close(); return false; }
    gc = p_createGC(dpy, pix, 0, nullptr);
    if (!gc) { close(); return false; }

    if (xftReady && visual)
    {
        xftDraw = p_xftDrawCreate(dpy, pix, visual, cmap);
        if (!xftDraw) xftReady = false;
    }
    else
    {
        xftReady = false;
    }
    if (!xftReady)
    {
        XFont f = p_loadFont(dpy, "fixed");
        if (f) { p_setFont(dpy, gc, f); coreFontLoaded = true; }
    }

    p_mapWindow(dpy, win);
    p_flush(dpy);
    opened = true;
    t0 = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
    fpsStamp = (long long)(t0 * 1000.0);
    frameCount = 0;
    fpsVal = 0.0;
    return true;
}

void close()
{
    if (!opened && !dpy) return;
    if (p_xftDrawDestroy && xftDraw) p_xftDrawDestroy(xftDraw);
    xftDraw = nullptr;
    if (p_xftFontClose && xftFont && dpy) p_xftFontClose(dpy, xftFont);
    xftFont = nullptr;
    if (p_freePixmap && pix && dpy) p_freePixmap(dpy, pix);
    pix = 0;
    if (p_freeGC && gc && dpy) p_freeGC(dpy, gc);
    gc = 0;
    if (p_destroyWindow && win && dpy) p_destroyWindow(dpy, win);
    win = 0;
    if (p_closeDisplay && dpy) p_closeDisplay(dpy);
    dpy = nullptr;
    opened = false;
    closedFlag = true;
}

bool poll()
{
    if (!opened || !dpy) return false;
    while (p_pending(dpy) > 0)
    {
        XEv e;
        memset(&e, 0, sizeof(e));
        p_nextEvent(dpy, &e);
        int t = e.type;
        if (t == 2 || t == 3)
        {
            unsigned long ks = p_lookupKeysym(&e.key, 0);
            int vk = xkToVk(ks);
            if (vk > 0 && vk < 256) keys[vk] = (t == 2);
        }
        else if (t == 4)
        {
            mouseDown = true;
            clickPending = true;
            mouseX = e.button.x;
            mouseY = e.button.y;
        }
        else if (t == 5)
        {
            mouseDown = false;
        }
        else if (t == 6)
        {
            mouseX = e.motion.x;
            mouseY = e.motion.y;
        }
        else if (t == 33) { closedFlag = true; }   // ClientMessage：点了关闭
        else if (t == 17) { closedFlag = true; }   // DestroyNotify
    }
    return !closedFlag;
}

static void setFg(int rgb)
{
    if (gc) p_setForeground(dpy, gc, (unsigned long)(rgb & 0xFFFFFF));
}

void clear(int rgb)
{
    if (!pix || !gc) return;
    setFg(rgb);
    p_fillRectangle(dpy, pix, gc, 0, 0, (unsigned)gw, (unsigned)gh);
}

void rect(int x, int y, int w, int h, int rgb)
{
    if (!pix || !gc) return;
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    setFg(rgb);
    p_fillRectangle(dpy, pix, gc, x, y, (unsigned)w, (unsigned)h);
}

void line(int x1, int y1, int x2, int y2, int rgb, int thick)
{
    if (!pix || !gc) return;
    if (thick < 1) thick = 1;
    setFg(rgb);
    p_setLineAttributes(dpy, gc, (unsigned)thick, 0, 1, 0);
    p_drawLine(dpy, pix, gc, x1, y1, x2, y2);
    p_setLineAttributes(dpy, gc, 1, 0, 1, 0);
}

void circle(int cx, int cy, int r, int rgb)
{
    if (!pix || !gc) return;
    if (r < 1) r = 1;
    setFg(rgb);
    p_fillArc(dpy, pix, gc, cx - r, cy - r, (unsigned)(r * 2), (unsigned)(r * 2), 0, 360 * 64);
}

void text(int x, int y, const std::string &s, int rgb, int size)
{
    if (!pix || !gc || s.empty()) return;
    if (xftReady && xftDraw && p_xftDrawStringUtf8)
    {
        if (!xftFont || size != textSize)
        {
            if (xftFont) p_xftFontClose(dpy, xftFont);
            char name[64];
            snprintf(name, sizeof(name), "sans-%d",
                     size < 4 ? 4 : (size > 200 ? 200 : size));
            xftFont = p_xftFontOpenName(dpy, scr, name);
            textSize = size;
        }
        if (xftFont)
        {
            XRenderColorX rc;
            rc.red = (unsigned short)(((rgb >> 16) & 0xFF) * 257);
            rc.green = (unsigned short)(((rgb >> 8) & 0xFF) * 257);
            rc.blue = (unsigned short)((rgb & 0xFF) * 257);
            rc.alpha = 0xFFFF;
            char colBuf[64];
            memset(colBuf, 0, sizeof(colBuf));
            if (p_xftColorAllocValue(dpy, visual, cmap, &rc, colBuf))
            {
                p_xftDrawStringUtf8(xftDraw, colBuf, xftFont, x, y + size,
                                    (const unsigned char *)s.c_str(), (int)s.size());
                return;
            }
        }
    }
    // core font 兜底：只认 ASCII，其余字符打成 '?'
    std::string asc;
    asc.reserve(s.size());
    for (unsigned char c : s) asc += (c < 128 ? (char)c : '?');
    setFg(rgb);
    p_drawString(dpy, pix, gc, x, y + (int)(size * 0.8), asc.c_str(), (int)asc.size());
}

void flip()
{
    if (!opened || !pix || !gc) return;
    p_copyArea(dpy, pix, win, gc, 0, 0, (unsigned)gw, (unsigned)gh, 0, 0);
    p_flush(dpy);
    frameCount++;
    long long now = (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch()).count());
    if (now - fpsStamp >= 500)
    {
        fpsVal = (double)frameCount * 1000.0 / (double)(now - fpsStamp);
        fpsStamp = now;
        frameCount = 0;
    }
}

int key(int vk)
{
    if (vk < 0 || vk > 255) return 0;
    return keys[vk] ? 1 : 0;
}

double timeSec()
{
    double now = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
    return now - t0;
}

void setTitle(const std::string &t)
{
    if (dpy && win) p_storeName(dpy, win, t.c_str());
}

bool supported() { return loadLib() && getenv("DISPLAY") != nullptr; }
}   // namespace escgui
#endif

#ifdef __APPLE__
// ================= 图形窗口（macOS：AppKit + CoreGraphics + CoreText）=================
// 和 Windows / X11 段接口完全一致，lib/window.esc、lib/game.esc 不用知道底层是谁。
// 全部 dlopen：编译命令还是「g++ esc/esc.cpp」一条，不用 -framework AppKit。
// 画法：CGBitmapContext 离屏画（几何走 CoreGraphics，文字走 CoreText，天然 UTF-8），
// 每帧把位图塞进 NSImageView —— 和 X11 的 pixmap + copyArea 是同一个套路。
namespace escgui
{
#include <dlfcn.h>

typedef void *idT;
typedef void *SELT;
struct CGPointX { double x, y; };
struct CGSizeX { double width, height; };
struct CGRectX { CGPointX origin; CGSizeX size; };
struct CGAffineX { double a, b, c, d, tx, ty; };

// 前置声明：open() 的失败路径要先把已开的资源关掉，而 close() 的定义在后面。
// 少了这行，`close()` 在命名空间里找不到 → 退回全局 `::close(int)` → 报 no matching function。
void close();

static void (*p_msgSend)() = nullptr;
static SELT (*p_sel_registerName)(const char *) = nullptr;
static idT (*p_objc_getClass)(const char *) = nullptr;

// objc_msgSend 必须按参数形状精确 cast：x86_64 上变参调用不会设 al，浮点/结构体入参会错位
#define MSGSIG(R, ...) ((R(*)(idT, SELT, ##__VA_ARGS__))p_msgSend)
static inline SELT S(const char *n) { return p_sel_registerName(n); }

static inline idT m0(idT o, const char *s) { return MSGSIG(idT)(o, S(s)); }
static inline idT m1(idT o, const char *s, idT a) { return MSGSIG(idT, idT)(o, S(s), a); }
static inline idT m2(idT o, const char *s, idT a, idT b) { return MSGSIG(idT, idT, idT)(o, S(s), a, b); }
static inline void v0(idT o, const char *s) { MSGSIG(void)(o, S(s)); }
static inline void v1(idT o, const char *s, idT a) { MSGSIG(void, idT)(o, S(s), a); }
static inline void v1i(idT o, const char *s, long long a) { MSGSIG(void, long long)(o, S(s), a); }
static inline idT m_i(idT o, const char *s, long long a) { return MSGSIG(idT, long long)(o, S(s), a); }
static inline long long mi0(idT o, const char *s) { return MSGSIG(long long)(o, S(s)); }
static inline bool mb0(idT o, const char *s) { return MSGSIG(bool)(o, S(s)); }

static inline idT m_frame(idT cls, const char *s, CGRectX r)
{
    return MSGSIG(idT, CGRectX)(cls, S(s), r);
}
static inline idT m_winInit(idT cls, const char *s, CGRectX r, unsigned long mask, unsigned long backing, bool defer)
{
    return MSGSIG(idT, CGRectX, unsigned long, unsigned long, bool)(cls, S(s), r, mask, backing, defer);
}

// ---- CoreGraphics / CoreText / CoreFoundation ----
typedef void *CGContextRefX;
typedef void *CGImageRefX;
typedef void *CGColorSpaceRefX;
typedef void *CFStringRefX;
typedef void *CFDictionaryRefX;
typedef void *CFAttributedStringRefX;
typedef void *CTFontRefX;
typedef void *CTLineRefX;

static CGColorSpaceRefX (*p_CGColorSpaceCreateDeviceRGB)() = nullptr;
static CGContextRefX (*p_CGBitmapContextCreate)(void *, size_t, size_t, size_t, size_t, CGColorSpaceRefX, unsigned) = nullptr;
static void (*p_CGContextSetRGBFillColor)(CGContextRefX, double, double, double, double) = nullptr;
static void (*p_CGContextSetRGBStrokeColor)(CGContextRefX, double, double, double, double) = nullptr;
static void (*p_CGContextFillRect)(CGContextRefX, CGRectX) = nullptr;
static void (*p_CGContextSetLineWidth)(CGContextRefX, double) = nullptr;
static void (*p_CGContextMoveToPoint)(CGContextRefX, double, double) = nullptr;
static void (*p_CGContextAddLineToPoint)(CGContextRefX, double, double) = nullptr;
static void (*p_CGContextStrokePath)(CGContextRefX) = nullptr;
static void (*p_CGContextFillEllipseInRect)(CGContextRefX, CGRectX) = nullptr;
static void (*p_CGContextSetTextMatrix)(CGContextRefX, CGAffineX) = nullptr;
static void (*p_CGContextSetTextPosition)(CGContextRefX, double, double) = nullptr;
static CGImageRefX (*p_CGBitmapContextCreateImage)(CGContextRefX) = nullptr;
static void *(*p_CGColorCreate)(CGColorSpaceRefX, const double *) = nullptr;
static void (*p_CGImageRelease)(CGImageRefX) = nullptr;
static void (*p_CGContextRelease)(CGContextRefX) = nullptr;
static void (*p_CGColorSpaceRelease)(CGColorSpaceRefX) = nullptr;

static CFStringRefX (*p_CFStringCreateWithCString)(void *, const char *, unsigned) = nullptr;
static CFDictionaryRefX (*p_CFDictionaryCreate)(void *, const void **, const void **, long, const void *, const void *) = nullptr;
static CFAttributedStringRefX (*p_CFAttributedStringCreate)(void *, CFStringRefX, CFDictionaryRefX) = nullptr;
static void (*p_CFRelease)(const void *) = nullptr;
static CTFontRefX (*p_CTFontCreateWithName)(CFStringRefX, double, void *) = nullptr;
static CTLineRefX (*p_CTLineCreateWithAttributedString)(CFAttributedStringRefX) = nullptr;
static void (*p_CTLineDraw)(CTLineRefX, CGContextRefX) = nullptr;
static double (*p_CTLineGetTypographicBounds)(CTLineRefX, double *, double *, double *) = nullptr;

static CFStringRefX kCTFontAttributeNameX = nullptr;
static const void *pDictKeyCallbacks = nullptr;
static const void *pDictValCallbacks = nullptr;

static idT clsNSApp = nullptr, clsNSWindow = nullptr, clsNSImageView = nullptr, clsNSImage = nullptr,
           clsNSDate = nullptr, clsNSString = nullptr, clsNSFont = nullptr, clsNSColor = nullptr;
static idT app = nullptr, win = nullptr, view = nullptr;
static CGContextRefX bmp = nullptr;
static CGColorSpaceRefX cs = nullptr;
static const void *kForeColorAttr = nullptr;
static idT runLoopMode = nullptr;
static void *hAppKit = nullptr;
static unsigned char *pixels = nullptr;

int gw = 800, gh = 600;
bool closedFlag = false, opened = false;
bool keys[256] = {false};
int mouseX = 0, mouseY = 0;
bool mouseDown = false, clickPending = false;
double t0 = 0.0;
int frameCount = 0;
long long fpsStamp = 0;
double fpsVal = 0.0;
int textSize = 18;
bool libOk = false;

// macOS 硬件键码 → Windows 虚拟键码（lib/window.esc 的 key() 传的是后者）
static int macKeyToVk(int kc)
{
    switch (kc)
    {
    case 0: return 'A'; case 1: return 'S'; case 2: return 'D'; case 3: return 'F';
    case 4: return 'H'; case 5: return 'G'; case 6: return 'Z'; case 7: return 'X';
    case 8: return 'C'; case 9: return 'V'; case 11: return 'B'; case 12: return 'Q';
    case 13: return 'W'; case 14: return 'E'; case 15: return 'R'; case 16: return 'Y';
    case 17: return 'T'; case 18: return '1'; case 19: return '2'; case 20: return '3';
    case 21: return '4'; case 22: return '6'; case 23: return '5'; case 25: return '9';
    case 26: return '7'; case 28: return '8'; case 29: return '0';
    case 24: return 187; case 27: return 189; case 30: return 221; case 33: return 219;
    case 39: return 222; case 41: return 186; case 42: return 220; case 43: return 188;
    case 44: return 191; case 47: return 190; case 50: return 192;
    case 31: return 'O'; case 32: return 'U'; case 34: return 'I'; case 35: return 'P';
    case 37: return 'L'; case 38: return 'J'; case 40: return 'K'; case 45: return 'N'; case 46: return 'M';
    case 36: return 13;   // Return
    case 48: return 9;    // Tab
    case 49: return 32;   // Space
    case 51: return 8;    // Backspace
    case 53: return 27;   // Esc
    case 117: return 46;  // Delete（fn+backspace）
    case 115: return 36;  // Home
    case 119: return 35;  // End
    case 116: return 33;  // PageUp
    case 121: return 34;  // PageDown
    case 123: return 37;  // Left
    case 124: return 39;  // Right
    case 125: return 40;  // Down
    case 126: return 38;  // Up
    case 122: return 112; case 120: return 113; case 99: return 114; case 118: return 115;
    case 96: return 116; case 97: return 117; case 98: return 118; case 100: return 119;
    case 101: return 120; case 109: return 121; case 103: return 122; case 111: return 123;
    }
    return 0;
}

static bool loadLib()
{
    if (libOk) return true;
    void *hObjc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY);
    if (!hObjc) hObjc = dlopen("/usr/lib/libobjc.dylib", RTLD_LAZY);
    void *hApp = dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY);
    void *hCG = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_LAZY);
    void *hCT = dlopen("/System/Library/Frameworks/CoreText.framework/CoreText", RTLD_LAZY);
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    if (!hObjc || !hApp || !hCG || !hCT || !hCF) return false;
    hAppKit = hApp;

    p_msgSend = (void (*)())dlsym(hObjc, "objc_msgSend");
    p_sel_registerName = (SELT(*)(const char *))dlsym(hObjc, "sel_registerName");
    p_objc_getClass = (idT(*)(const char *))dlsym(hObjc, "objc_getClass");
    if (!p_msgSend || !p_sel_registerName || !p_objc_getClass) return false;

#define CGS(field, name)                                    \
    field = (decltype(field))dlsym(hCG, name);              \
    if (!field) return false;
    CGS(p_CGColorSpaceCreateDeviceRGB, "CGColorSpaceCreateDeviceRGB")
    CGS(p_CGBitmapContextCreate, "CGBitmapContextCreate")
    CGS(p_CGContextSetRGBFillColor, "CGContextSetRGBFillColor")
    CGS(p_CGContextSetRGBStrokeColor, "CGContextSetRGBStrokeColor")
    CGS(p_CGContextFillRect, "CGContextFillRect")
    CGS(p_CGContextSetLineWidth, "CGContextSetLineWidth")
    CGS(p_CGContextMoveToPoint, "CGContextMoveToPoint")
    CGS(p_CGContextAddLineToPoint, "CGContextAddLineToPoint")
    CGS(p_CGContextStrokePath, "CGContextStrokePath")
    CGS(p_CGContextFillEllipseInRect, "CGContextFillEllipseInRect")
    CGS(p_CGContextSetTextMatrix, "CGContextSetTextMatrix")
    CGS(p_CGContextSetTextPosition, "CGContextSetTextPosition")
    CGS(p_CGBitmapContextCreateImage, "CGBitmapContextCreateImage")
    CGS(p_CGColorCreate, "CGColorCreate")
    CGS(p_CGImageRelease, "CGImageRelease")
    CGS(p_CGContextRelease, "CGContextRelease")
    CGS(p_CGColorSpaceRelease, "CGColorSpaceRelease")
#undef CGS

#define CTS(field, name)                                    \
    field = (decltype(field))dlsym(hCT, name);              \
    if (!field) return false;
    CTS(p_CTFontCreateWithName, "CTFontCreateWithName")
    CTS(p_CTLineCreateWithAttributedString, "CTLineCreateWithAttributedString")
    CTS(p_CTLineDraw, "CTLineDraw")
    CTS(p_CTLineGetTypographicBounds, "CTLineGetTypographicBounds")
#undef CTS

#define CFS(field, name)                                    \
    field = (decltype(field))dlsym(hCF, name);              \
    if (!field) return false;
    CFS(p_CFStringCreateWithCString, "CFStringCreateWithCString")
    CFS(p_CFDictionaryCreate, "CFDictionaryCreate")
    CFS(p_CFAttributedStringCreate, "CFAttributedStringCreate")
    CFS(p_CFRelease, "CFRelease")
#undef CFS

    CFStringRefX *pKey = (CFStringRefX *)dlsym(hCT, "kCTFontAttributeName");
    if (!pKey) return false;
    kCTFontAttributeNameX = *pKey;
    CFStringRefX *pFore = (CFStringRefX *)dlsym(hCT, "kCTForegroundColorAttributeName");
    if (pFore) kForeColorAttr = *pFore;
    idT *pMode = (idT *)dlsym(hApp, "NSDefaultRunLoopMode");
    if (pMode) runLoopMode = *pMode;
    pDictKeyCallbacks = dlsym(hCF, "kCFTypeDictionaryKeyCallBacks");
    pDictValCallbacks = dlsym(hCF, "kCFTypeDictionaryValueCallBacks");
    if (!pDictKeyCallbacks || !pDictValCallbacks) return false;

    clsNSApp = p_objc_getClass("NSApplication");
    clsNSWindow = p_objc_getClass("NSWindow");
    clsNSImageView = p_objc_getClass("NSImageView");
    clsNSImage = p_objc_getClass("NSImage");
    clsNSDate = p_objc_getClass("NSDate");
    clsNSString = p_objc_getClass("NSString");
    if (!clsNSApp || !clsNSWindow || !clsNSImageView || !clsNSImage || !clsNSDate || !clsNSString)
        return false;
    libOk = true;
    return true;
}

static void setFill(int rgb)
{
    if (!bmp) return;
    p_CGContextSetRGBFillColor(bmp, ((rgb >> 16) & 0xFF) / 255.0,
                               ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, 1.0);
}

static void setStroke(int rgb)
{
    if (!bmp) return;
    p_CGContextSetRGBStrokeColor(bmp, ((rgb >> 16) & 0xFF) / 255.0,
                                 ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, 1.0);
}

bool supported() { return loadLib(); }

bool open(const std::string &title, int w, int h)
{
    if (opened) return true;
    if (!loadLib()) return false;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    gw = w;
    gh = h;
    closedFlag = false;

    cs = p_CGColorSpaceCreateDeviceRGB();
    if (!cs) return false;
    size_t stride = (size_t)gw * 4;
    pixels = (unsigned char *)calloc((size_t)gh, stride);
    if (!pixels) { p_CGColorSpaceRelease(cs); cs = nullptr; return false; }
    bmp = p_CGBitmapContextCreate(pixels, (size_t)gw, (size_t)gh, 8, stride, cs,
                                  1u /* kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrderDefault */);
    if (!bmp) { free(pixels); pixels = nullptr; p_CGColorSpaceRelease(cs); cs = nullptr; return false; }

    app = m0(clsNSApp, "sharedApplication");
    if (!app) { close(); return false; }
    // Regular 策略：窗口出现在 Dock、能拿键盘焦点（否则 key() 永远为 0）
    MSGSIG(long long, long long)(app, S("setActivationPolicy:"), 0LL);
    MSGSIG(void, idT)(app, S("finishLaunching"), nullptr);

    CGRectX rc = {{0.0, 0.0}, {(double)gw, (double)gh}};
    // Titled(1) | Closable(2) | Miniaturizable(4)
    win = m_winInit(clsNSWindow, "initWithContentRect:styleMask:backing:defer:", rc, 7UL, 2UL /*Buffered*/, false);
    if (!win) { close(); return false; }
    idT tstr = MSGSIG(idT, const char *)(m0(clsNSString, "alloc"), S("initWithUTF8String:"),
                                         title.empty() ? "EasyScript" : title.c_str());
    if (tstr) { v1(win, "setTitle:", tstr); v0(tstr, "release"); }

    idT iv = m0(clsNSImageView, "alloc");
    iv = m_frame(iv, "initWithFrame:", rc);
    if (!iv) { close(); return false; }
    view = iv;
    MSGSIG(void, long long)(view, S("setImageScaling:"), 0LL);   // NSImageScaleNone
    v1(win, "setContentView:", view);
    v0(view, "release");   // win 已经 retain 住了（消息发到已释放对象的指针上也只是 retain 过的同一实例）

    v1(win, "makeKeyAndOrderFront:", nullptr);
    v1(app, "activateIgnoringOtherApps:", (idT)1);

    opened = true;
    t0 = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
    fpsStamp = (long long)(t0 * 1000.0);
    frameCount = 0;
    fpsVal = 0.0;
    return true;
}

void close()
{
    if (win) { v0(win, "close"); v0(win, "release"); win = nullptr; }
    view = nullptr;
    if (bmp) { p_CGContextRelease(bmp); bmp = nullptr; }
    if (cs) { p_CGColorSpaceRelease(cs); cs = nullptr; }
    if (pixels) { free(pixels); pixels = nullptr; }
    opened = false;
    closedFlag = true;
}

bool poll()
{
    if (!opened || !app) return false;
    idT mode = runLoopMode;
    for (int guard = 0; guard < 256; guard++)
    {
        idT ev = MSGSIG(idT, unsigned long, idT, idT, bool)(
            app, S("nextEventMatchingMask:untilDate:inMode:dequeue:"),
            (unsigned long)~0UL, m0(clsNSDate, "distantPast"), mode, true);
        if (!ev) break;
        long long type = mi0(ev, "type");
        if (type == 10 || type == 11)   // KeyDown / KeyUp
        {
            long long kc = mi0(ev, "keyCode");
            int vk = macKeyToVk((int)kc);
            if (vk > 0 && vk < 256) keys[vk] = (type == 10);
        }
        else if (type == 1 || type == 3)   // LeftMouseDown / RightMouseDown
        {
            CGPointX pt = MSGSIG(CGPointX)(ev, S("locationInWindow"));
            mouseDown = true;
            clickPending = true;
            mouseX = (int)pt.x;
            mouseY = gh - (int)pt.y;   // AppKit 原点在左下，脚本里是左上
        }
        else if (type == 2 || type == 4)   // MouseUp
        {
            mouseDown = false;
        }
        else if (type == 5 || type == 6 || type == 7)   // Moved / Dragged
        {
            CGPointX pt = MSGSIG(CGPointX)(ev, S("locationInWindow"));
            mouseX = (int)pt.x;
            mouseY = gh - (int)pt.y;
        }
        else if (type == 8)   // FlagsChanged：修饰键
        {
            long long flags = mi0(ev, "modifierFlags");
            keys[16] = (flags & 0x20000) != 0;   // Shift
            keys[17] = (flags & 0x40000) != 0;   // Control
            keys[18] = (flags & 0x80000) != 0;   // Option/Alt
            keys[91] = (flags & 0x100000) != 0;  // Command
        }
        v0(ev, "release");
    }
    if (win && !mb0(win, "isVisible")) closedFlag = true;
    return !closedFlag;
}

void clear(int rgb)
{
    if (!bmp) return;
    setFill(rgb);
    CGRectX r = {{0.0, 0.0}, {(double)gw, (double)gh}};
    p_CGContextFillRect(bmp, r);
}

void rect(int x, int y, int w, int h, int rgb)
{
    if (!bmp) return;
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    setFill(rgb);
    CGRectX r = {{(double)x, (double)(gh - y - h)}, {(double)w, (double)h}};
    p_CGContextFillRect(bmp, r);
}

void line(int x1, int y1, int x2, int y2, int rgb, int thick)
{
    if (!bmp) return;
    if (thick < 1) thick = 1;
    setStroke(rgb);
    p_CGContextSetLineWidth(bmp, (double)thick);
    p_CGContextMoveToPoint(bmp, (double)x1, (double)(gh - y1));
    p_CGContextAddLineToPoint(bmp, (double)x2, (double)(gh - y2));
    p_CGContextStrokePath(bmp);
}

void circle(int cx, int cy, int r, int rgb)
{
    if (!bmp) return;
    if (r < 1) r = 1;
    setFill(rgb);
    CGRectX box = {{(double)(cx - r), (double)(gh - cy - r)}, {(double)(r * 2), (double)(r * 2)}};
    p_CGContextFillEllipseInRect(bmp, box);
}

void text(int x, int y, const std::string &s, int rgb, int size)
{
    if (!bmp || s.empty()) return;
    if (size < 4) size = 4;
    if (size > 200) size = 200;
    CFStringRefX fontName = p_CFStringCreateWithCString(nullptr, "PingFang SC", 0x08000100 /*UTF-8*/);
    if (!fontName) return;
    CTFontRefX font = p_CTFontCreateWithName(fontName, (double)size, nullptr);
    p_CFRelease(fontName);
    if (!font) return;
    CFStringRefX cfs = p_CFStringCreateWithCString(nullptr, s.c_str(), 0x08000100);
    if (!cfs) { p_CFRelease(font); return; }

    // 属性：字体 + 前景色（没有前景色时 CoreText 画黑的）
    const void *akeys[2];
    const void *avals[2];
    int nAttr = 1;
    akeys[0] = kCTFontAttributeNameX;
    avals[0] = font;
    double comp[4] = {((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0,
                      (rgb & 0xFF) / 255.0, 1.0};
    void *cgCol = (kForeColorAttr && p_CGColorCreate && cs) ? p_CGColorCreate(cs, comp) : nullptr;
    if (cgCol)
    {
        akeys[1] = kForeColorAttr;
        avals[1] = cgCol;
        nAttr = 2;
    }
    CFDictionaryRefX attrs = p_CFDictionaryCreate(nullptr, akeys, avals, nAttr,
                                                  pDictKeyCallbacks, pDictValCallbacks);
    if (cgCol) p_CFRelease(cgCol);
    if (!attrs) { p_CFRelease(cfs); p_CFRelease(font); return; }
    CFAttributedStringRefX as = p_CFAttributedStringCreate(nullptr, cfs, attrs);
    p_CFRelease(attrs);
    p_CFRelease(cfs);
    if (!as) { p_CFRelease(font); return; }
    CTLineRefX ln = p_CTLineCreateWithAttributedString(as);
    p_CFRelease(as);
    if (!ln) { p_CFRelease(font); return; }

    CGAffineX idm = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    p_CGContextSetTextMatrix(bmp, idm);
    p_CGContextSetTextPosition(bmp, (double)x, (double)(gh - y - (int)(size * 0.82)));
    p_CTLineDraw(ln, bmp);
    p_CFRelease(ln);
    p_CFRelease(font);
}

void flip()
{
    if (!opened || !bmp || !win) return;
    CGImageRefX img = p_CGBitmapContextCreateImage(bmp);
    if (!img) return;
    CGSizeX sz = {(double)gw, (double)gh};
    idT nsimg = MSGSIG(idT, CGImageRefX, CGSizeX)(m0(clsNSImage, "alloc"),
                                                 S("initWithCGImage:size:"), img, sz);
    p_CGImageRelease(img);
    if (!nsimg) return;
    v1(view, "setImage:", nsimg);
    v0(nsimg, "release");   // setImage: 已经 retain
    v0(view, "display");    // 没有 runloop，手动同步重绘

    frameCount++;
    long long now = (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch()).count());
    if (now - fpsStamp >= 500)
    {
        fpsVal = (double)frameCount * 1000.0 / (double)(now - fpsStamp);
        fpsStamp = now;
        frameCount = 0;
    }
}

int key(int vk)
{
    if (vk < 0 || vk > 255) return 0;
    return keys[vk] ? 1 : 0;
}

double timeSec()
{
    double now = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
    return now - t0;
}

void setTitle(const std::string &t)
{
    if (!win) return;
    idT s = MSGSIG(idT, const char *)(m0(clsNSString, "alloc"), S("initWithUTF8String:"), t.c_str());
    if (!s) return;
    v1(win, "setTitle:", s);
    v0(s, "release");
}
}   // namespace escgui
#endif

// ---------- 数论内建：走 BigInt，结果是精确整数 ----------
static BigInt biAbs(const BigInt &a)
{
    BigInt r = a;
    if (r.sign < 0) r.sign = 1;
    return r;
}

static BigInt biGcd(BigInt a, BigInt b)
{
    a = biAbs(a);
    b = biAbs(b);
    while (b.sign != 0)
    {
        BigInt rem;
        BigInt::divMod(a, b, rem);
        a = b;
        b = biAbs(rem);
    }
    return a;
}

static unsigned long long mulMod64(unsigned long long a, unsigned long long b, unsigned long long m)
{
    return (unsigned long long)((__uint128_t)a * b % m);
}

static unsigned long long powMod64(unsigned long long a, unsigned long long e, unsigned long long m)
{
    unsigned long long r = 1 % m;
    a %= m;
    while (e)
    {
        if (e & 1) r = mulMod64(r, a, m);
        a = mulMod64(a, a, m);
        e >>= 1;
    }
    return r;
}

// 64 位以内确定性 Miller-Rabin（这组基对 < 2^64 的数没有反例）
static bool isPrime64(unsigned long long n)
{
    if (n < 2) return false;
    static const unsigned long long smallPrimes[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (int i = 0; i < 12; i++)
    {
        if (n == smallPrimes[i]) return true;
        if (n % smallPrimes[i] == 0) return false;
    }
    unsigned long long d = n - 1;
    int s = 0;
    while ((d & 1) == 0) { d >>= 1; s++; }
    static const unsigned long long bases[] = {2, 325, 9375, 28178, 450775, 9780504, 1795265022};
    for (int i = 0; i < 7; i++)
    {
        unsigned long long a = bases[i] % n;
        if (a == 0) continue;
        unsigned long long x = powMod64(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool ok = false;
        for (int j = 1; j < s; j++)
        {
            x = mulMod64(x, x, n);
            if (x == n - 1) { ok = true; break; }
            if (x == 1) break;
        }
        if (!ok) return false;
    }
    return true;
}

static const long long kBigMathLimit = 20000;
// ---------- 网络：download / fetch（解释器不连 socket，真发请求交给系统 curl）----------
// 只认 http/https，URL 里不能带引号/空白（要拼进 shell 命令行）
static bool netUrlOk(const std::string &u)
{
    if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0)
    {
        for (size_t i = 0; i < u.size(); i++)
        {
            char c = u[i];
            if (c == '"' || c == '\'' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '`') return false;
        }
        return u.size() > 8;
    }
    return false;
}

static std::string netTmpFile()
{
    const char *t = getenv("TEMP");
    if (!t || !t[0]) t = getenv("TMPDIR");
    if (!t || !t[0]) t = "/tmp";
    static long long seq = 0;
    long long ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
    char buf[64];
    snprintf(buf, sizeof buf, "/escnet_%lld_%lld.tmp", ms, ++seq);
    return std::string(t) + buf;
}

// 拉到 dest（dest 为空时用临时文件）；返回 0 成功，非 0 失败
static int netCurlTo(const std::string &url, const std::string &dest)
{
    std::string cmd = "curl -L -s -S -f --retry 3 --retry-delay 2 --connect-timeout 20 -o \"" +
                      ioPath(dest) + "\" \"" + url + "\"";
    return std::system(ioPath(cmd).c_str());
}

// 从 URL 里猜落盘文件名：最后一段路径，去掉 ?#，没有就用 download.bin
static std::string netNameFromUrl(const std::string &u)
{
    std::string s = u;
    size_t q = s.find_first_of("?#");
    if (q != std::string::npos) s = s.substr(0, q);
    size_t sl = s.find_last_of('/');
    std::string name = (sl == std::string::npos) ? s : s.substr(sl + 1);
    if (name.empty()) name = "download.bin";
    std::string bad = "\"*?<>|:";
    for (size_t i = 0; i < name.size(); i++)
        if (bad.find(name[i]) != std::string::npos) name[i] = '_';
    if (name.size() > 120) name = name.substr(0, 120);
    return name;
}

// 集合的几个核心操作定义在 40_runtime.cpp（要用到 dictKeysOrdered 等）
bool setInsert(Variant &s, const Variant &v);
bool setAddFrom(Variant &s, const Variant &src);

// 深拷贝：数组/字典/集合/对象逐层复制，普通值直接抄
static Variant deepCopyImpl(const Variant &v)
{
    if (v.tag == Variant::TAG_ARRAY)
    {
        ArrayT out;
        for (auto &x : arrOf(v)) out.push_back(deepCopyImpl(x));
        Variant r(out);
        r.isTuple = v.isTuple;   // 元组深拷贝还是元组
        return r;
    }
    if (v.tag == Variant::TAG_DICT)
    {
        DictT out;
        const DictT &d = dictOf(v);
        for (auto &k : dictKeysOrdered(d))
        {
            auto it = d.find(k);
            if (it != d.end()) out[k] = deepCopyImpl(it->second);
        }
        out.keyKind = d.keyKind;
        return Variant(out);
    }
    if (v.tag == Variant::TAG_SET)
    {
        SetT out;
        const SetT &s = setOf(v);
        for (auto &k : dictKeysOrdered(s))
        {
            auto it = s.find(k);
            if (it != s.end()) out[k] = deepCopyImpl(it->second);
        }
        return Variant(out);
    }
    if (v.tag == Variant::TAG_OBJ)
    {
        ObjT o = objRef(v);
        DictT out;
        for (auto &k : dictKeysOrdered(o.fields))
        {
            auto it = o.fields.find(k);
            if (it != o.fields.end()) out[k] = deepCopyImpl(it->second);
        }
        out.keyKind = o.fields.keyKind;
        o.fields = out;
        return Variant(o);
    }
    return v;
}

// Windows 上把命令交给 cmd.exe（popen 走的是 sh，直接给 echo/dir 这类命令找不到）
static std::string shellWrap(const std::string &cmd)
{
#ifdef _WIN32
    const char *cs = std::getenv("COMSPEC");
    std::string sh = cs ? cs : "C:\\Windows\\System32\\cmd.exe";
    return "\"" + sh + "\" /c \"" + cmd + "\"";
#else
    return cmd;
#endif
}

// 跑一条命令，把它吐到 stdout/stderr 的东西收成字符串；code 回填退出码
static std::string runCapture(const std::string &cmd, int &code)
{
    code = -1;
#if defined(ESC_WASM)
    (void)cmd;
    return std::string();
#else
    std::string full = cmd + " 2>&1";
#ifdef _WIN32
    FILE *p = _popen(ioPath(full).c_str(), "r");
#else
    FILE *p = popen(full.c_str(), "r");
#endif
    if (!p) return std::string();
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), p)) > 0) out.append(buf, n);
#ifdef _WIN32
    code = _pclose(p);
#else
    int st = pclose(p);
    code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
#endif
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
#endif
}

// 后台起一条命令，不等待；返回进程号（失败 -1）
static long long spawnDetached(const std::string &cmd)
{
#if defined(ESC_WASM)
    (void)cmd;
    return -1;
#elif defined(_WIN32)
    std::string c = shellWrap(cmd);
    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(nullptr, c.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return -1;
    long long pid = (long long)pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);   // 关掉句柄，进程自己继续跑
    return pid;
#else
    std::vector<char *> av;
    std::string shell = "/bin/sh";
    std::string flag = "-c";
    std::string c = cmd;
    av.push_back((char *)shell.c_str());
    av.push_back((char *)flag.c_str());
    av.push_back((char *)c.c_str());
    av.push_back(nullptr);
    int pid = 0;
    if (posix_spawn(&pid, shell.c_str(), nullptr, nullptr, av.data(), environ) != 0) return -1;
    return (long long)pid;
#endif
}

// system(cmd)：命令直接继承当前终端，输出不截获，只把退出码带回来；起不来返回 -1
static long long runShellPassthrough(const std::string &cmd)
{
#if defined(ESC_WASM)
    (void)cmd;
    return -1;
#else
    int rc = std::system(ioPath(cmd).c_str());
    if (rc == -1) return -1;
#ifdef _WIN32
    return (long long)rc;            // Windows 上 system() 直接就是 cmd.exe 的退出码
#else
    return WIFEXITED(rc) ? (long long)WEXITSTATUS(rc) : -1;
#endif
#endif
}

// execCode(cmd) → {"code": 退出码, "out": stdout+stderr}；命令起不来时 code 是 -1
static Variant execCodeValue(const std::string &cmd)
{
    int code = -1;
    std::string out = runCapture(cmd, code);
    DictT d;
    d["code"] = Variant((long long)code);
    d["out"] = Variant(out);
    return Variant::makeDict(std::move(d));
}

// 有外部副作用、录制阶段（只收 token 不执行）绝不能真跑的内置。
// 名字按 callBuiltin 里的分支拼写逐个列，漏了不会误伤语义，只是那一个还会被执行一次。
static bool isSideFxBuiltin(const std::string &fn)
{
    return fn == "tcpConnect" || fn == "tcpListen" || fn == "tcpAccept" ||
           fn == "tcpSend" || fn == "tcpRecv" || fn == "tcpClose" || fn == "tcpTimeout" ||
           fn == "sqliteOpen" || fn == "sqliteClose" || fn == "sqliteExec" ||
           fn == "sqliteQuery" || fn == "sqliteChanges" || fn == "sqliteErr" ||
           fn == "lockFile" || fn == "unlockFile" ||
           fn == "sqliteQueryOne" ||
           fn == "system" || fn == "execOut" || fn == "spawn" || fn == "spawnOut" ||
           fn == "writeFile" || fn == "appendFile" || fn == "removeFile" || fn == "renameFile" ||
           fn == "copyFile" || fn == "mkdir" || fn == "rmdir" || fn == "deleteFile" ||
           fn == "download" || fn == "fetch" || fn == "sleep" ||
           // 同步原语：录制那遍绝不能真拿锁/真发数据，否则锁会被永久拿走
           fn == "lockAcquire" || fn == "lockRelease" || fn == "atomicAdd" || fn == "atomicSet" ||
           fn == "chanSend" || fn == "chanRecv" || fn == "chanTryRecv" || fn == "chanClose" ||
           fn == "input" || fn == "readLine" || fn == "setEnv" || fn == "chdir";
}

// 录制阶段的替身返回值：形状要对，否则后面 .len() / 数值运算会在「本该不执行」的这遍里报错
static Variant recPlaceholder(const std::string &fn)
{
    if (fn == "tcpRecv" || fn == "sqliteQuery" || fn == "tcpAccept")
        return Variant(ArrayT());
    if (fn == "tcpConnect" || fn == "tcpListen" || fn == "sqliteOpen")
        return Variant(-1LL);
    // 收不到东西的通道读：给 nil（和「通道已关且空了」的真实语义一致）
    if (fn == "chanRecv" || fn == "chanTryRecv")
        return Variant();
    return Variant::makeBool(false);
}

// ---------- 真线程（worker）与同步原语 ----------
// 同进程 std::thread。执行栈（frames / frameLevel / g_flow / g_retVal / g_curClass /
// g_modScope / g_lastErr* / g_errorCount 等）全部是 thread_local，新线程自带一套干净上下文；
// 函数表、类表、字符串池这类只读结构直接共享。
//
// 数据共享全靠下面三个原语（都是整数句柄，句柄表本身由 g_syncMutex 保护）：
//   lock()      互斥量：lockAcquire(h) / lockRelease(h)
//   atomic(n)   原子计数：atomicAdd / atomicGet / atomicSet
//   channel()   队列：chanSend / chanRecv(阻塞) / chanTryRecv(非阻塞) / chanClose / chanLen
#ifndef ESC_WASM
struct WorkerSlot
{
    std::shared_ptr<Variant> result = std::make_shared<Variant>(0LL);
    std::atomic<bool> done{false};
    std::atomic<bool> cancelled{false};
    // 线程句柄：不 detach。退出时要 join 它——detach 的线程如果还在 malloc/free 中途，
    // exit / _Exit 会强杀它，强杀在堆操作上就是 0xC0000374 / SIGSEGV。
    std::thread th;
    // 子线程里出错时把错误带走，主线程 workerWait 时按主线程的语义重抛/打印
    std::atomic<bool> hasErr{false};
    std::string errType;
    std::string errMsg;
    Variant errVal;
};
static std::atomic<int> g_liveWorkers{0};   // 还在跑的 worker 数（detach 的线程，退出时要等/躲）
// 只要起过 worker，退出时就不能做静态析构：detach 的线程还在收尾，两边同时 free 就是堆损坏
// （Windows 上实测 0xC0000374，输出 0 字节；Linux 上表现是 SIGSEGV）
static std::atomic<bool> g_workerUsed{false};
static std::mutex g_workerMutex;
static std::map<int, std::shared_ptr<WorkerSlot>> g_workers;
// 起过的 worker 都在这里留一份：cancel 之后 g_workers 里会删掉，但线程还活着。
// 退出时只 join g_workers 的话，被 cancel 的那个继续在解释器里跑，主线程已经开始
// 拆静态对象 → heap-use-after-free（Linux 上 100% SIGSEGV，Windows 只是赶巧跑得快）。
static std::vector<std::shared_ptr<WorkerSlot>> g_allWorkers;
static int g_workerNext = 1;

// 退出前把 worker 线程 join 干净，返回「超时没能收掉」的线程数。
// 为什么不直接 _Exit：TerminateThread 一个正在 malloc/free 的线程，堆就坏了
// （Windows 0xC0000374、Linux SIGSEGV）。join 返回时线程连 thread_local 析构都做完了，
// 之后进程再走静态析构才安全。只有卡在 chanRecv 这种等不到的线程才会超时收不掉。
int escJoinWorkers(int timeoutMs)
{
    std::vector<std::shared_ptr<WorkerSlot>> all;
    {
        std::lock_guard<std::mutex> lk(g_workerMutex);
        all = g_allWorkers;   // 含被 cancel 后从 g_workers 删掉的那些
    }
    // 超时按「总共等这么久」算，不是每个线程各等一份，否则卡住几个就是好几倍
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    int left = 0;
    for (size_t i = 0; i < all.size(); i++)
    {
        std::shared_ptr<WorkerSlot> &s = all[i];
        if (!s->th.joinable()) continue;
        while (!s->done.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (s->done.load())
            s->th.join();      // 连 thread_local 析构一起等完
        else
        {
            s->th.detach();    // 收不掉（多半卡在 chanRecv），只能交给进程
            left++;
        }
    }
    // join 完线程句柄都不可 join 了，列表可以清空：不清的话 slot 在 lambda 里释放时
    // 会对 joinable 的 std::thread 调析构 → std::terminate
    {
        std::lock_guard<std::mutex> lk(g_workerMutex);
        g_allWorkers.clear();
    }
    return left;
}

struct SyncBox
{
    std::mutex mtx;                     // lock() 用
    std::condition_variable cv;         // channel 用
    std::deque<Variant> q;              // channel 队列
    bool closed = false;
    std::atomic<bool> held{false};      // 锁有没有被拿走
    // 谁拿的（release 时校验，防止跨线程瞎解）。存线程 id 哈希 +1，0 表示没人。
    // 用 atomic 是因为「探测是否重入」这一步发生在 mtx.lock() 之前，本来就在锁外，
    // 直接用 std::thread::id 就是实打实的数据竞争。
    std::atomic<unsigned long long> owner{0};
    std::atomic<long long> counter{0};  // atomic() 用
};
static std::mutex g_syncMutex;
static std::map<int, std::shared_ptr<SyncBox>> g_syncBoxes;
static int g_syncNext = 1;

// 当前线程的标识（哈希 +1，保证非 0），每线程算一次就够
static inline unsigned long long tidKey()
{
    static thread_local unsigned long long k =
        (unsigned long long)std::hash<std::thread::id>()(std::this_thread::get_id()) + 1ULL;
    return k;
}

static std::shared_ptr<SyncBox> syncGet(int id)
{
    std::lock_guard<std::mutex> lk(g_syncMutex);
    auto it = g_syncBoxes.find(id);
    return it == g_syncBoxes.end() ? nullptr : it->second;
}
static int syncNew(const std::shared_ptr<SyncBox> &b)
{
    std::lock_guard<std::mutex> lk(g_syncMutex);
    int id = g_syncNext++;
    g_syncBoxes[id] = b;
    return id;
}
#endif

Variant callBuiltin(const std::string &fn, std::vector<Variant> &args)
{
    // win* 是动作类内置：顶层裸调用时不要把返回值回显出来（否则游戏循环每帧刷 0）
    if (fn.rfind("win", 0) == 0) g_voidCall = true;
    // 预扫 / 回滚录制 / 短路求值（g_exec=false）阶段绝不能真去开窗、画图
    if (fn.rfind("win", 0) == 0 && !g_exec) return Variant(0LL);
    if (fn.rfind("win", 0) == 0 && g_trial) return Variant(0LL);   // 试跑：别弹窗、别画图
    // 录制阶段（while / repeat 的循环体先整段扫一遍只录 token）绝不能真发网络请求、
    // 写文件、起进程：那一遍的返回值全被丢掉，副作用却留下了 → 循环里的 tcpConnect
    // 会连两次、tcpRecv 第一次把数据读空。这里统一短路掉。
    if ((g_recOnly || !g_exec) && isSideFxBuiltin(fn)) return recPlaceholder(fn);
    if (fn == "format") return fmtArgs(args);

    // write(...)：跟 print 一样按空格拼参数，但不加换行、写完立刻 flush。
    // 进度条要「覆盖同一行重画」就靠它——print 永远带 \n，一句就把行顶下去了。
    if (fn == "write")
    {
        g_voidCall = true;                       // 裸调用别把返回值 0 回显出来
        if (!g_exec || g_trial) return Variant(0LL);
        for (size_t i = 0; i < args.size(); i++)
        {
            if (i) outEmit(" ");
            outEmit(toStr(args[i]));
        }
        fflush(stdout);
        return Variant(0LL);
    }

    // 类型转换也能被别名调到（str/int/float/chr 在语法里是关键字，这里补一份同名实现）
    if (fn == "str" || fn == "int" || fn == "float" || fn == "chr")
    {
        Variant a = args.empty() ? Variant(0LL) : args[0];
        if (fn == "str")   return Variant(toStr(a));
        if (fn == "int")   return asIntSlot(a);
        if (fn == "float") return Variant(toDouble(a));
        return makeChr(a);
    }

    // ---------- 环境 / 目录 / 时间 ----------
    if (fn == "getenv")
    {
        if (args.empty()) return Variant(std::string(""));
        std::string name = toStr(args[0]);
        const char *v = std::getenv(ioPath(name).c_str());   // 环境变量名可能含中文
        if (!v) return (args.size() >= 2) ? args[1] : Variant(std::string(""));
        return Variant(ansiToUtf8(std::string(v)));          // 值是 ANSI，转成 UTF-8 才不乱码
    }
    if (fn == "readDir")
    {
        ArrayT out;
        if (args.empty()) return Variant(out);
        std::string p = toStr(args[0]);
        DIR *d = opendir(ioPath(p).c_str());
        if (!d)
        {
            if (g_exec) perr("cannot open dir %s\n", p.c_str());
            return Variant(out);
        }
        struct dirent *e;
        while ((e = readdir(d)))
        {
            std::string n = ansiToUtf8(e->d_name);   // 目录项名是 ANSI，转成 UTF-8 再交给脚本
            if (n == "." || n == "..") continue;
            out.push_back(Variant(n));
        }
        closedir(d);
        return Variant(out);
    }
    if (fn == "exists")
    {
        if (args.empty()) return Variant(0LL);
        struct stat st;
        return Variant::makeBool(stat(ioPath(toStr(args[0])).c_str(), &st) == 0);
    }
    if (fn == "fileSize")
    {
        if (args.empty()) return Variant(-1LL);
        struct stat st;
        if (stat(ioPath(toStr(args[0])).c_str(), &st) != 0) return Variant(-1LL);
        return Variant((long long)st.st_size);
    }
    if (fn == "removeFile")
    {
        if (args.empty()) return Variant(0LL);
        std::string p;
        if (!filePathArg(args, 0, "removeFile", p)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);   // 试跑：别真删
        return Variant::makeBool(std::remove(ioPath(p).c_str()) == 0);
    }
    if (fn == "renameFile")
    {
        if (args.size() < 2) return Variant(0LL);
        std::string from, to;
        if (!filePathArg(args, 0, "renameFile", from)) return Variant::makeBool(false);
        if (!filePathArg(args, 1, "renameFile", to)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);   // 试跑：别真改名
        return Variant::makeBool(std::rename(ioPath(from).c_str(), ioPath(to).c_str()) == 0);
    }
    if (fn == "mkdir")
    {
        if (args.empty()) return Variant(0LL);
        std::string p;
        if (!filePathArg(args, 0, "mkdir", p)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);   // 试跑：别真建目录
#ifdef _WIN32
        return Variant::makeBool(escMkdir(ioPath(p).c_str()) == 0);
#else
        return Variant::makeBool(mkdir(p.c_str(), 0755) == 0);
#endif
    }
    if (fn == "now" || fn == "nowMs")
    {
        // 毫秒时间戳（两者等价，nowMs 是旧名字）。原来 now() 只到秒，做计时不够用。
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::system_clock::now().time_since_epoch())
                      .count();
        return Variant((long long)ms);
    }
    if (fn == "timeParts")
    {
        // timeParts([ts]) → {年, 月, 日, 时, 分, 秒, 星期}（本地时区，星期 0=周日）
        // ts 可以是毫秒（新）也可以是秒（旧脚本），靠量级区分：1e11 秒已经是公元 5138 年
        long long ts = args.empty()
                           ? (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count()
                           : (long long)toInt(args[0]);
        if (ts > 100000000000LL || ts < -100000000000LL) ts /= 1000;
        time_t t = (time_t)ts;
        struct tm *lt = localtime(&t);
        ArrayT out;
        if (lt)
        {
            out.push_back(Variant((long long)(lt->tm_year + 1900)));
            out.push_back(Variant((long long)(lt->tm_mon + 1)));
            out.push_back(Variant((long long)lt->tm_mday));
            out.push_back(Variant((long long)lt->tm_hour));
            out.push_back(Variant((long long)lt->tm_min));
            out.push_back(Variant((long long)lt->tm_sec));
            out.push_back(Variant((long long)lt->tm_wday));
        }
        return Variant(out);
    }
    if (fn == "sleep")
    {
        if (!args.empty())
        {
            g_voidCall = true;
            if (!g_exec) return Variant(0LL);   // 预扫阶段别真睡
            if (g_trial) return Variant(0LL);   // 试跑时也不真睡，否则三秒预算全耗在这
            double s = toDouble(args[0]);
            if (s > 0) escSleepMs(s * 1000.0);
        }
        return Variant(0LL);
    }
    if (fn == "download" || fn == "fetch")
    {
        g_voidCall = (fn == "download");
        if (args.empty()) { if (g_exec) perr("download needs a url\n"); return Variant::makeBool(false); }
        std::string url = toStr(args[0]);
        if (!netUrlOk(url))
        {
            if (g_exec) perr("%s: only http:// and https:// urls are allowed\n", fn.c_str());
            return fn == "fetch" ? Variant(std::string("")) : Variant::makeBool(false);
        }
        if (!g_exec) return fn == "fetch" ? Variant(std::string("")) : Variant::makeBool(false);
        if (g_trial) return fn == "fetch" ? Variant(std::string("")) : Variant::makeBool(true);   // 试跑：别真联网

        if (fn == "download")
        {
            std::string dst;
            if (args.size() >= 2) dst = toStr(args[1]);
            else dst = netNameFromUrl(url);
            if (dst.empty()) dst = netNameFromUrl(url);
            int rc = netCurlTo(url, dst);
            if (rc != 0) { if (g_exec) perr("download failed (%d): %s\n", rc, url.c_str()); return Variant::makeBool(false); }
            return Variant::makeBool(true);
        }
        // fetch：拉回文本（临时文件转一手，避免 shell 管道与巨大输出）
        std::string tmp = netTmpFile();
        int rc = netCurlTo(url, tmp);
        std::string body;
        {
            std::ifstream f(ioPath(tmp).c_str(), std::ios::binary);
            if (f) body.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        }
        std::remove(ioPath(tmp).c_str());
        if (rc != 0) { if (g_exec) perr("fetch failed (%d): %s\n", rc, url.c_str()); return Variant(std::string("")); }
        return Variant(body);
    }
    if (fn == "worker")
    {
        // worker("函数名" [, 参数...]) → 句柄（>=1），失败 -1
        // 真线程：同进程内 std::thread，执行栈（frames / g_flow / g_retVal 等）都是
        // thread_local 的，所以新线程自带一套干净的执行上下文，函数表等只读结构照常共享。
#ifndef ESC_WASM
        if (g_trial) return Variant(-1LL);
        if (args.empty()) return Variant(-1LL);
        std::string wname = toStr(args[0]);
        if (!isFuncName(wname))
        {
            if (g_exec) perr("worker: no such function: %s\n", wname.c_str());
            return Variant(-1LL);
        }
        std::vector<Variant> wargs;
        for (size_t i = 1; i < args.size(); i++) wargs.push_back(args[i]);
        std::shared_ptr<WorkerSlot> slot = std::make_shared<WorkerSlot>();
        int wid = 0;
        {
            std::lock_guard<std::mutex> lk(g_workerMutex);
            wid = g_workerNext++;
            g_workers[wid] = slot;
            g_allWorkers.push_back(slot);   // 退出时按这份全量列表 join
        }
        // 把父线程的顶层作用域克隆一份带进新线程：每个 Var 换一个独立 box，
        // 这样 worker 里改变量只动自己的副本，不会和主线程抢同一个 Variant
        // （共享 box 时两边同时赋值就是堆损坏）。global 变量走 g_shared，仍然是同一份。
        std::vector<Var> wscope;
        wscope.reserve(scope.size());
        for (auto &pv : scope)
        {
            Var nv = pv;
            nv.box = std::make_shared<Variant>(varValue(pv));
            wscope.push_back(std::move(nv));
        }
        std::thread th([wname, wargs, slot, wscope = std::move(wscope)]() mutable {
            scope = std::move(wscope);   // 线程本地作用域：进来先装上父线程的快照
            // 子线程里发生的一切错误都先抛成 EvalError，由下面的 catch 收进 slot->hasErr，
            // 再由主线程按它自己的 try 状态决定「抛出给 catch」还是「打印并计退出码」。
            // （g_throwErrors / g_tryDepth 现在是每线程的，不能指望从主线程继承）
            g_throwErrors = true;
            g_tryDepth = 1;
            g_liveWorkers.fetch_add(1);
            g_workerUsed.store(true);
            g_exec = true;          // 新线程有自己的副本，本来就默认 true，写一遍更稳
            g_errorCount = 0;       // 错误计数各线程各算，出没出错靠 slot->hasErr 回流
            bool found = false;
            try
            {
                std::vector<Variant> a = wargs;
                Variant r = callFuncByName(wname, a, found);
                if (found) *slot->result = r;
                else *slot->result = Variant(std::string(""));
            }
            catch (const EvalError &e)
            {
                // try 块里的错误：带值带走，主线程重抛时还能被 catch 住
                slot->hasErr.store(true);
                slot->errMsg = e.msg;
                slot->errType = g_lastErrType;
                if (g_throwHasVal) slot->errVal = g_throwVal;
            }
            catch (const EscFatal &f)
            {
                // 普通运行期错误最后会变成 EscFatal；子线程绝不能让它冒到 std::terminate
                slot->hasErr.store(true);
                slot->errMsg = "worker: runtime error";
                slot->errType = "int";
                slot->errVal = Variant((long long)f.code);
                g_errorCount = 0;   // 记账交回主线程，别让它以为「没出错」
            }
            catch (...)
            {
                slot->hasErr.store(true);
                slot->errMsg = "worker: unknown error";
                slot->errType = "str";
            }
            slot->done.store(true);
            g_liveWorkers.fetch_sub(1);
        });
        // 不 detach：句柄留在 slot 里，退出时 escJoinWorkers 会 join 它。
        // detach 出去的话，进程退出会强杀还在跑 malloc/free 的线程 → 堆损坏。
        slot->th = std::move(th);
        return Variant((long long)wid);
#else
        return Variant(-1LL);
#endif
    }
    if (fn == "workerReady" || fn == "workerWait" || fn == "workerResult" || fn == "workerCancel")
    {
#ifndef ESC_WASM
        if (g_trial) return Variant::makeBool(false);
        int wid = (int)toInt(args.empty() ? Variant(0LL) : args[0]);
        std::shared_ptr<WorkerSlot> slot;
        {
            std::lock_guard<std::mutex> lk(g_workerMutex);
            auto it = g_workers.find(wid);
            if (it != g_workers.end()) slot = it->second;
        }
        if (!slot)
        {
            if (g_exec) perr("%s: no such worker\n", fn.c_str());
            return (fn == "workerReady" || fn == "workerCancel") ? Variant::makeBool(false) : Variant(0LL);
        }
        // workerCancel：只是「不再等它」，线程会自己跑完退出（C++ 没法安全硬杀一个线程）
        if (fn == "workerCancel")
        {
            slot->cancelled.store(true);
            return Variant::makeBool(true);
        }
        if (fn == "workerReady") return Variant::makeBool(slot->done.load());
        // 已经 cancel 过的：wait / result 一律给 nil，并把槽位清掉
        if (slot->cancelled.load())
        {
            std::lock_guard<std::mutex> lk(g_workerMutex);
            g_workers.erase(wid);
            return Variant();
        }
        // workerResult：不阻塞，跑完给结果，没跑完给 nil（轮询用这个）
        if (fn == "workerResult")
        {
            if (!slot->done.load()) return Variant();
            return *slot->result;
        }
        // workerWait(h [, 超时毫秒])：阻塞到结束或超时；超时给 nil，worker 还活着可以再等
        long long limitMs = (args.size() >= 2) ? toInt(args[1]) : -1;
        if (limitMs >= 0)
        {
            auto t0 = std::chrono::steady_clock::now();
            while (!slot->done.load())
            {
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count() >= limitMs)
                    return Variant();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        else
        {
            while (!slot->done.load()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        // 子线程出错：按主线程的语义处理 —— try 里就抛出交给 catch，否则打印并计入退出码
        if (slot->hasErr.load())
        {
            if (g_exec && !g_trial)
            {
                if (g_tryDepth > 0 || g_throwErrors)
                {
                    g_throwHasVal = true;
                    g_throwVal = slot->errVal;
                    g_lastErrType = slot->errType.empty() ? "int" : slot->errType;
                    EvalError ex;
                    ex.msg = slot->errMsg.empty() ? "worker failed" : slot->errMsg;
                    ex.fromThrow = true;
                    ex.line = g_errLine;
                    throw ex;
                }
                perr("%s\n", (slot->errMsg.empty() ? "worker failed" : slot->errMsg).c_str());
            }
            return Variant();
        }
        return *slot->result;
#else
        return Variant::makeBool(false);
#endif
    }
    if (fn == "lock" || fn == "atomic" || fn == "channel")
    {
#ifndef ESC_WASM
        if (g_trial) return Variant(-1LL);
        std::shared_ptr<SyncBox> b = std::make_shared<SyncBox>();
        if (fn == "atomic" && !args.empty()) b->counter.store(toInt(args[0]));
        return Variant((long long)syncNew(b));
#else
        return Variant(-1LL);
#endif
    }
    if (fn == "lockAcquire" || fn == "lockRelease")
    {
#ifndef ESC_WASM
        if (g_trial) return Variant::makeBool(false);
        auto b = syncGet((int)toInt(args.empty() ? Variant(0LL) : args[0]));
        if (!b) { if (g_exec) perr("%s: no such lock\n", fn.c_str()); return Variant::makeBool(false); }
        if (fn == "lockAcquire")
        {
            if (b->held.load() && b->owner.load() == tidKey())
            {
                if (g_exec) perr("lockAcquire: this thread already holds the lock (not reentrant)\n");
                return Variant::makeBool(false);
            }
            b->mtx.lock();
            b->owner.store(tidKey());
            b->held.store(true);
            return Variant::makeBool(true);
        }
        if (b->owner.load() != tidKey())
        {
            if (g_exec) perr("lockRelease: lock is not held by this thread\n");
            return Variant::makeBool(false);
        }
        b->held.store(false);
        b->owner.store(0);
        b->mtx.unlock();
        return Variant::makeBool(true);
#else
        return Variant::makeBool(false);
#endif
    }
    if (fn == "atomicAdd" || fn == "atomicGet" || fn == "atomicSet")
    {
#ifndef ESC_WASM
        if (g_trial) return Variant(0LL);
        auto b = syncGet((int)toInt(args.empty() ? Variant(0LL) : args[0]));
        if (!b) { if (g_exec) perr("%s: no such atomic\n", fn.c_str()); return Variant(0LL); }
        if (fn == "atomicGet") return Variant((long long)b->counter.load());
        long long d = (args.size() >= 2) ? toInt(args[1]) : 1;
        if (fn == "atomicAdd") return Variant((long long)(b->counter.fetch_add(d) + d));
        b->counter.store(d);
        return Variant(d);
#else
        return Variant(0LL);
#endif
    }
    if (fn == "chanSend" || fn == "chanRecv" || fn == "chanTryRecv" || fn == "chanClose" || fn == "chanLen")
    {
#ifndef ESC_WASM
        if (g_trial) return Variant::makeBool(false);
        auto b = syncGet((int)toInt(args.empty() ? Variant(0LL) : args[0]));
        if (!b) { if (g_exec) perr("%s: no such channel\n", fn.c_str()); return Variant(); }
        if (fn == "chanLen")
        {
            std::lock_guard<std::mutex> lk(b->mtx);
            return Variant((long long)b->q.size());
        }
        if (fn == "chanClose")
        {
            {
                std::lock_guard<std::mutex> lk(b->mtx);
                b->closed = true;
            }
            b->cv.notify_all();
            return Variant::makeBool(true);
        }
        if (fn == "chanSend")
        {
            {
                std::lock_guard<std::mutex> lk(b->mtx);
                if (b->closed) { if (g_exec) perr("chanSend: channel is closed\n"); return Variant::makeBool(false); }
                b->q.push_back(args.size() >= 2 ? args[1] : Variant());
            }
            b->cv.notify_one();
            return Variant::makeBool(true);
        }
        if (fn == "chanTryRecv")
        {
            std::lock_guard<std::mutex> lk(b->mtx);
            if (b->q.empty()) return Variant();     // 空/已关都算 nil
            Variant v = b->q.front();
            b->q.pop_front();
            return v;
        }
        // chanRecv：阻塞到有值；通道关闭且空了给 nil
        std::unique_lock<std::mutex> lk(b->mtx);
        b->cv.wait(lk, [&] { return !b->q.empty() || b->closed; });
        if (b->q.empty()) return Variant();
        Variant v = b->q.front();
        b->q.pop_front();
        return v;
#else
        return Variant();
#endif
    }
    if (fn == "thread")
    {
        // thread("脚本.esc" [, 参数...]) → 句柄（>=1），失败 -1
        // 起一个独立的 esc 进程跑脚本；参数按普通命令行参数传进去（脚本里用 args 取）
        if (g_trial) return Variant(-1LL);
        if (args.empty()) return Variant(-1LL);
        std::vector<std::string> extra;
        for (size_t i = 1; i < args.size(); i++) extra.push_back(toStr(args[i]));
        return Variant((long long)childSpawn(toStr(args[0]), extra));
    }
    if (fn == "threadWait")
    {
        if (args.empty()) return Variant(-1LL);
        return Variant((long long)childWait((int)toInt(args[0])));
    }
    if (fn == "threadRunning")
    {
        if (args.empty()) return Variant::makeBool(false);
        return Variant::makeBool(childRunning((int)toInt(args[0])));
    }
    if (fn == "makeTime")
    {
        // makeTime(年, 月, 日 [, 时, 分, 秒]) → 本地时区的毫秒时间戳（和 now() 同一单位）
        if (args.size() < 3) return Variant(0LL);
        struct tm t;
        memset(&t, 0, sizeof(t));
        t.tm_year = (int)toInt(args[0]) - 1900;
        t.tm_mon = (int)toInt(args[1]) - 1;
        t.tm_mday = (int)toInt(args[2]);
        t.tm_hour = args.size() > 3 ? (int)toInt(args[3]) : 0;
        t.tm_min = args.size() > 4 ? (int)toInt(args[4]) : 0;
        t.tm_sec = args.size() > 5 ? (int)toInt(args[5]) : 0;
        t.tm_isdst = -1;
        time_t ts = mktime(&t);
        return Variant((long long)ts * 1000);
    }
    if (fn == "cwd")
    {
        char buf[4096];
#ifdef _WIN32
        if (_getcwd(buf, sizeof(buf) - 1)) return Variant(ansiToUtf8(std::string(buf)));
#else
        if (getcwd(buf, sizeof(buf) - 1)) return Variant(std::string(buf));
#endif
        return Variant(std::string(""));
    }
    if (fn == "isDir" || fn == "isFile")
    {
        struct stat st;
        if (args.empty() || stat(ioPath(toStr(args[0])).c_str(), &st) != 0) return Variant(0LL);
        if (fn == "isDir") return Variant::makeBool(S_ISDIR(st.st_mode));
        return Variant::makeBool(S_ISREG(st.st_mode));
    }
    if (fn == "ord")
    {
        if (args.empty()) return Variant(0LL);
        std::string s = toStr(args[0]);
        if (s.empty()) return Variant(0LL);
        unsigned char c0 = (unsigned char)s[0];
        long long cp = c0;
        if ((c0 & 0xE0) == 0xC0 && s.size() >= 2)
            cp = (long long)(c0 & 0x1F) * 64 + ((unsigned char)s[1] & 0x3F);
        else if ((c0 & 0xF0) == 0xE0 && s.size() >= 3)
            cp = (long long)(c0 & 0x0F) * 4096 + (long long)((unsigned char)s[1] & 0x3F) * 64 + ((unsigned char)s[2] & 0x3F);
        else if ((c0 & 0xF8) == 0xF0 && s.size() >= 4)
            cp = (long long)(c0 & 0x07) * 262144 + (long long)((unsigned char)s[1] & 0x3F) * 4096 +
                 (long long)((unsigned char)s[2] & 0x3F) * 64 + ((unsigned char)s[3] & 0x3F);
        return Variant(cp);
    }
    // exit(0)：直接结束程序，返回码给系统；在 try 块里则变成异常，catch 能接住
    if (fn == "exit")
    {
        int code = args.empty() ? 0 : (int)toInt(args[0]);
        if (!g_exec) return Variant(0LL);   // 录制 / 重扫块尾：只吃语法，别真退
        if (g_trial) return Variant(0LL);   // 试跑时 exit 不该真的把诊断结果一起带走
        std::cout.flush();
        if (g_tryDepth > 0 && g_throwErrors)
        {
            EvalError ex;
            ex.msg = "exit(" + std::to_string(code) + ")";
            ex.fromExit = true;
            ex.exitCode = code;
            ex.stack = stackText();
            ex.line = g_errLine;
            throw ex;
        }
        throw ExitSignal{code};
    }
    // ---------- 数学 / 断言 / 迭代器 ----------
    if (fn == "abs")
    {
        if (args.empty()) return Variant(0LL);
        if (args[0].tag == Variant::TAG_DEC)
        {
            BigInt b = decMant(args[0]);
            if (b.sign < 0) b.sign = 1;
            return makeDec(b, args[0].decScale);
        }
        if (args[0].tag == Variant::TAG_FLOAT) return Variant(std::fabs(toDouble(args[0])));
        if (args[0].tag == Variant::TAG_BIG)
        {
            BigInt b = *std::get<std::shared_ptr<BigInt>>(args[0].data);
            if (b.sign < 0) b.sign = 1;
            return Variant::fromBig(b);
        }
        return Variant((long long)(toInt(args[0]) < 0 ? -toInt(args[0]) : toInt(args[0])));
    }
    if (fn == "min" || fn == "max")
    {
        ArrayT vals;
        if (args.size() == 1 && args[0].tag == Variant::TAG_ARRAY)
            vals = arrOf(args[0]);
        else
            vals = args;
        if (vals.empty()) return Variant::makeNull();
        bool wantMax = (fn == "max");
        Variant best = vals[0];
        for (size_t i = 1; i < vals.size(); i++)
        {
            bool better = wantMax ? variantLess(best, vals[i]) : variantLess(vals[i], best);
            if (better) best = vals[i];
        }
        return best;
    }
    if (fn == "factorial" || fn == "fac")
    {
        BigInt n = toBig(args.empty() ? Variant(0LL) : args[0]);
        if (n.sign < 0)
        {
            if (g_exec) perr("factorial needs a non-negative integer\n");
            return Variant(0LL);
        }
        long long v = 0;
        if (!n.toLL(v) || v > kBigMathLimit)
        {
            if (g_exec) perr("factorial argument is too large (limit %d)\n", (int)kBigMathLimit);
            return Variant(0LL);
        }
        BigInt r = BigInt::fromLL(1);
        for (long long i = 2; i <= v; i++) r = BigInt::mul(r, BigInt::fromLL(i));
        return Variant::fromBig(r);
    }
    if (fn == "gcd" || fn == "lcm")
    {
        if (args.size() < 2) return Variant(0LL);
        BigInt a = toBig(args[0]);
        BigInt b = toBig(args[1]);
        BigInt g = biGcd(a, b);
        if (fn == "gcd") return Variant::fromBig(g);
        if (g.sign == 0) return Variant(0LL);
        BigInt rem;
        BigInt q = BigInt::divMod(BigInt::mul(biAbs(a), biAbs(b)), g, rem);
        return Variant::fromBig(q);
    }
    if (fn == "comb" || fn == "binom" || fn == "perm")
    {
        if (args.size() < 2) return Variant(0LL);
        BigInt nn = toBig(args[0]);
        BigInt kk = toBig(args[1]);
        if (nn.sign < 0 || kk.sign < 0)
        {
            if (g_exec) perr("%s needs non-negative integers\n", fn.c_str());
            return Variant(0LL);
        }
        long long nv = 0, kv = 0;
        if (!nn.toLL(nv) || !kk.toLL(kv) || nv > kBigMathLimit || kv > nv)
        {
            if (nv > kBigMathLimit)
            {
                if (g_exec) perr("%s argument is too large (limit %d)\n", fn.c_str(), (int)kBigMathLimit);
                return Variant(0LL);
            }
            if (!nn.toLL(nv)) return Variant(0LL);
            return Variant(0LL);
        }
        BigInt r = BigInt::fromLL(1);
        if (fn == "perm")
        {
            for (long long i = 0; i < kv; i++) r = BigInt::mul(r, BigInt::fromLL(nv - i));
        }
        else
        {
            if (kv > nv - kv) kv = nv - kv;
            for (long long i = 1; i <= kv; i++)
            {
                r = BigInt::mul(r, BigInt::fromLL(nv - kv + i));
                BigInt rem;
                r = BigInt::divMod(r, BigInt::fromLL(i), rem);
            }
        }
        return Variant::fromBig(r);
    }
    if (fn == "isPrime" || fn == "nextPrime")
    {
        long long v = 0;
        BigInt n = toBig(args.empty() ? Variant(0LL) : args[0]);
        if (!n.toLL(v))
        {
            if (g_exec) perr("%s argument is too large (64-bit limit)\n", fn.c_str());
            return fn == "isPrime" ? Variant::makeBool(false) : Variant(0LL);
        }
        if (fn == "isPrime") return Variant::makeBool(isPrime64((unsigned long long)v));
        if (v < 2) return Variant(2LL);
        unsigned long long x = (unsigned long long)v + 1;
        if (x < 3) x = 3;
        if (x % 2 == 0) x++;
        while (!isPrime64(x)) x += 2;
        if (x > 0x7FFFFFFFFFFFFFFFULL)
        {
            if (g_exec) perr("nextPrime argument is too large (64-bit limit)\n");
            return Variant(0LL);
        }
        return Variant::fromBig(BigInt::fromLL((long long)x));
    }
    if (fn == "decimal" || fn == "dec")
    {
        if (args.empty()) return makeDec(BigInt(), 0);
        return toDecimalValue(args[0]);
    }
    if (fn == "pow")
    {
        if (args.size() < 2) return Variant(0LL);
        return opPow(args[0], args[1]);
    }
    if (fn == "sqrt")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (v < 0)
        {
            if (g_exec) perr("sqrt needs a non-negative number\n");
            return Variant(0.0);
        }
        return Variant(std::sqrt(v));
    }
    if (fn == "ln" || fn == "log10" || fn == "log2" || fn == "exp")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (fn != "exp" && v <= 0)
        {
            if (g_exec) perr("%s needs a positive number\n", fn.c_str());
            return Variant(0.0);
        }
        if (fn == "ln") return Variant(std::log(v));
        if (fn == "log10") return Variant(std::log10(v));
        if (fn == "log2") return Variant(std::log2(v));
        return Variant(std::exp(v));
    }
    if (fn == "log")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (v <= 0)
        {
            if (g_exec) perr("log needs a positive number\n");
            return Variant(0.0);
        }
        if (args.size() < 2) return Variant(std::log10(v));
        double b = toDouble(args[1]);
        if (b <= 0 || b == 1.0)
        {
            if (g_exec) perr("log base needs a positive number other than 1\n");
            return Variant(0.0);
        }
        return Variant(std::log(v) / std::log(b));
    }
    if (fn == "cbrt")
    {
        if (args.empty()) return Variant(0.0);
        return Variant(std::cbrt(toDouble(args[0])));
    }
    if (fn == "sin" || fn == "cos" || fn == "tan" || fn == "asin" || fn == "acos" || fn == "atan")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (fn == "sin") return Variant(std::sin(v));
        if (fn == "cos") return Variant(std::cos(v));
        if (fn == "tan") return Variant(std::tan(v));
        if (fn == "asin" || fn == "acos")
        {
            if (v < -1.0 || v > 1.0)
            {
                if (g_exec) perr("%s needs a number in [-1, 1]\n", fn.c_str());
                return Variant(0.0);
            }
            return Variant(fn == "asin" ? std::asin(v) : std::acos(v));
        }
        return Variant(std::atan(v));
    }
    if (fn == "atan2" || fn == "hypot")
    {
        if (args.size() < 2) return Variant(0.0);
        double a = toDouble(args[0]), b = toDouble(args[1]);
        if (fn == "atan2") return Variant(std::atan2(a, b));
        return Variant(std::hypot(a, b));
    }
    if (fn == "floor" || fn == "ceil" || fn == "round")
    {
        if (args.empty()) return Variant(0LL);
        double v = toDouble(args[0]);
        if (fn == "floor") return Variant((long long)std::floor(v));
        if (fn == "ceil") return Variant((long long)std::ceil(v));
        return Variant((long long)std::llround(v));
    }
    if (fn == "rand")
    {
        static bool seeded = false;
        if (!seeded) { std::srand((unsigned)std::time(nullptr)); seeded = true; }
        return Variant((double)std::rand() / (double)RAND_MAX);
    }
    if (fn == "randInt")
    {
        static bool seeded2 = false;
        if (!seeded2) { std::srand((unsigned)std::time(nullptr)); seeded2 = true; }
        long long lo = args.size() >= 1 ? toInt(args[0]) : 0;
        long long hi = args.size() >= 2 ? toInt(args[1]) : 100;
        if (hi < lo) std::swap(lo, hi);
        long long span = hi - lo + 1;
        return Variant(lo + (long long)(std::rand() % span));
    }
    if (fn == "assert")
    {
        if (args.empty()) return Variant(0LL);
        if (!isTruthy(args[0]))
        {
            std::string msg = (args.size() >= 2) ? toStr(args[1]) : std::string("assertion failed");
            if (g_exec) perr("assert failed: %s\n", msg.c_str());
            return Variant(0LL);
        }
        return Variant(1LL);
    }
    if (fn == "panic")
    {
        std::string msg = args.empty() ? std::string("panic") : toStr(args[0]);
        if (g_exec) perr("panic: %s\n", msg.c_str());
        return Variant(0LL);
    }
    // 结构化异常：最近一次被 catch 住的异常 / 当前调用栈
    if (fn == "lastError" || fn == "errorInfo")
    {
        DictT d;
        d["type"] = Variant(g_lastErrType.empty() ? std::string("null") : g_lastErrType);
        d["message"] = Variant(g_lastErrMsg);
        d["line"] = Variant((long long)g_lastErrLine);
        d["stack"] = Variant(g_lastErrStack);
        return Variant::makeDict(std::move(d));
    }
    if (fn == "stackTrace")
    {
        ArrayT a;
        for (int i = (int)g_callStack.size() - 1; i >= 0; i--)
        {
            DictT d;
            d["func"] = Variant(g_callStack[i].func);
            d["line"] = Variant((long long)g_callStack[i].line);
            a.push_back(Variant::makeDict(std::move(d)));
        }
        return Variant(a);
    }
    // ---------- 正则（ECMAScript 语法，按字符匹配，中文当一个字符）----------
    // \w / \W 的字符类跟着 locale 走：C locale 只认 ASCII（Linux），
    // Windows 的 msvcrt 却把中文也算字母——同一个脚本两边结果不一样。
    // 这里把 \w 显式展开成「ASCII 字母数字下划线 + CJK 统一汉字」，两个平台就一致了。
    // （脚本里写 \\\\w 这种转义过的字面反斜杠不受影响：反斜杠成对出现时整对原样带走）
    if (fn == "reMatch" || fn == "reFullMatch" || fn == "reFind" || fn == "reFindAll" ||
        fn == "reReplace" || fn == "reReplaceFirst" || fn == "reSplit" || fn == "reGroups")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("%s needs (text, pattern)\n", fn.c_str());
            return Variant(0LL);
        }
        std::string text = toStr(args[0]);
        std::string pat = toStr(args[1]);
        std::wstring wtext = utf8ToW(text);
        std::wstring wpat = utf8ToW(pat);
        // 把 \w / \W 展开成显式字符类：ASCII 字母数字下划线 + CJK 统一汉字。
        // 不展开的话，C locale 只认 ASCII（Linux），Windows 的 msvcrt 却把中文算字母，
        // 同一个脚本两个平台匹配结果不一样。成对的反斜杠（\\w 这种字面量）原样带走。
        auto expandWordClass = [](const std::wstring &in) -> std::wstring
        {
            std::wstring out;
            for (size_t i = 0; i < in.size(); i++)
            {
                wchar_t c = in[i];
                if (c == L'\\' && i + 1 < in.size())
                {
                    wchar_t nx = in[i + 1];
                    if (nx == L'w') { out += L"[0-9A-Za-z_\u4e00-\u9fff]"; i++; continue; }
                    if (nx == L'W') { out += L"[^0-9A-Za-z_\u4e00-\u9fff]"; i++; continue; }
                    // \d 也带上全角数字（U+FF10..FF19）：Windows 的 msvcrt 本来就认
                    if (nx == L'd') { out += L"[0-9\uff10-\uff19]"; i++; continue; }
                    if (nx == L'D') { out += L"[^0-9\uff10-\uff19]"; i++; continue; }
                    out += c;
                    out += nx;
                    i++;
                    continue;
                }
                out += c;
            }
            return out;
        };
        std::wregex re;
        try { re = std::wregex(expandWordClass(wpat)); }
        catch (const std::regex_error &e)
        {
            if (g_exec) perr("bad regex '%s': %s\n", pat.c_str(), e.what());
            return Variant(0LL);
        }
        if (fn == "reMatch")     return Variant::makeBool(std::regex_search(wtext, re));
        if (fn == "reFullMatch") return Variant::makeBool(std::regex_match(wtext, re));
        if (fn == "reFind")
        {
            std::wsmatch m;
            if (std::regex_search(wtext, m, re)) return Variant(wToUtf8(m.str(0)));
            return Variant(std::string(""));
        }
        if (fn == "reFindAll")
        {
            ArrayT out;
            auto begin = std::wsregex_iterator(wtext.begin(), wtext.end(), re);
            auto end = std::wsregex_iterator();
            for (auto it = begin; it != end; ++it)
            {
                out.push_back(Variant(wToUtf8(it->str(0))));
                if (out.size() > 1000000u) break;
            }
            return Variant(out);
        }
        if (fn == "reGroups")
        {
            std::wsmatch m;
            ArrayT out;
            if (std::regex_search(wtext, m, re))
                for (size_t i = 1; i < m.size(); i++)
                    out.push_back(Variant(wToUtf8(m.str(i))));
            return Variant(out);
        }
        if (fn == "reReplace" || fn == "reReplaceFirst")
        {
            std::string rep = (args.size() >= 3) ? toStr(args[2]) : std::string("");
            std::wstring wrep = utf8ToW(rep);
            // $1 / $2 反向引用交给 std::regex_replace；replaceFirst 只换第一个
            if (fn == "reReplaceFirst")
            {
                std::wsmatch m;
                if (!std::regex_search(wtext, m, re)) return Variant(text);
                std::wstring wout = m.prefix().str() + m.format(wrep) + m.suffix().str();
                return Variant(wToUtf8(wout));
            }
            return Variant(wToUtf8(std::regex_replace(wtext, re, wrep)));
        }
        // reSplit
        {
            ArrayT out;
            std::wstring rest = wtext;
            std::wsmatch m;
            while (std::regex_search(rest, m, re))
            {
                out.push_back(Variant(wToUtf8(m.prefix().str())));
                std::wstring m0 = m.str(0);
                rest = m.suffix().str();
                if (m0.empty())   // 空匹配：吃掉一个字符防止死循环
                {
                    if (rest.empty()) break;
                    rest = rest.substr(1);
                }
                if (out.size() > 1000000u) break;
            }
            out.push_back(Variant(wToUtf8(rest)));
            return Variant(out);
        }
    }
    if (fn == "range")
    {
        // range(n) / range(a, b[, step])：右开区间，和 0..n 一致
        long long a0 = 0, b0 = 0, step = 1;
        if (args.size() == 1) { b0 = toInt(args[0]); }
        else if (args.size() >= 2) { a0 = toInt(args[0]); b0 = toInt(args[1]); }
        if (args.size() >= 3)
        {
            step = toInt(args[2]);
            if (step == 0)
            {
                if (g_exec) perr("range step must not be 0\n");
                step = 1;
            }
        }
        ArrayT out;
        if (step > 0)
            for (long long i = a0; i < b0; i += step) { out.push_back(Variant(i)); if (out.size() > 1000000u) break; }
        else
            for (long long i = a0; i > b0; i += step) { out.push_back(Variant(i)); if (out.size() > 1000000u) break; }
        return Variant(out);
    }
    if (fn == "enumerate")
    {
        if (args.empty()) return Variant(ArrayT{});
        ArrayT out;
        if (args[0].tag == Variant::TAG_ARRAY)
        {
            ArrayT &a = arrOf(args[0]);
            for (size_t i = 0; i < a.size(); i++)
            {
                ArrayT pair{Variant((long long)i), a[i]};
                out.push_back(Variant(pair));
            }
        }
        else if (args[0].tag == Variant::TAG_STR)
        {
            std::string s = std::get<std::string>(args[0].data);
            for (int i = 0; i < utf8Len(s); i++)
            {
                ArrayT pair{Variant((long long)i), utf8AtVariant(s, i)};
                out.push_back(Variant(pair));
            }
        }
        return Variant(out);
    }
    if (fn == "zip")
    {
        ArrayT out;
        if (args.size() < 2) return Variant(out);
        size_t n = (size_t)-1;
        for (auto &x : args)
        {
            if (x.tag == Variant::TAG_ARRAY)
                n = std::min(n, arrOf(x).size());
            else
                n = 0;
        }
        for (size_t i = 0; i < n; i++)
        {
            ArrayT row;
            for (auto &x : args) row.push_back(arrOf(x)[i]);
            out.push_back(Variant(row));
        }
        return Variant(out);
    }
    if (fn == "sum")
    {
        // sum(数组) / sum(数组, 初值)：数字相加（大整数、浮点都跟着走）
        Variant acc = (args.size() >= 2) ? args[1] : Variant(0LL);
        if (!args.empty() && args[0].tag == Variant::TAG_ARRAY)
            for (auto &x : arrOf(args[0])) acc = opAdd(acc, x);
        return acc;
    }
#if defined(ESC_WIN_GUI) || defined(ESC_USE_X11) || defined(__APPLE__)
    // ---- 图形窗口（lib/window + lib/game）----
    if (fn == "winSupported") return Variant(escgui::supported() ? 1LL : 0LL);
    if (fn == "winOpen")
    {
        std::string title = args.size() > 0 ? toStr(args[0]) : "EasyScript";
        int w = args.size() > 1 ? (int)toInt(args[1]) : 800;
        int h = args.size() > 2 ? (int)toInt(args[2]) : 600;
        return Variant((long long)(escgui::open(title, w, h) ? 1 : 0));
    }
    if (fn == "winClose") { escgui::close(); return Variant(0LL); }
    if (fn == "winClosed") { return Variant(escgui::closedFlag ? 1LL : 0LL); }
    if (fn == "winPoll") { return Variant((long long)(escgui::poll() ? 1 : 0)); }
    if (fn == "winClear") { escgui::clear(args.empty() ? 0 : (int)toInt(args[0])); return Variant(0LL); }
    if (fn == "winRect")
    {
        if (args.size() < 5) { perr("winRect 要 5 个参数：x y w h 颜色\n"); return Variant(0LL); }
        escgui::rect((int)toInt(args[0]), (int)toInt(args[1]), (int)toInt(args[2]),
                     (int)toInt(args[3]), (int)toInt(args[4]));
        return Variant(0LL);
    }
    if (fn == "winLine")
    {
        if (args.size() < 5) { perr("winLine 要 5 个参数：x1 y1 x2 y2 颜色 [线宽]\n"); return Variant(0LL); }
        escgui::line((int)toInt(args[0]), (int)toInt(args[1]), (int)toInt(args[2]), (int)toInt(args[3]),
                     (int)toInt(args[4]), args.size() > 5 ? (int)toInt(args[5]) : 1);
        return Variant(0LL);
    }
    if (fn == "winCircle")
    {
        if (args.size() < 4) { perr("winCircle 要 4 个参数：圆心x 圆心y 半径 颜色\n"); return Variant(0LL); }
        escgui::circle((int)toInt(args[0]), (int)toInt(args[1]), (int)toInt(args[2]), (int)toInt(args[3]));
        return Variant(0LL);
    }
    if (fn == "winText")
    {
        if (args.size() < 4) { perr("winText 要 4 个参数：x y 文本 颜色 [字号]\n"); return Variant(0LL); }
        escgui::text((int)toInt(args[0]), (int)toInt(args[1]), toStr(args[2]), (int)toInt(args[3]),
                     args.size() > 4 ? (int)toInt(args[4]) : 18);
        return Variant(0LL);
    }
    if (fn == "winFlip") { escgui::flip(); return Variant(0LL); }
    if (fn == "winKey") { return Variant((long long)escgui::key(args.empty() ? 0 : (int)toInt(args[0]))); }
    if (fn == "winMouseX") { return Variant((long long)escgui::mouseX); }
    if (fn == "winMouseY") { return Variant((long long)escgui::mouseY); }
    if (fn == "winMouseDown") { return Variant(escgui::mouseDown ? 1LL : 0LL); }
    if (fn == "winClick")
    {
        // 本帧内的左键按下：读到就清，避免一次点击被多帧当成按住
        long long r = escgui::clickPending ? 1 : 0;
        escgui::clickPending = false;
        return Variant(r);
    }
    if (fn == "winWidth") { return Variant((long long)escgui::gw); }
    if (fn == "winHeight") { return Variant((long long)escgui::gh); }
    if (fn == "winTime") { return Variant(escgui::timeSec()); }
    if (fn == "winFps") { return Variant(escgui::fpsVal); }
    if (fn == "winTitle")
    {
        if (!args.empty()) escgui::setTitle(toStr(args[0]));
        return Variant(0LL);
    }
#else
    if (fn == "winOpen")
    {
        return Variant(0LL);
    }
    if (fn == "winSupported") return Variant(0LL);
    if (fn.rfind("win", 0) == 0) return Variant(0LL);   // 其余窗口函数：安静地什么都不做
#endif
    if (fn == "clamp")
    {
        // clamp(x, lo, hi)：把 x 夹进 [lo, hi]；只给 x 就原样返回
        if (args.empty()) return Variant(0LL);
        if (args.size() < 3) return args[0];
        if (args[0].tag == Variant::TAG_INT && args[1].tag == Variant::TAG_INT && args[2].tag == Variant::TAG_INT)
        {
            long long x = std::get<long long>(args[0].data);
            long long lo = std::get<long long>(args[1].data);
            long long hi = std::get<long long>(args[2].data);
            if (x < lo) return args[1];
            if (x > hi) return args[2];
            return args[0];
        }
        double x = toDouble(args[0]), lo = toDouble(args[1]), hi = toDouble(args[2]);
        if (x < lo) return args[1];
        if (x > hi) return args[2];
        return args[0];
    }
    if (fn == "sorted")
    {
        if (args.empty()) return Variant(ArrayT{});
        if (args[0].tag != Variant::TAG_ARRAY) return Variant(ArrayT{args[0]});
        ArrayT out = arrOf(args[0]);
        // 第二参：函数 = 比较器（bool 谓词或三路都认），真值 = 降序
        if (args.size() >= 2 && args[1].tag == Variant::TAG_FUNC)
        {
            std::string fname = std::get<std::string>(args[1].data);
            if (!isFuncName(fname)) return Variant(out);
            bool three = cmpIsThreeWay(fname, out);
            std::stable_sort(out.begin(), out.end(), [&](const Variant &x, const Variant &y) {
                std::vector<Variant> ca{x, y};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) return false;
                if (three) return toInt(r) < 0;
                return isTruthy(r);
            });
            return Variant(out);
        }
        bool desc = (args.size() >= 2) && isTruthy(args[1]);
        std::stable_sort(out.begin(), out.end(), [desc](const Variant &x, const Variant &y) {
            return desc ? variantLess(y, x) : variantLess(x, y);
        });
        return Variant(out);
    }
    if (fn == "type" || fn == "typeof")
    {
        // type(x) / typeof(x)：返回类型名，写库的时候用来分派
        if (args.empty()) return Variant(std::string("null"));
        switch (args[0].tag)
        {
        case Variant::TAG_INT: return Variant(std::string("int"));
        case Variant::TAG_BIG: return Variant(std::string("int"));
        case Variant::TAG_FLOAT: return Variant(std::string("float"));
        case Variant::TAG_CHR: return Variant(std::string("chr"));
        case Variant::TAG_STR: return Variant(std::string("str"));
        case Variant::TAG_ARRAY: return Variant(std::string(args[0].isTuple ? "tuple" : "array"));
        case Variant::TAG_DICT: return Variant(std::string("dict"));
        case Variant::TAG_SET: return Variant(std::string("set"));
        case Variant::TAG_FUNC: return Variant(std::string("func"));
        case Variant::TAG_PTR: return Variant(std::string("ptr"));
        case Variant::TAG_OBJ: return Variant(objRef(args[0]).type);   // 返回类名
        case Variant::TAG_DEC: return Variant(std::string("decimal"));
        case Variant::TAG_GEN: return Variant(std::string("gen"));
        default: return Variant(std::string("null"));
        }
    }
    if (fn == "writeFile" || fn == "appendFile")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("%s needs (path, text)\n", fn.c_str());
            return Variant(0LL);
        }
        std::string path;
        if (!filePathArg(args, 0, fn.c_str(), path)) return Variant::makeBool(false);
        std::string text = toStr(args[1]);
        // 文件名里带 <>:"|?* 一律拒绝：Windows 写不进去，Linux 虽然能写，
        // 但同一个脚本换到 Windows 就崩，不如两边行为一致、当场说清楚
        size_t badCh = path.find_first_of("<>:\"|?*");
        if (badCh != std::string::npos && !(path[badCh] == ':' && badCh == 1))
        {
            if (g_exec)
                perr("cannot write %s: '%c' is not allowed in Windows file names (use '-' or '_')\n",
                     path.c_str(), path[badCh]);
            return Variant::makeBool(false);
        }
        if (g_trial) return Variant::makeBool(true);   // 试跑：只验逻辑，不落盘
        bool ok = saveTextFile(path, text, fn == "appendFile");
        if (!ok && g_exec) perr("cannot write %s\n", path.c_str());
        return Variant::makeBool(ok);
    }
    if (fn == "readText")
    {
        if (args.empty())
        {
            if (g_exec) perr("readText needs (path)\n");
            return Variant(std::string(""));
        }
        std::string path, text;
        if (!filePathArg(args, 0, "readText", path)) return Variant(std::string(""));
        if (!loadSourceFile(path, text))
        {
            if (g_exec) perr("cannot read %s\n", path.c_str());
            return Variant(std::string(""));
        }
        return Variant(text);
    }
    if (fn == "readBin")
    {
        if (args.empty())
        {
            if (g_exec) perr("readBin needs (path)\n");
            return Variant(0LL);
        }
        std::string path;
        if (!filePathArg(args, 0, "readBin", path)) return Variant(0LL);
        std::ifstream bf(path, std::ios::binary);
        if (!bf)
        {
            if (g_exec) perr("cannot read %s\n", path.c_str());
            return Variant(0LL);
        }
        std::string data((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
        ArrayT out;
        out.reserve(data.size());
        for (size_t i = 0; i < data.size(); i++) out.push_back(Variant((long long)(unsigned char)data[i]));
        return Variant(out);
    }
    if (fn == "writeBin")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("writeBin needs (path, bytes)\n");
            return Variant::makeBool(false);
        }
        std::string path;
        if (!filePathArg(args, 0, "writeBin", path)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);
        std::string data;
        if (args[1].tag == Variant::TAG_ARRAY)
        {
            const ArrayT &a = arrOf(args[1]);
            data.reserve(a.size());
            for (size_t i = 0; i < a.size(); i++) data.push_back((char)(toInt(a[i]) & 255));
        }
        else data = toStr(args[1]);
        std::ofstream of(path, std::ios::binary);
        if (!of)
        {
            if (g_exec) perr("cannot write %s\n", path.c_str());
            return Variant::makeBool(false);
        }
        of.write(data.data(), (std::streamsize)data.size());
        of.close();
        return Variant::makeBool(true);
    }
    if (fn == "lockFile" || fn == "unlockFile")
    {
#ifdef ESC_WASM
        return Variant(-1LL);
#else
        if (fn == "unlockFile")
        {
            if (args.empty()) return Variant::makeBool(false);
            return Variant::makeBool(escUnlockFile(toInt(args[0])));
        }
        if (args.empty())
        {
            if (g_exec) perr("lockFile needs (path[, timeoutMs])\n");
            return Variant(-1LL);
        }
        std::string path;
        if (!filePathArg(args, 0, "lockFile", path)) return Variant(-1LL);
        int timeout = args.size() > 1 ? (int)toInt(args[1]) : 0;
        long long id = escLockFile(path, timeout);
        if (id < 0 && g_exec) perr("lockFile: cannot lock %s (timeout)\n", path.c_str());
        return Variant(id);
#endif
    }
    if (fn == "sqliteOpen" || fn == "sqliteClose" || fn == "sqliteExec" ||
        fn == "sqliteQuery" || fn == "sqliteErr" || fn == "sqliteChanges")
    {
#ifdef ESC_WASM
        if (g_exec) perr("%s is unavailable in wasm\n", fn.c_str());
        return Variant(-1LL);
#else
        sqlLoad();
        if (!g_sql.ok)
        {
            if (g_exec) perr("%s: 找不到 sqlite3 运行库（Windows 需要 sqlite3.dll，Linux/macOS 需要 libsqlite3）\n", fn.c_str());
            return Variant(-1LL);
        }
        if (fn == "sqliteOpen")
        {
            std::string path;
            if (!filePathArg(args, 0, "sqliteOpen", path)) return Variant(-1LL);
            void *db = nullptr;
            if (g_sql.open(path.c_str(), &db) != 0 || !db) return Variant(-1LL);
            long long id = ++g_dbSeq;
            g_dbs[id] = db;
            return Variant(id);
        }
        if (fn == "sqliteErr")
        {
            return Variant(std::string("sqlite: see sqliteExec return code"));
        }
        if (args.empty()) return Variant(-1LL);
        long long id = toInt(args[0]);
        std::map<long long, void *>::iterator it = g_dbs.find(id);
        if (it == g_dbs.end())
        {
            if (g_exec) perr("%s: bad db handle %lld\n", fn.c_str(), id);
            return Variant(-1LL);
        }
        void *db = it->second;
        if (fn == "sqliteClose")
        {
            int rc = g_sql.close(db);
            g_dbs.erase(it);
            return Variant((long long)rc);
        }
        if (fn == "sqliteChanges")
        {
            return Variant((long long)g_sql.changes(db));
        }
        if (args.size() < 2) return Variant(-1LL);
        std::string sql = toStr(args[1]);
        if (fn == "sqliteExec")
        {
            char *err = nullptr;
            int rc = g_sql.exec(db, sql.c_str(), nullptr, nullptr, &err);
            if (rc != 0 && g_exec)
                perr("sqliteExec: %s\n", err ? err : "error");
            return Variant((long long)rc);
        }
        // sqliteQuery -> array of dict（列名 -> 值）
        void *st = nullptr;
        const char *tail = nullptr;
        if (g_sql.prepare(db, sql.c_str(), -1, &st, &tail) != 0 || !st)
        {
            if (g_exec) perr("sqliteQuery: prepare failed\n");
            return Variant(ArrayT());
        }
        int nCol = g_sql.colCount(st);
        std::vector<std::string> names;
        for (int i = 0; i < nCol; i++)
        {
            const char *nm = g_sql.colName(st, i);
            names.push_back(nm ? std::string(nm) : ("c" + std::to_string(i)));
        }
        ArrayT rows;
        while (g_sql.step(st) == 100)   // SQLITE_ROW
        {
            DictT row;
            for (int i = 0; i < nCol; i++)
            {
                int t = g_sql.colType(st, i);
                if (t == 1) row[names[i]] = Variant((long long)g_sql.colInt(st, i));
                else if (t == 2) row[names[i]] = Variant(g_sql.colDouble(st, i));
                else if (t == 5) row[names[i]] = Variant();
                else
                {
                    const unsigned char *tx = g_sql.colText(st, i);
                    row[names[i]] = Variant(tx ? std::string((const char *)tx) : std::string());
                }
            }
            rows.push_back(Variant(row));
        }
        g_sql.finalize(st);
        return Variant(rows);
#endif
    }
    if (fn == "tcpConnect" || fn == "tcpListen" || fn == "tcpAccept" ||
        fn == "tcpSend" || fn == "tcpRecv" || fn == "tcpClose" || fn == "tcpTimeout")
    {
#ifdef ESC_WASM
        if (g_exec) perr("%s needs a real socket, unavailable in wasm\n", fn.c_str());
        return Variant(-1LL);
#else
        escSockInit();
        if (fn == "tcpConnect")
        {
            if (args.size() < 2)
            {
                if (g_exec) perr("tcpConnect needs (host, port[, timeoutMs])\n");
                return Variant(-1LL);
            }
            std::string host = toStr(args[0]);
            int port = (int)toInt(args[1]);
            int timeout = args.size() > 2 ? (int)toInt(args[2]) : 5000;
            struct addrinfo hints;
            memset(&hints, 0, sizeof(hints));
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            struct addrinfo *res = nullptr;
            std::string ps = std::to_string(port);
            if (getaddrinfo(host.c_str(), ps.c_str(), &hints, &res) != 0)
            {
                if (g_exec) perr("tcpConnect: cannot resolve %s\n", host.c_str());
                return Variant(-1LL);
            }
            EscSock s = ESC_BAD_SOCK;
            for (struct addrinfo *p = res; p; p = p->ai_next)
            {
                s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
                if (s == ESC_BAD_SOCK) continue;
                sockSetTimeout(s, timeout);
                if (connect(s, p->ai_addr, (int)p->ai_addrlen) == 0) break;
                sockHardClose(s);
                s = ESC_BAD_SOCK;
            }
            freeaddrinfo(res);
            if (s == ESC_BAD_SOCK)
            {
                if (g_exec) perr("tcpConnect: cannot connect %s:%d\n", host.c_str(), port);
                return Variant(-1LL);
            }
            return Variant(sockRegister(s));
        }
        if (fn == "tcpListen")
        {
            if (args.empty())
            {
                if (g_exec) perr("tcpListen needs (port)\n");
                return Variant(-1LL);
            }
            int port = (int)toInt(args[0]);
            EscSock s = socket(AF_INET, SOCK_STREAM, 0);
            if (s == ESC_BAD_SOCK) return Variant(-1LL);
            int yes = 1;
            setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
            struct sockaddr_in a;
            memset(&a, 0, sizeof(a));
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = INADDR_ANY;
            a.sin_port = htons((unsigned short)port);
            if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 16) != 0)
            {
                if (g_exec) perr("tcpListen: cannot listen on port %d\n", port);
                sockHardClose(s);
                return Variant(-1LL);
            }
            return Variant(sockRegister(s));
        }
        if (fn == "tcpAccept")
        {
            if (args.empty())
            {
                if (g_exec) perr("tcpAccept needs (listenHandle)\n");
                return Variant(-1LL);
            }
            EscSock l = sockGet(toInt(args[0]));
            if (l == ESC_BAD_SOCK)
            {
                if (g_exec) perr("tcpAccept: bad handle\n");
                return Variant(-1LL);
            }
            EscSock c = accept(l, nullptr, nullptr);
            if (c == ESC_BAD_SOCK) return Variant(-1LL);
            return Variant(sockRegister(c));
        }
        if (fn == "tcpSend")
        {
            if (args.size() < 2)
            {
                if (g_exec) perr("tcpSend needs (handle, data)\n");
                return Variant(-1LL);
            }
            EscSock s = sockGet(toInt(args[0]));
            if (s == ESC_BAD_SOCK)
            {
                if (g_exec) perr("tcpSend: bad handle\n");
                return Variant(-1LL);
            }
            std::string data;
            if (args[1].tag == Variant::TAG_ARRAY)
            {
                const ArrayT &a = arrOf(args[1]);
                data.reserve(a.size());
                for (size_t i = 0; i < a.size(); i++) data.push_back((char)(toInt(a[i]) & 255));
            }
            else data = toStr(args[1]);
            int n = (int)send(s, data.data(), (int)data.size(), 0);
            return Variant((long long)n);
        }
        if (fn == "tcpRecv")
        {
            if (args.empty())
            {
                if (g_exec) perr("tcpRecv needs (handle[, maxBytes])\n");
                return Variant(0LL);
            }
            EscSock s = sockGet(toInt(args[0]));
            if (s == ESC_BAD_SOCK)
            {
                if (g_exec) perr("tcpRecv: bad handle\n");
                return Variant(0LL);
            }
            int maxN = args.size() > 1 ? (int)toInt(args[1]) : 4096;
            if (maxN <= 0) maxN = 1;
            std::string buf;
            buf.resize((size_t)maxN);
            int n = (int)recv(s, &buf[0], maxN, 0);
            ArrayT out;
            for (int i = 0; i < n; i++) out.push_back(Variant((long long)(unsigned char)buf[(size_t)i]));
            return Variant(out);
        }
        if (fn == "tcpClose")
        {
            if (args.empty()) return Variant::makeBool(false);
            sockCloseId(toInt(args[0]));
            return Variant::makeBool(true);
        }
        if (fn == "tcpTimeout")
        {
            if (args.size() < 2) return Variant::makeBool(false);
            EscSock s = sockGet(toInt(args[0]));
            if (s == ESC_BAD_SOCK) return Variant::makeBool(false);
            sockSetTimeout(s, (int)toInt(args[1]));
            return Variant::makeBool(true);
        }
#endif
    }
    if (fn == "import")
    {
        if (args.empty())
        {
            if (g_exec) perr("import needs (path)\n");
            return Variant(0LL);
        }
        std::string path = toStr(args[0]);
        if (!g_exec) { if (g_checkMode) runFileInCurrentScope(path); return Variant(0LL); }
        runFileInCurrentScope(path);
        return Variant(0LL);
    }
    if (fn == "gc")
    {
        gcCollect();
        return Variant(g_gcLiveCount);   // 回收后判定存活的容器数
    }
    if (fn == "set")
    {
        SetT s;
        Variant sv(s);
        for (auto &a : args)
            if (!setAddFrom(sv, a)) setInsert(sv, a);   // 单个值也能塞（set(1) = {1}）
        return sv;
    }
    if (fn == "tuple")
    {
        // tuple(1, 2, 3) / tuple()：不可变的定长序列，底层还是 array（省一次大改），
        // 只是带上 isTuple 标记，type() 说 tuple、打印用圆括号、写操作全拒绝
        ArrayT a;
        for (auto &x : args) a.push_back(x);
        Variant tv(a);
        tv.isTuple = true;
        return tv;
    }
    if (fn == "httpsRequest")
    {
        // httpsRequest({url, method, headers, body, timeout}) -> {ok, status, headers, bytes, error}
        // 只发一次请求、不跟重定向（跟随交给 lib/http.esc）
#ifndef ESC_WASM
        DictT d;
        if (!args.empty() && args[0].tag == Variant::TAG_DICT) d = dictOf(args[0]);
        auto gets = [&](const char *k, const std::string &def) -> std::string {
            auto it = d.find(k);
            if (it == d.end() || it->second.tag == Variant::TAG_NULL) return def;
            return toStr(it->second);
        };
        std::string u = gets("url", "");
        std::string method = gets("method", "GET");
        std::string body = gets("body", "");
        int timeoutMs = 30000;
        {
            auto it = d.find("timeout");
            if (it != d.end()) timeoutMs = (int)toInt(it->second);
        }
        std::vector<std::pair<std::string, std::string>> hdrs;
        auto hit = d.find("headers");
        if (hit != d.end() && hit->second.tag == Variant::TAG_DICT)
        {
            const DictT &hd = dictOf(hit->second);
            for (auto &kv : hd) hdrs.push_back(std::make_pair(kv.first, toStr(kv.second)));
        }
        HttpsResp r;
        bool ok = hsDo(u, method, hdrs, body, timeoutMs, r);
        DictT out;
        out["ok"] = Variant::makeBool(ok);
        out["status"] = Variant((long long)r.status);
        out["headers"] = Variant(r.headers);
        ArrayT bytes;
        for (size_t i = 0; i < r.body.size(); i++)
            bytes.push_back(Variant((long long)(unsigned char)r.body[i]));
        out["bytes"] = Variant(bytes);
        out["error"] = Variant(r.err);
        return Variant(out);
#else
        if (g_exec) perr("httpsRequest is not available in the wasm build\n");
        return Variant::makeNull();
#endif
    }
    if (fn == "deepCopy" || fn == "deepcopy")
    {
        if (args.empty())
        {
            if (g_exec) perr("deepCopy needs (x)\n");
            return Variant(0LL);
        }
        return deepCopyImpl(args[0]);
    }
    if (fn == "spawn")
    {
        if (args.empty())
        {
            if (g_exec) perr("spawn needs (cmd)\n");
            return Variant(-1LL);
        }
        return Variant((long long)spawnDetached(toStr(args[0])));
    }
    if (fn == "execOut")
    {
        if (args.empty())
        {
            if (g_exec) perr("execOut needs (cmd)\n");
            return Variant(std::string(""));
        }
        int code = 0;
        std::string out = runCapture(toStr(args[0]), code);
        return Variant(out);
    }
    // system：输出直通终端，返回退出码（想要输出用 execOut，想要两个都要用 execCode）
    if (fn == "system")
    {
        g_voidCall = true;   // 动作类：裸调用别把退出码回显成 0
        if (args.empty())
        {
            if (g_exec) perr("system needs (cmd)\n");
            return Variant(-1LL);
        }
        return Variant(runShellPassthrough(toStr(args[0])));
    }
    if (fn == "execCode")
    {
        if (args.empty())
        {
            if (g_exec) perr("execCode needs (cmd)\n");
            DictT empty;
            empty["code"] = Variant(-1LL);
            empty["out"] = Variant(std::string(""));
            return Variant::makeDict(std::move(empty));
        }
        return execCodeValue(toStr(args[0]));
    }
    // interp(tpl, vars)：模板里 {表达式} / ${表达式} 用 vars 当变量环境求值，{{ }} 输出花括号本身
    if (fn == "interp")
    {
        if (!g_exec) return Variant(args.empty() ? std::string("") : toStr(args[0]));
        std::string tpl = args.empty() ? std::string("") : toStr(args[0]);
        DictT vs;
        if (args.size() >= 2 && args[1].tag == Variant::TAG_DICT) vs = dictOf(args[1]);
        return Variant(interpTemplate(tpl, vs));
    }
    if (fn == "len")
    {        if (args.empty())
        {
            if (g_exec) perr("len needs (x)\n");
            return Variant(0LL);
        }
        if (args[0].tag == Variant::TAG_ARRAY) return Variant((long long)arrOf(args[0]).size());
        if (args[0].tag == Variant::TAG_STR) return Variant((long long)utf8Len(std::get<std::string>(args[0].data)));
        if (args[0].tag == Variant::TAG_DICT) return Variant((long long)dictOf(args[0]).size());
        if (args[0].tag == Variant::TAG_SET) return Variant((long long)setOf(args[0]).size());
        return Variant(1LL);   // chr / 数字都算 1 个
    }
    if (fn == "substr")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("substr needs (string, start [, count])\n");
            return Variant(std::string(""));
        }
        long long st = toInt(args[1]);
        long long cnt = (args.size() >= 3) ? toInt(args[2]) : -1;
        return Variant(utf8Substr(toStr(args[0]), st, cnt));
    }
    if (fn == "upper" || fn == "lower")
    {
        if (args.empty())
        {
            if (g_exec) perr("%s needs (string)\n", fn.c_str());
            return Variant(std::string(""));
        }
        std::string s = toStr(args[0]);
        bool up = (fn == "upper");
        for (auto &c : s)
        {
            if (up && c >= 'a' && c <= 'z')      c = (char)(c - 32);
            else if (!up && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        }
        return Variant(s);
    }
    if (fn == "split")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("split needs (string, sep)\n");
            return Variant(ArrayT());
        }
        std::string s = toStr(args[0]), sep = toStr(args[1]);
        if (sep.empty())
        {
            if (g_exec) perr("split sep cannot be empty\n");
            return Variant(ArrayT());
        }
        ArrayT out;
        size_t pos = 0, f;
        while ((f = s.find(sep, pos)) != std::string::npos)
        {
            out.push_back(Variant(s.substr(pos, f - pos)));
            pos = f + sep.size();
        }
        out.push_back(Variant(s.substr(pos)));
        return Variant(out);
    }
    if (fn == "join")
    {
        if (args.size() < 2 || args[0].tag != Variant::TAG_ARRAY)
        {
            if (g_exec) perr("join needs (array, sep)\n");
            return Variant(std::string(""));
        }
        std::string sep = toStr(args[1]), out;
        const ArrayT &a = arrOf(args[0]);
        for (size_t i = 0; i < a.size(); i++)
        {
            if (i) out += sep;
            out += toStr(a[i]);
        }
        return Variant(out);
    }
    if (fn == "find")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("find needs (string, sub)\n");
            return Variant(-1LL);
        }
        std::string s = toStr(args[0]), sub = toStr(args[1]);
        size_t p = s.find(sub);
        if (p == std::string::npos) return Variant(-1LL);
        return Variant((long long)utf8Len(s.substr(0, p)));   // 返回的是字符下标
    }
    if (fn == "trim")
    {
        if (args.empty())
        {
            if (g_exec) perr("trim needs (string)\n");
            return Variant(std::string(""));
        }
        std::string s = toStr(args[0]);
        size_t a = 0, b = s.size();
        while (a < b && isBlankChar(s[a])) a++;
        while (b > a && isBlankChar(s[b - 1])) b--;
        return Variant(s.substr(a, b - a));
    }
    if (fn == "replace")
    {
        if (args.size() < 3)
        {
            if (g_exec) perr("replace needs (string, from, to)\n");
            return Variant(std::string(""));
        }
        std::string s = toStr(args[0]), from = toStr(args[1]), to = toStr(args[2]);
        if (from.empty()) return Variant(s);
        std::string out;
        size_t pos = 0, f;
        while ((f = s.find(from, pos)) != std::string::npos)
        {
            out += s.substr(pos, f - pos);
            out += to;
            pos = f + from.size();
        }
        out += s.substr(pos);
        return Variant(out);
    }
    return Variant(0LL);
}

// 取容器的第 i 个元素：数组 -> 元素，字符串 -> 字符
bool elemAt(const Variant &c, int i, Variant &out)
{
    if (c.tag == Variant::TAG_ARRAY)
    {
        const ArrayT &a = arrOf(c);
        if (i < 0 || i >= (int)a.size()) return false;
        out = a[i];
        return true;
    }
    if (c.tag == Variant::TAG_STR)
    {
        const std::string &s = std::get<std::string>(c.data);
        if (i < 0 || i >= utf8Len(s)) return false;
        out = utf8AtVariant(s, i);
        return true;
    }
    if (c.tag == Variant::TAG_DICT)
    {
        // 遍历字典给的是键（按 key 排序，稳定）
        const DictT &d = dictOf(c);
        if (i < 0 || i >= (int)d.size()) return false;
        auto it = d.begin();
        std::advance(it, i);
        out = Variant(it->first);
        return true;
    }
    return false;
}

// foreach 取一对：数组/字符串给 (下标, 元素)；字典给 (键, 值)
// 单变量形式（wantPair=false）时：数组给元素、字典给键
void foreachPair(const Variant &c, int i, bool wantPair, Variant &idx, Variant &elem)
{
    idx = Variant((long long)i);
    elem = Variant(0LL);
    if (c.tag == Variant::TAG_DICT)
    {
        const DictT &d = dictOf(c);
        std::vector<std::string> ks = dictKeysOrdered(d);
        if (i < 0 || i >= (int)ks.size()) return;
        idx = Variant(ks[i]);
        auto it = d.find(ks[i]);
        elem = wantPair ? (it == d.end() ? Variant(0LL) : it->second) : Variant(ks[i]);
        return;
    }
    if (c.tag == Variant::TAG_SET)
    {
        // 集合按插入顺序取第 i 个；带下标时给位置序号
        const SetT &s = setOf(c);
        std::vector<std::string> ks = dictKeysOrdered(s);
        if (i < 0 || i >= (int)ks.size()) return;
        auto it = s.find(ks[i]);
        elem = (it == s.end()) ? Variant(0LL) : it->second;
        return;
    }
    elemAt(c, i, elem);
}

// 读一个元素（数组元素 / 字符串字符），越界或类型不对都报错，返回 0
Variant elemCopy(Variant &c, long long i, const std::string &name)
{
    if (c.tag == Variant::TAG_ARRAY)
    {
        ArrayT &arr = arrOf(c);
        if (i < 0 || i >= (long long)arr.size())
        {
            if (g_exec) perr("index %lld out of range (size %d)\n", i, (int)arr.size());
            return Variant(0LL);
        }
        return arr[i];
    }
    if (c.tag == Variant::TAG_STR)
    {
        std::string &s = std::get<std::string>(c.data);
        if (i < 0 || i >= (long long)utf8Len(s))
        {
            if (g_exec) perr("index %lld out of range (size %d)\n", i, utf8Len(s));
            return Variant(0LL);
        }
        return utf8AtVariant(s, i);
    }
    perr("%s is not an array or string\n", name.c_str());
    return Variant(0LL);
}

// 下面几个定义在 Parser 之后（要用到 execTokenBlock）
Variant callFuncByName(const std::string &nm, std::vector<Variant> &args, bool &found, const std::vector<char> *given);

// 在 cls（含父类链）上调方法 m；selfSlot 指向对象本身，方法里改 this 会写回 *selfSlot
Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots,
                     const std::vector<char> *given);
Variant callStaticMethod(const std::string &cls, const std::string &m,
                         std::vector<Variant> &args, bool &found,
                         const std::vector<Variant *> *argSlots = nullptr,
                         const std::vector<char> *given = nullptr);
Variant applyArrayMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
Variant applyStrMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
Variant applyDictMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
Variant applySetMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
Variant applyEnumValMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
int asyncSpawn(const std::string &fn, const std::vector<Variant> &args);
Variant asyncAwait(int id);
Variant asyncDecArg(const std::string &s);
std::string asyncEncResult(const Variant &v);
bool isFuncName(const std::string &nm);

// 报错位置对应的源码：优先按 Token 记的来源编号，取不到再退到当前 Parser 绑定的 Lexer
static thread_local std::string t_errSrcBuf;   // 池子在执行期还会增长，拷一份再返回指针
const std::string *errSrcText()
{
    t_errSrcBuf = srcText(g_errSrcId);
    if (!t_errSrcBuf.empty()) return &t_errSrcBuf;
    if (g_curLex && !g_curLex->src.empty()) return &g_curLex->src;
    return nullptr;
}

// 「undefined var 名字」：把行列修正到当前行里那个名字上（找不到就原样返回 false）
bool fixupErrToIdent(const char *msg)
{
    const std::string *ps = errSrcText();
    if (!ps || !msg || g_errLine <= 0) return false;
    std::string m(msg);
    const std::string pf = "undefined var ";
    if (m.compare(0, pf.size(), pf) != 0) return false;
    std::string nmv = m.substr(pf.size());
    while (!nmv.empty() && (nmv.back() == '\n' || nmv.back() == ' ' || nmv.back() == '\r')) nmv.pop_back();
    if (nmv.empty()) return false;
    const std::string &s = *ps;
    int ln = 1;
    size_t b = 0;
    while (b < s.size() && ln < g_errLine)
    {
        if (s[b] == '\n') ln++;
        b++;
    }
    if (ln != g_errLine) return false;
    size_t e = s.find('\n', b);
    if (e == std::string::npos) e = s.size();
    std::string text = s.substr(b, e - b);
    size_t at = text.find(nmv);
    if (at == std::string::npos) return false;
    g_errCol = (int)at + 1;
    return true;
}

// 出错行的源码 + 插入符：列号是字节列，这里换成显示宽度（中文等全角按 2 列、tab 按 4 对齐）
// 返回拼好的文本（而不是直接 printf）：DAP 调试时要把它塞进 output 事件
std::string errLineCtxText(const char *msg)
{
    std::string o;
    const std::string *ps = errSrcText();
    if (!ps || g_errLine <= 0) return o;
    (void)msg;
    const std::string &s = *ps;
    int ln = 1;
    size_t b = 0;
    while (b < s.size() && ln < g_errLine)
    {
        if (s[b] == '\n') ln++;
        b++;
    }
    if (ln != g_errLine) return o;
    size_t e = s.find('\n', b);
    if (e == std::string::npos) e = s.size();
    std::string text = s.substr(b, e - b);
    if (!text.empty() && text.back() == '\r') text.pop_back();
    if (text.size() > 240)
    {
        text = text.substr(0, 240);
    }
    o += "    " + text + "\n";

    int limit = (g_errCol > 0 ? g_errCol - 1 : 0);
    (void)msg;
    int width = 0;
    for (int i = 0; i < (int)text.size() && i < limit; i++)
    {
        unsigned char c = (unsigned char)text[i];
        if (c == '\t') { width += 4 - (width % 4); continue; }
        if (c < 0x80) { width += 1; continue; }
        if ((c & 0xC0) != 0x80) width += 2;   // UTF-8 首字节：全角字符按两列
    }
    o += "    " + std::string((size_t)width, ' ') + "^\n";
    return o;
}

