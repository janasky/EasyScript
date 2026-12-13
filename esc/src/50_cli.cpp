// ===================== 语言服务器（esc --lsp） =====================
// 极简 JSON-RPC over stdio：initialize / 文档同步 / completion / hover，
// 诊断直接起一个自己的 --diagnose 子进程来做，保证和命令行报的错一模一样。
// 一个进程只服务一个编辑器窗口，吃不掉 UI 线程，也不需要额外依赖。
namespace lsp
{
struct JVal;
using JP = std::shared_ptr<JVal>;

struct JVal
{
    int kind = 0;                 // 0 null 1 bool 2 num 3 str 4 arr 5 obj
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JP> arr;
    std::vector<std::pair<std::string, JP>> obj;

    JP get(const std::string &k) const
    {
        if (kind != 5) return JP();
        for (auto &kv : obj)
            if (kv.first == k) return kv.second;
        return JP();
    }
};

static unsigned hexv(char c)
{
    if (c >= '0' && c <= '9') return (unsigned)(c - '0');
    if (c >= 'a' && c <= 'f') return (unsigned)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (unsigned)(c - 'A' + 10);
    return 0;
}

static void utf8Of(unsigned cp, std::string &out)
{
    if (cp < 0x80) { out += (char)cp; return; }
    if (cp < 0x800)
    {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
        return;
    }
    if (cp < 0x10000)
    {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
        return;
    }
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
}

struct Parser
{
    const std::string &t;
    size_t i = 0;
    explicit Parser(const std::string &src) : t(src) {}

    void ws()
    {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) i++;
    }

    std::string str()
    {
        std::string out;
        if (i >= t.size() || t[i] != '"') return out;
        i++;
        while (i < t.size())
        {
            char c = t[i];
            if (c == '"') { i++; break; }
            if (c == '\\')
            {
                i++;
                if (i >= t.size()) break;
                char e = t[i++];
                switch (e)
                {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u':
                    {
                        unsigned cp = 0;
                        for (int k = 0; k < 4 && i < t.size(); k++) cp = cp * 16 + hexv(t[i++]);
                        // 代理对：合起来再输出
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 5 < t.size() && t[i] == '\\' && t[i + 1] == 'u')
                        {
                            i += 2;
                            unsigned lo = 0;
                            for (int k = 0; k < 4 && i < t.size(); k++) lo = lo * 16 + hexv(t[i++]);
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        if (cp < 0xD800 || cp > 0xDFFF) utf8Of(cp, out);
                        break;
                    }
                    default: out += e; break;
                }
                continue;
            }
            out += c;
            i++;
        }
        return out;
    }

    JP val()
    {
        ws();
        JP v = std::make_shared<JVal>();
        if (i >= t.size()) return v;
        char c = t[i];
        if (c == '{')
        {
            v->kind = 5;
            i++;
            ws();
            if (i < t.size() && t[i] == '}') { i++; return v; }
            while (i < t.size())
            {
                ws();
                if (i >= t.size() || t[i] != '"') break;
                std::string k = str();
                ws();
                if (i < t.size() && t[i] == ':') i++;
                v->obj.emplace_back(k, val());
                ws();
                if (i < t.size() && t[i] == ',') { i++; continue; }
                if (i < t.size() && t[i] == '}') i++;
                break;
            }
            return v;
        }
        if (c == '[')
        {
            v->kind = 4;
            i++;
            ws();
            if (i < t.size() && t[i] == ']') { i++; return v; }
            while (i < t.size())
            {
                v->arr.push_back(val());
                ws();
                if (i < t.size() && t[i] == ',') { i++; continue; }
                if (i < t.size() && t[i] == ']') i++;
                break;
            }
            return v;
        }
        if (c == '"') { v->kind = 3; v->s = str(); return v; }
        if (c == 't') { v->kind = 1; v->b = true; i += 4; return v; }
        if (c == 'f') { v->kind = 1; v->b = false; i += 5; return v; }
        if (c == 'n') { v->kind = 0; i += 4; return v; }
        size_t st = i;
        while (i < t.size() && (isdigit((unsigned char)t[i]) || t[i] == '-' || t[i] == '+' ||
                                t[i] == '.' || t[i] == 'e' || t[i] == 'E')) i++;
        v->kind = 2;
        v->n = atof(t.substr(st, i - st).c_str());
        return v;
    }
};

static std::string esc(const std::string &s)
{
    std::string o;
    o.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); i++)
    {
        unsigned char c = (unsigned char)s[i];
        switch (c)
        {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char buf[8]; snprintf(buf, sizeof buf, "\\u%04x", c); o += buf; }
                else o += (char)c;
        }
    }
    return o;
}

// ---- 文档里能认出来的符号（够补全/hover 用，不做完整语义分析）----
struct Sym
{
    std::string name;
    std::string kind;         // func / class / struct / var / import
    std::string detail;       // 签名或类型
    int line = 0;             // 0 基
};

struct DocInfo
{
    std::vector<Sym> vars;
    std::vector<Sym> funcs;
    std::vector<Sym> types;
    std::vector<Sym> imports;
    std::map<std::string, std::vector<Sym>> members;   // 类名 → 成员
};

static bool isIdChar(char c) { return isalnum((unsigned char)c) || c == '_'; }

static bool isTypeWord(const std::string &w)
{
    static const char *k[] = {"int", "float", "bool", "str", "string", "chr", "array", "dict",
                              "ptr", "void", "funcref", "let", "var", "const", "decimal", "bigint", nullptr};
    for (int i = 0; k[i]; i++)
        if (w == k[i]) return true;
    return false;
}

// 从 pos 起跳空白
static void skipSp(const std::string &s, size_t &p)
{
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) p++;
}

static std::string takeId(const std::string &s, size_t &p)
{
    size_t st = p;
    while (p < s.size() && isIdChar(s[p])) p++;
    return s.substr(st, p - st);
}

// 找这一行里「类型 名字」的名字与类型（粗略但够用）
static DocInfo scan(const std::string &text)
{
    DocInfo d;
    std::vector<std::string> lines;
    {
        std::string cur;
        for (size_t i = 0; i < text.size(); i++)
        {
            if (text[i] == '\n') { lines.push_back(cur); cur.clear(); }
            else if (text[i] != '\r') cur += text[i];
        }
        lines.push_back(cur);
    }

    std::string cls;                 // 当前所在类
    int depth = 0;
    for (size_t ln = 0; ln < lines.size(); ln++)
    {
        const std::string &raw = lines[ln];
        // 去掉注释
        std::string line;
        for (size_t i = 0; i < raw.size(); i++)
        {
            if (raw[i] == '#') break;
            line += raw[i];
        }
        size_t p = 0;
        skipSp(line, p);
        if (p >= line.size()) continue;

        // 花括号深度：用来判断是否还在类体里
        int braces = 0;
        for (char c : line) { if (c == '{') braces++; else if (c == '}') braces--; }

        std::string w1 = takeId(line, p);
        skipSp(line, p);
        std::string w2, w3;
        if (w1 == "func")
        {
            std::string name = takeId(line, p);
            if (!name.empty())
            {
                // 签名：从名字往后到 { 或行尾
                size_t q = p;
                while (q < line.size() && line[q] != '{') q++;
                std::string sig = line.substr(p, q - p);
                while (sig.size() && sig.back() == ' ') sig.pop_back();
                Sym s;
                s.name = name;
                s.kind = "func";
                s.detail = "func " + name + sig;
                s.line = (int)ln;
                if (cls.empty()) d.funcs.push_back(s);
                else d.members[cls].push_back(s);
            }
        }
        else if (w1 == "class" || w1 == "struct" || w1 == "interface" || w1 == "enum" || w1 == "abstract")
        {
            size_t q = p;
            std::string kw = w1;
            if (w1 == "abstract")
            {
                kw = "class";
                skipSp(line, q);
                std::string nx = takeId(line, q);
                if (nx != "class" && nx != "struct") nx.clear();
            }
            std::string name = takeId(line, q);
            if (!name.empty())
            {
                Sym s;
                s.name = name;
                s.kind = (kw == "struct") ? "struct" : "class";
                s.detail = s.kind + " " + name;
                s.line = (int)ln;
                d.types.push_back(s);
                cls = name;
                depth = braces;          // 本行的 { 已计入
            }
        }
        else if (w1 == "import")
        {
            std::string mod = takeId(line, p);   // import lib/xxx.esc 这种取不到全路径，取文件名主干
            Sym s;
            s.name = mod;
            s.kind = "import";
            s.detail = "import " + line.substr(line.find("import") + 6);
            s.line = (int)ln;
            d.imports.push_back(s);
        }
        else
        {
            // 变量：类型 名字（类型可能是已知类名）
            std::string t2 = takeId(line, p);
            if (!t2.empty())
            {
                skipSp(line, p);
                // 跳过泛型 array<int>
                if (p < line.size() && line[p] == '<')
                {
                    int dep = 0;
                    while (p < line.size())
                    {
                        if (line[p] == '<') dep++;
                        else if (line[p] == '>') { dep--; if (dep == 0) { p++; break; } }
                        p++;
                    }
                    skipSp(line, p);
                }
                std::string name = takeId(line, p);
                if (!name.empty() && (isTypeWord(w1) || w1 == t2))
                {
                    Sym s;
                    s.name = name;
                    s.kind = "var";
                    s.detail = w1 + " " + name;
                    s.line = (int)ln;
                    if (cls.empty()) d.vars.push_back(s);
                    else d.members[cls].push_back(s);
                }
            }
        }
        depth += braces;
        if (depth <= 0 && !cls.empty())
        {
            depth = 0;
            cls.clear();
        }
    }
    return d;
}

// 光标所在前缀：返回本行到 cursor 的文本
static std::string linePrefix(const std::string &text, int line, int ch)
{
    size_t pos = 0;
    int cur = 0;
    while (pos < text.size() && cur < line)
    {
        if (text[pos] == '\n') cur++;
        pos++;
    }
    std::string out;
    int n = 0;
    while (pos < text.size() && text[pos] != '\n' && n < ch)
    {
        out += text[pos];
        pos++;
        n++;
    }
    return out;
}

static const std::vector<std::string> &keywordList()
{
    static const std::vector<std::string> k = {
        "func", "return", "if", "elif", "else", "while", "do", "for", "foreach", "in", "step",
        "break", "continue", "switch", "case", "default", "fallthrough", "match", "when", "yield", "pass",
        "try", "catch", "finally", "throw", "defer",
        "let", "var", "int", "float", "bool", "str", "string", "chr", "array", "dict", "ptr", "void",
        "const", "funcref", "class", "struct", "enum", "interface", "abstract", "private", "protected",
        "public", "static", "override", "super", "this", "init", "get", "set", "extends",
        "namespace", "import", "as", "using", "replace", "global", "export", "operator", "input",
        "null", "true", "false", "and", "or", "not", "is"};
    return k;
}

static const std::vector<std::string> &builtinList()
{
    static const std::vector<std::string> b = {
        "abs", "appendFile", "assert", "ceil", "chr", "cwd", "enumerate", "errorInfo", "exists", "exit",
        "fileSize", "find", "float", "floor", "format", "gc", "getenv", "import", "int", "isDir",
        "isFile", "join", "lastError", "len", "lower", "makeTime", "max", "min", "mkdir", "now", "nowMs",
        "ord", "panic", "pow", "print", "rand", "randInt", "range", "readDir", "readText", "reFind",
        "reFindAll", "reFullMatch", "reGroups", "reMatch", "removeFile", "renameFile", "replace",
        "reReplace", "reReplaceFirst", "reSplit", "round", "sleep", "sorted", "split", "sqrt",
        "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "hypot",
        "ln", "log", "log2", "log10", "exp", "cbrt",
        "factorial", "fac", "gcd", "decimal", "dec", "limit", "lcm", "comb", "binom", "perm",
        "isPrime", "nextPrime", "stackTrace", "str", "substr", "timeParts", "trim", "type", "typeof",
        "upper", "writeFile", "zip", "sum", "clamp", "download", "fetch",
        "thread", "threadWait", "threadRunning"};
    return b;
}

static const std::vector<std::string> &methodList(const std::string &type)
{
    static const std::vector<std::string> arr = {
        "push(v)", "pop()", "insert(i, v)", "remove(i)", "sort(cmp?)", "rsort()", "reverse()",
        "clear()", "len()", "size()", "count(v?)", "contains(v)", "index(v)", "indexOf(v)",
        "slice(st, en?)", "concat(x)", "join(sep)", "sum()", "min()", "max()", "first()", "last()",
        "clone()", "unique()", "find(v|fn)", "findIndex(v|fn)", "every(fn)", "some(fn)",
        "sorted(cmp?)", "rsorted(cmp?)", "reversed()", "map(fn)", "filter(fn)", "each(fn)",
        "forEach(fn)", "reduce(fn, init?)", "avg()", "maxBy(fn)", "minBy(fn)", "flat(d?)",
        "flatMap(fn)", "chunk(n)", "fill(v)", "shuffle()", "removeIf(fn)", "splice(i, n)",
        "findLast(fn)", "findLastIndex(fn)", "groupBy(fn)", "length"};
    static const std::vector<std::string> strm = {
        "len()", "size()", "upper()", "lower()", "toUpper()", "toLower()", "trim()", "ltrim()",
        "rtrim()", "trimLeft()", "trimRight()", "contains(x)", "has(x)", "find(x)", "index(x)",
        "indexOf(x)", "reverse()", "startsWith(x)", "endsWith(x)", "replace(a, b)", "replaceAll(a, b)",
        "repeat(n)", "substr(st, n?)", "slice(st, en?)", "substring(st, en?)", "at(i)", "charAt(i)",
        "char(i)", "split(sep)", "chars()", "lines()", "splitLines()", "count(x?)", "toInt()",
        "toFloat()", "padLeft(n, s)", "padStart(n, s)", "padRight(n, s)", "padEnd(n, s)",
        "capitalize()", "title()", "byteLen()", "charCodeAt(i)", "codePointAt(i)", "ord(i)", "length"};
    static const std::vector<std::string> dictm = {
        "len()", "size()", "count()", "keys()", "values()", "items()", "has(k)", "contains(k)",
        "get(k, def?)", "set(k, v)", "remove(k)", "delete(k)", "clear()", "merge(d)", "map(fn)",
        "filter(fn)", "forEach(fn)", "each(fn)", "invert()", "pick(keys)", "omit(keys)", "clone()",
        "name(v)", "keyOf(v)", "value(k)", "length"};
    static const std::vector<std::string> empty;
    if (type == "array") return arr;
    if (type == "string" || type == "str") return strm;
    if (type == "dict") return dictm;
    return empty;
}

// 生成一条补全项 JSON
static std::string item(const std::string &label, int kind, const std::string &detail)
{
    std::string o = "{\"label\":\"" + esc(label) + "\",\"kind\":" + std::to_string(kind) +
                    ",\"insertText\":\"" + esc(label) + "\"";
    if (!detail.empty()) o += ",\"detail\":\"" + esc(detail) + "\"";
    o += "}";
    return o;
}

static std::string completion(const std::string &text, int line, int ch)
{
    DocInfo d = scan(text);
    std::string pre = linePrefix(text, line, ch);
    // 去掉行尾空白
    std::vector<std::string> items;
    bool afterDot = false;
    {
        size_t p = pre.size();
        while (p > 0 && (pre[p - 1] == ' ' || pre[p - 1] == '\t')) p--;
        if (p > 0 && pre[p - 1] == '.')
        {
            afterDot = true;
            p--;
            size_t e = p;
            while (p > 0 && isIdChar(pre[p - 1])) p--;
            std::string recv = pre.substr(p, e - p);
            // 接收者的类型：变量表里查，查不到就当未知
            std::string typ;
            for (auto &v : d.vars)
                if (v.name == recv)
                {
                    size_t sp = v.detail.find(' ');
                    typ = v.detail.substr(0, sp);
                    break;
                }
            if (typ == "array" || typ == "string" || typ == "str" || typ == "dict")
            {
                for (auto &m : methodList(typ)) items.push_back(item(m.substr(0, m.find('(')), 2, "func " + m));
            }
            else
            {
                // 类成员优先，类不认识就给所有类的成员 + 三种容器方法
                if (!typ.empty() && d.members.count(typ))
                    for (auto &m : d.members[typ]) items.push_back(item(m.name, m.kind == "func" ? 2 : 5, m.detail));
                else
                {
                    for (auto &kv : d.members)
                        for (auto &m : kv.second) items.push_back(item(m.name, m.kind == "func" ? 2 : 5, m.detail));
                    for (auto &t : {"array", "string", "dict"})
                        for (auto &m : methodList(t)) items.push_back(item(m.substr(0, m.find('(')), 2, "func " + m));
                }
            }
        }
    }
    if (!afterDot)
    {
        for (auto &v : d.vars) items.push_back(item(v.name, 6, v.detail));
        for (auto &f : d.funcs) items.push_back(item(f.name, 3, f.detail));
        for (auto &t : d.types) items.push_back(item(t.name, 7, t.detail));
        for (auto &i : d.imports) items.push_back(item(i.name, 9, i.detail));
        for (auto &b : builtinList()) items.push_back(item(b, 3, "builtin"));
        for (auto &k : keywordList()) items.push_back(item(k, 14, "keyword"));
    }
    std::string out = "[";
    for (size_t i = 0; i < items.size(); i++)
    {
        if (i) out += ",";
        out += items[i];
    }
    out += "]";
    return out;
}

// 取第 line 行的整行文本（0 基）
static std::string lineText(const std::string &text, int line)
{
    size_t pos = 0;
    int cur = 0;
    while (pos < text.size() && cur < line)
    {
        if (text[pos] == '\n') cur++;
        pos++;
    }
    size_t e = pos;
    while (e < text.size() && text[e] != '\n' && text[e] != '\r') e++;
    std::string s = text.substr(pos, e - pos);
    return s;
}

static std::string hover(const std::string &text, int line, int ch)
{
    DocInfo d = scan(text);
    std::string full = lineText(text, line);
    size_t p = (size_t)(ch < 0 ? 0 : ch);
    if (p > full.size()) p = full.size();
    size_t e = p;
    while (p > 0 && isIdChar(full[p - 1])) p--;
    while (e < full.size() && isIdChar(full[e])) e++;
    std::string word = full.substr(p, e - p);
    if (word.empty()) return "null";
    std::string found;
    for (auto &f : d.funcs) if (f.name == word) { found = f.detail; break; }
    if (found.empty())
        for (auto &t : d.types) if (t.name == word) { found = t.detail; break; }
    if (found.empty())
        for (auto &v : d.vars) if (v.name == word) { found = v.detail; break; }
    if (found.empty())
        for (auto &b : builtinList()) if (b == word) { found = "builtin " + word; break; }
    if (found.empty()) return "null";
    std::string md = "```esc\n" + found + "\n```";
    return "{\"contents\":{\"kind\":\"markdown\",\"value\":\"" + esc(md) + "\"}}";
}

static std::string exePath(const std::string &argv0)
{
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n > 0) return std::string(buf, n);
#endif
    return argv0;
}

static std::string tmpPath()
{
    const char *t = getenv("TEMP");
    if (!t) t = getenv("TMPDIR");
    if (!t) t = "/tmp";
    return std::string(t) + "/esc_lsp_diag.esc";
}

// 诊断直接在进程内跑一遍「只解析不执行」（和 --check 同一套 g_exec=false 路径），
// 比起子进程快，也不用担心管道/路径；跑完把全局状态原样恢复。
static std::string diagnostics(const std::string &exe, const std::string &text)
{
    (void)exe;
    bool se = g_exec, sc = g_checkMode, ss = g_stopOnError, sj = g_diagJson;
    auto sd = g_diags;
    auto sk = g_errSeenKeys;
    int sErr = g_errorCount, sDup = g_errDupHidden, sOvf = g_errOverflow;

    g_diags.clear();
    g_errSeenKeys.clear();
    g_errDupHidden = 0;
    g_errOverflow = 0;
    g_errorCount = 0;
    g_exec = false;
    g_checkMode = true;
    g_stopOnError = false;
    g_diagJson = true;

    try
    {
        ::Lexer lex(text);
        ::Parser p(lex);
        p.parseProgram();
    }
    catch (...)
    {
    }

    std::string out = "[";
    bool first = true;
    for (auto &d : g_diags)
    {
        int L = d.line - 1, C = d.col - 1;
        if (L < 0) L = 0;
        if (C < 0) C = 0;
        if (!first) out += ",";
        first = false;
        out += "{\"range\":{\"start\":{\"line\":" + std::to_string(L) + ",\"character\":" + std::to_string(C) +
               "},\"end\":{\"line\":" + std::to_string(L) + ",\"character\":" + std::to_string(C + 1) +
               "}},\"severity\":1,\"source\":\"esc\",\"message\":\"" + esc(d.msg) + "\"}";
    }
    out += "]";

    g_exec = se;
    g_checkMode = sc;
    g_stopOnError = ss;
    g_diagJson = sj;
    g_diags = sd;
    g_errSeenKeys = sk;
    g_errorCount = sErr;
    g_errDupHidden = sDup;
    g_errOverflow = sOvf;
    return out;
}
}   // namespace lsp

// ---- LSP 主循环（消息收发全从这里走）----
static int lspRun(int argc, char **argv)
{
    std::string exe = lsp::exePath(argc > 0 ? argv[0] : "esc");
    std::map<std::string, std::string> docs;

    std::cout.setf(std::ios::unitbuf);   // 每条消息立刻刷出去，编辑器才不会等

    while (true)
    {
        size_t len = 0;
        bool any = false;
        std::string line;
        bool eof = false;
        while (true)
        {
            int c = std::cin.get();
            if (c == EOF) { eof = true; break; }
            if (c == '\n')
            {
                std::string l = line;
                if (!l.empty() && l.back() == '\r') l.pop_back();
                if (l.empty()) break;
                if (l.size() > 15 && l.compare(0, 15, "Content-Length:") == 0) len = (size_t)atoll(l.c_str() + 15);
                any = true;
                line.clear();
            }
            else line += (char)c;
        }
        if (eof) break;
        if (!any || len == 0) continue;

        std::string body;
        body.resize(len);
        std::cin.read(&body[0], (std::streamsize)len);
        if ((size_t)std::cin.gcount() != len) break;

        lsp::Parser jp(body);
        lsp::JP req = jp.val();
        if (!req || req->kind != 5) continue;
        lsp::JP m = req->get("method");
        lsp::JP idv = req->get("id");
        std::string method = (m && m->kind == 3) ? m->s : "";
        std::string idraw;
        if (idv)
        {
            if (idv->kind == 2) idraw = (idv->n == (double)(long long)idv->n) ? std::to_string((long long)idv->n) : std::to_string(idv->n);
            else if (idv->kind == 3) idraw = "\"" + lsp::esc(idv->s) + "\"";
        }
        auto reply = [&](const std::string &result) {
            std::string o = "{\"jsonrpc\":\"2.0\",\"id\":" + (idraw.empty() ? "null" : idraw) + ",\"result\":" + result + "}";
            std::cout << "Content-Length: " << o.size() << "\r\n\r\n" << o;
        };
        auto notify = [&](const std::string &method2, const std::string &params) {
            std::string o = "{\"jsonrpc\":\"2.0\",\"method\":\"" + method2 + "\",\"params\":" + params + "}";
            std::cout << "Content-Length: " << o.size() << "\r\n\r\n" << o;
        };

        lsp::JP params = req->get("params");
        if (method == "initialize")
        {
            std::string caps = "{\"capabilities\":{\"textDocumentSync\":1,\"completionProvider\":{\"triggerCharacters\":[\".\"]},"
                               "\"hoverProvider\":true},\"serverInfo\":{\"name\":\"esc-lsp\",\"version\":\"" + std::string(ESC_VERSION) + "\"}}";
            reply(caps);
        }
        else if (method == "shutdown")
        {
            reply("null");
        }
        else if (method == "exit")
        {
            break;
        }
        else if (method == "textDocument/didOpen" || method == "textDocument/didChange")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            if (!td) continue;
            lsp::JP uri = td->get("uri");
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            std::string text;
            if (method == "textDocument/didOpen")
            {
                lsp::JP t = td->get("text");
                if (t && t->kind == 3) text = t->s;
            }
            else
            {
                lsp::JP ch = params->get("contentChanges");
                if (ch && ch->kind == 4 && !ch->arr.empty())
                {
                    lsp::JP t = ch->arr.back()->get("text");
                    if (t && t->kind == 3) text = t->s;
                }
            }
            docs[u] = text;
            std::string diags = lsp::diagnostics(exe, text);
            notify("textDocument/publishDiagnostics", "{\"uri\":\"" + lsp::esc(u) + "\",\"diagnostics\":" + diags + "}");
        }
        else if (method == "textDocument/didClose")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP uri = td ? td->get("uri") : lsp::JP();
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            docs.erase(u);
            notify("textDocument/publishDiagnostics", "{\"uri\":\"" + lsp::esc(u) + "\",\"diagnostics\":[]}");
        }
        else if (method == "textDocument/completion" || method == "textDocument/hover")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP pos = params ? params->get("position") : lsp::JP();
            if (!td || !pos) { reply("null"); continue; }
            lsp::JP uri = td->get("uri");
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            int L = (int)(pos->get("line") ? pos->get("line")->n : 0);
            int C = (int)(pos->get("character") ? pos->get("character")->n : 0);
            std::string text = docs.count(u) ? docs[u] : std::string();
            if (method == "textDocument/completion")
                reply("{\"isIncomplete\":false,\"items\":" + lsp::completion(text, L, C) + "}");
            else
                reply(lsp::hover(text, L, C));
        }
        else if (!idraw.empty())
        {
            reply("null");   // 其它请求一律回 null，别让编辑器卡住
        }
    }
    return 0;
}

static int escMain(int argc, char **argv)
{
#ifdef _WIN32
    // 控制台统一 UTF-8，避免双击运行时中文变成乱码。
    // 只在「真正的控制台字符设备」上改：VS Code 集成终端走 ConPTY，子进程的 stdout 是管道，
    // 此时改控制台输出代码页会把整个终端会话的输出搞坏（之后连 where/g++ 都没输出）。
    if (GetFileType(GetStdHandle(-11)) == 2 /* FILE_TYPE_CHAR */)
    {
        if (GetConsoleOutputCP() != 65001) SetConsoleOutputCP(65001);
        if (GetConsoleCP() != 65001) SetConsoleCP(65001);
    }
#endif

    // argv 是 ANSI 代码页（中文路径在系统里是 GBK 字节），先统一转成 UTF-8，
// 之后内部一律 UTF-8，落盘/opendir 时再由 ioPath() 转回去
    std::vector<std::string> argStore;
    for (int i = 0; i < argc; i++) argStore.push_back(ansiToUtf8(argv[i]));
    std::vector<char *> argPtrs;
    for (auto &s : argStore) argPtrs.push_back((char *)s.c_str());
    if (!argPtrs.empty())
    {
        argc = (int)argPtrs.size();
        argv = argPtrs.data();
    }

    // 内置基类（Error）：任何模式先注册好，--check 和 REPL 里也能继承
    bootstrapBuiltinClasses();

#ifndef ESC_EMBED_SCRIPT

    // ---- 选项：可以放在脚本路径前后，顺序随意 ----
    std::vector<std::string> rest;
    bool doBuild = false;
    bool doBc = false;
    bool doPack = false;
    bool doCheck = false;
    bool doDiag = false;    // --diagnose：JSON 诊断（VS Code 扩展用）
bool doLsp = false;     // --lsp：以语言服务器方式跑（stdio JSON-RPC）
    bool doTrialRun = false;   // --run：配 --diagnose 用，真跑一遍把运行期错误也收进诊断
    bool doFmt = false;
    bool doLintMode = false;
    bool writeBack = false;
    bool fmtVerify = false;   // --fmt --verify：只判断有没有需要格式化的地方
    bool doTime = false;
    bool doProfile = false;
    bool doWatch = false;   // --watch：文件一改就重跑
    bool doDoc = false;     // --doc：把类的函数导成 markdown
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        if (a == "--help" || a == "-h" || a == "/?") { printUsage(); return 0; }
        if (a == "--version" || a == "-v") { printf("EasyScript %s\n", ESC_VERSION); return 0; }
        if (a == "--add")
        {
            if (i + 1 >= argc) { printf("用法： esc --add owner/repo[@tag]\n"); return 2; }
            return pkgInstall(argv[++i]);
        }
        if (a.rfind("--add=", 0) == 0) return pkgInstall(a.substr(6));
        if (a == "--pkg")
        {
            if (i + 1 >= argc) { printf("用法： esc --pkg list | search <kw> | outdated | upgrade [名字] | update | remove <包名>[@版本]\n"); return 2; }
            std::string pkgAct = argv[++i];
            std::string pkgArg;
            if (i + 1 < argc && argv[i + 1][0] != '-') pkgArg = argv[++i];
            return pkgCommand(pkgAct, pkgArg);
        }
        if (a == "--build") { doBuild = true; continue; }
        if (a == "--bc") { doBc = true; continue; }
        if (a == "--pack") { doPack = true; continue; }
        if (a == "--check") { doCheck = true; continue; }
        if (a == "--lsp")   // 语言服务器：stdio 上跑 JSON-RPC，给任意编辑器用
        {
            doLsp = true;
            continue;
        }
        if (a == "--diagnose")   // 只解析不执行，把问题以 JSON 打给扩展
        {
            doDiag = true;
            doCheck = true;
            g_diagJson = true;
            g_stopOnError = false;
            continue;
        }
        if (a == "--fmt") { doFmt = true; continue; }
        if (a == "--run") { doTrialRun = true; continue; }   // 配 --diagnose：试跑一遍找运行期错误（无副作用）
        if (a == "--verify") { fmtVerify = true; continue; }   // 配 --fmt：只报告是否需要格式化，不动文件
        if (a == "--lint") { doLintMode = true; continue; }
        if (a == "--write") { writeBack = true; continue; }
        if (a == "--trace") { g_trace = true; continue; }
        if (a == "--debug") { g_debugMode = true; continue; }
        if (a == "--break" && i + 1 < argc)   // --break 5 / --break 12,20
        {
            std::string spec = argv[++i];
            std::string cur;
            for (size_t k = 0; k <= spec.size(); k++)
            {
                if (k == spec.size() || spec[k] == ',')
                {
                    int n = atoi(cur.c_str());
                    if (n > 0) g_breakpoints.insert(n);
                    cur.clear();
                }
                else cur.push_back(spec[k]);
            }
            continue;
        }
        if (a == "--errorlang")
        {
            std::string v = (i + 1 < argc) ? argv[++i] : "";
            std::string u;
            for (size_t k = 0; k < v.size(); k++) u += (char)tolower((unsigned char)v[k]);
            if (u == "zh-cn" || u == "zh" || u == "cn" || u == "chinese") g_errorLang = 1;
            else if (u == "en-us" || u == "en" || u == "english" || u.empty()) g_errorLang = 0;
            else { printf("--errorlang 只认 ZH-CN / EN-US，收到：%s\n", v.c_str()); return 2; }
            continue;
        }
        if (a.rfind("--errorlang=", 0) == 0)
        {
            std::string v = a.substr(12), u;
            for (size_t k = 0; k < v.size(); k++) u += (char)tolower((unsigned char)v[k]);
            if (u == "zh-cn" || u == "zh" || u == "cn" || u == "chinese") g_errorLang = 1;
            else if (u == "en-us" || u == "en" || u == "english") g_errorLang = 0;
            else { printf("--errorlang 只认 ZH-CN / EN-US，收到：%s\n", v.c_str()); return 2; }
            continue;
        }
        if (a == "--time") { doTime = true; continue; }
        if (a == "--watch") { doWatch = true; continue; }   // 配脚本路径：esc --watch x.esc
        if (a == "--doc") { doDoc = true; continue; }       // 配脚本路径：esc --doc x.esc
                if (a == "--profile" || a == "--prof") { doProfile = true; g_profMode = true; continue; }
        if (a == "--continue-on-error") { g_stopOnError = false; continue; }
        if (a == "--stop-on-error") { g_stopOnError = true; continue; }
        rest.push_back(a);
    }

    if (doLsp) return lspRun(argc, argv);

    // --pack 出来的 exe：脚本在自己的尾部，rest 里全是脚本参数
    bool packedSelf = false;
    if (g_bcMainUnit < 0)
    {
        std::string selfBlob;
        if (selfPackedBlob(selfBlob) && bcDeserialize(selfBlob))
        {
            g_bcMainUnit = 0;
            packedSelf = true;
        }
    }

    if (rest.empty() && !packedSelf)
    {
        if (doWatch || doDoc)
        {
            printf("用法： esc --watch <脚本.esc>  |  esc --doc <脚本.esc>\n");
            return 2;
        }
        printf("EasyScript %s  ·  交互模式（:help 看命令，exit 退出）\n", ESC_VERSION);
        // 交互模式：作用域和函数表都留着；未闭合的 { ( [ 和行尾 ':' 会自动续行
        std::string pending;
        std::string carry;
        int quitCode = -1;

        auto execPending = [&]()
        {
            if (pending.empty()) return;
            try
            {
                replExec(pending);
            }
            catch (const EvalError &e)
            {
                printf("%s\n", e.msg.c_str());
            }
            catch (const EscFatal &)
            {
                // 错误信息上面已经打印了：交互模式不要一错就退出
                g_errorCount = 0;
            }
            catch (const ExitSignal &x)
            {
                quitCode = x.code;
            }
            g_flow = FLOW_NORMAL;
            g_breakLabel.clear();
            g_loopDepth = 0;
            g_switchDepth = 0;
            g_funcDepth = 0;
            g_exec = true;
            pending.clear();
        };

        while (true)
        {
            std::string line;
            if (!carry.empty())
            {
                line = carry;
                carry.clear();
            }
            else
            {
                printf(pending.empty() ? "\nesc> " : "  ...> ");
                fflush(stdout);
                if (!std::getline(std::cin, line)) break;
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                    line.pop_back();                       // 去掉 CRLF 的尾巴
            }

            std::string t = line;                          // 去掉行首空白后的版本
            while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
            // : 开头是元命令，不进解释器（只在没在多行输入中间时生效）
            if (pending.empty() && !t.empty() && t[0] == ':')
            {
                std::string cmd = t.substr(1), arg;
                size_t sp = cmd.find_first_of(" \t");
                if (sp != std::string::npos) { arg = cmd.substr(sp + 1); cmd = cmd.substr(0, sp); }
                while (!arg.empty() && (arg.front() == ' ' || arg.front() == '\t')) arg.erase(arg.begin());
                if (cmd == "help" || cmd == "h" || cmd == "?") { replMetaHelp(); continue; }
                if (cmd == "quit" || cmd == "q" || cmd == "exit") break;
                if (cmd == "clear" || cmd == "cls")
                {
                    printf("\x1b[2J\x1b[H");
                    fflush(stdout);
                    continue;
                }
                if (cmd == "version" || cmd == "v") { printf("EasyScript %s\n", ESC_VERSION); continue; }
                if (cmd == "funcs" || cmd == "f") { replListFuncs(); continue; }
                if (cmd == "load" || cmd == "run")
                {
                    if (arg.empty()) { printf(":load 后面要跟文件路径\n"); continue; }
                    std::ifstream fin(ioPath(arg).c_str(), std::ios::binary);
                    if (!fin) { printf("读不到文件：%s\n", arg.c_str()); continue; }
                    std::string all((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
                    fin.close();
                    try { replExec(all); }
                    catch (const EvalError &e) { printf("%s\n", e.msg.c_str()); }
                    catch (const EscFatal &) { g_errorCount = 0; }
                    g_flow = FLOW_NORMAL;
                    g_exec = true;
                    continue;
                }
                printf("不认识的命令 :%s（:help 看全部）\n", cmd.c_str());
                continue;
            }

            if (t == "exit" || t == "quit")
            {
                if (pending.empty()) break;
            }
            if (pending.empty() && t.empty()) continue;

            if (!pending.empty())
            {
                bool indented = !line.empty() && (line[0] == ' ' || line[0] == '\t');
                if (indented) { pending += line + "\n"; continue; }   // 缩进块继续吃
                if (!t.empty() && needMoreInput(pending))             // 花括号还没闭合，继续吃
                {
                    pending += line + "\n";
                    continue;
                }
                if (!t.empty()) carry = line;                         // 这一行属于下一条
                execPending();                                        // 空行 / 非缩进行 → 收块
                if (quitCode >= 0) return quitCode;
                continue;
            }

            pending = line + "\n";
            if (needMoreInput(pending)) continue;         // 等后续行
            execPending();
            if (quitCode >= 0) return quitCode;
        }
        return 0;
    }

    // esc --build x.esc [out.exe]  ->  生成独立 exe
    if (doBuild)
    {
        std::vector<char *> bv;
        bv.push_back(argv[0]);
        bv.push_back((char *)"--build");
        for (auto &s : rest) bv.push_back((char *)s.c_str());
        int rc = buildExe((int)bv.size(), bv.data());
#ifdef _WIN32
        if (isOwnConsole())
        {
            printf("\n[打包结束] 按回车键退出...");
            std::cin.clear();
            std::cin.get();
        }
#endif
        return rc;
    }

    // esc --bc x.esc [out.escb]  ->  只编字节码
    if (doBc)
    {
        std::vector<char *> bv;
        bv.push_back(argv[0]);
        bv.push_back((char *)"--bc");
        for (auto &s : rest) bv.push_back((char *)s.c_str());
        return bcCommand((int)bv.size(), bv.data());
    }

    // esc --pack x.esc [out.exe]  ->  复制解释器自己 + 尾部追加字节码
    if (doPack)
    {
        std::vector<char *> bv;
        bv.push_back(argv[0]);
        bv.push_back((char *)"--pack");
        for (auto &s : rest) bv.push_back((char *)s.c_str());
        int rc = packExe((int)bv.size(), bv.data());
#ifdef _WIN32
        if (isOwnConsole())
        {
            printf("\n[打包结束] 按回车键退出...");
            std::cin.clear();
            std::cin.get();
        }
#endif
        return rc;
    }

    // 主脚本从哪来：① packed exe 的尾部字节码 ② .escb 文件 ③ .esc 源码
    std::string scriptArg;
    std::string src;
    size_t argStart = 1;   // args 从 rest 的第几个开始（打包 exe 没有脚本名，从 0 起）
    if (packedSelf)
    {
        scriptArg = g_bcUnits[0].path;
        src = g_bcUnits[0].src;
        argStart = 0;
    }
    else
    {
        scriptArg = rest[0];
        bool isBc = scriptArg.size() > 5 && scriptArg.compare(scriptArg.size() - 5, 5, ".escb") == 0;
        if (isBc)
        {
            std::string blob;
            if (!readBinaryAll(scriptArg, blob) || !bcDeserialize(blob))
            {
                printf(trMsg("error: broken bytecode %s\n", "error: 字节码文件坏了 %s\n"), scriptArg.c_str());
                return 1;
            }
            g_bcMainUnit = 0;
            src = g_bcUnits[0].src;
        }
        else if (!loadSourceFile(scriptArg, src))
        {
            printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), scriptArg.c_str());
            return 1;
        }
    }

    if (doLintMode) return doLint(scriptArg);
    if (doDoc) return docCommand(scriptArg);           // 只扫源码，不执行
    if (doWatch) return watchRun(argv[0], scriptArg);  // 循环重跑，每次都是干净的新进程
    if (doFmt)
    {
        std::vector<std::string> src = readLinesOf(scriptArg);
        std::string out = fmtLines(src);
        if (fmtVerify)
        {
            std::string raw;
            if (!loadSourceFile(scriptArg, raw)) { printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), scriptArg.c_str()); return 1; }
            std::string norm = raw;
            if (norm.size() >= 3 && (unsigned char)norm[0] == 0xEF && (unsigned char)norm[1] == 0xBB && (unsigned char)norm[2] == 0xBF)
                norm = norm.substr(3);                     // BOM 不算差异以外的内容，照样算「要格式化」
            if (norm == out)
            {
                printf("fmt: %s 已经是格式化后的样子\n", scriptArg.c_str());
                return 0;
            }
            printf("fmt: %s 需要格式化（esc --fmt %s --write）\n", scriptArg.c_str(), scriptArg.c_str());
            return 1;
        }
        if (writeBack)
        {
            if (!saveTextFile(scriptArg, out, false)) { printf(trMsg("error: cannot write %s\n", "error: 写不了 %s\n"), scriptArg.c_str()); return 1; }
            printf("fmt: 已重写 %s\n", scriptArg.c_str());
        }
        else
        {
            printf("%s", out.c_str());
        }
        return 0;
    }
    if (g_debugMode)
    {
        // 调试时要把「当前行」原样显示出来，先把源码按行存好（1-based）
        g_dbgSrcLines.clear();
        std::string cur;
        for (char ch : src)
        {
            if (ch == '\n') { g_dbgSrcLines.push_back(cur); cur.clear(); }
            else if (ch != '\r') cur.push_back(ch);
        }
        if (!cur.empty()) g_dbgSrcLines.push_back(cur);
        printf("[debug] %s  ·  断点 %d 个  ·  h 看命令，n 下一步，c 继续，q 退出\n",
               scriptArg.c_str(), (int)g_breakpoints.size());
    }
    g_scriptDir = packedSelf ? dirOfPath(argv[0]) : dirOfPath(scriptArg);   // import 相对路径按脚本所在目录找
    g_diagFile = scriptArg;   // --diagnose 的 file 字段

    // 命令行参数：esc x.esc a b c  ->  args = {"a","b","c"}、argc = 3
    ArrayT argvList;
    for (size_t i = argStart; i < rest.size(); i++) argvList.push_back(Variant(rest[i]));
    scope.push_back(makeVar("args", Variant(argvList)));
    scope.push_back(makeVar("argc", Variant((long long)argvList.size())));
    if (doCheck) { g_exec = false; g_checkMode = true; }   // --check：只解析、预扫，不执行任何语句
    if (doDiag && doTrialRun)
    {
        // --diagnose --run：真跑一遍，但 print/input/sleep/exit 吞掉、写盘开窗假成功，
        // 语句预算 + 3 秒上限兜住死循环，跑出来的运行期错误会照常进 g_diags
        g_exec = true;
        g_checkMode = false;
        g_trial = true;
        g_trialBudget = 20000000LL;
        g_trialDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        g_trialInputs = 0;
    }

#else
    // 打包后的 exe：脚本来自编译期嵌入的字符串，参数从 argv[1] 起
    std::string src = g_embedSrc;
    g_scriptDir = dirOfPath(argv[0]);

    ArrayT argvList;
    for (int i = 1; i < argc; i++) argvList.push_back(Variant(std::string(argv[i])));
    scope.push_back(makeVar("args", Variant(argvList)));
    scope.push_back(makeVar("argc", Variant((long long)argvList.size())));
#endif
    Lexer lex(src);
    if (g_bcMainUnit >= 0)
    {
        // 有字节码：跳过词法分析，Parser 直接吃 token 数组
        bcBindSrcId(g_bcMainUnit, lex.mySrcId);
        lex.replayMode = true;
        lex.replaySrc = &g_bcUnits[g_bcMainUnit].toks;
        lex.replayIdx = 0;
    }
    Parser p(lex);
    auto tStart = std::chrono::steady_clock::now();
    try
    {
        p.parseProgram();
    }
    catch (const EvalError &e)
    {
        printf("%s\n", e.msg.c_str());
        if (!e.stack.empty()) printf("%s", e.stack.c_str());
        g_errorCount++;
    }
    catch (const TrialStop &)
    {
        // 试跑刹车（死循环 / 超三秒）：不报错，已经收集到的诊断照常吐出去
    }
    catch (const EscFatal &f)
    {
        return f.code;
    }
    catch (const ExitSignal &x)
    {
        return x.code;   // exit(n) 的返回码
    }

#ifndef ESC_EMBED_SCRIPT
    if (doDiag)
    {
        // --diagnose：只吐一行 JSON，扩展拿去显示 Problems
        std::string out = "{\"file\":\"" + jsonEsc(scriptArg) + "\",\"diags\":[";
        for (size_t k = 0; k < g_diags.size(); k++)
        {
            const DiagItem &d = g_diags[k];
            if (k) out += ",";
            out += "{\"line\":" + std::to_string(d.line) + ",\"col\":" + std::to_string(d.col) +
                   ",\"msg\":\"" + jsonEsc(d.msg) + "\"}";
        }
        out += "]}";
        printf("%s\n", out.c_str());
    }
    if (doCheck && !doDiag)
    {
        if (g_errorCount == 0) printf(trMsg("syntax OK: %s\n", "语法通过: %s\n"), scriptArg.c_str());
        else printf(trMsg("syntax FAIL: %s (%d issue(s))\n", "语法错误: %s（%d 处）\n"), scriptArg.c_str(), g_errorCount);
    }
    if (doTime)
    {
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
        printf("[time] %.2f ms\n", ms);
    }
    if (doProfile)
    {
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
        printProfile(ms);
    }
    if (g_errorCount > 0 && !doCheck)
        printf(trMsg("[%d error(s)]\n", "[共 %d 处错误]\n"), g_errorCount);   // 收集模式的汇总行（不含 "error:" 字样）
    if (g_errDupHidden > 0)
        printf(trMsg("[same error repeated %d more time(s), collapsed]\n",
                     "[同一处错误又重复了 %d 次，已合并]\n"), g_errDupHidden);
    if (g_errOverflow > 0)
        printf(trMsg("[%d more issue(s) not shown]\n",
                     "[还有 %d 处错误未显示]\n"), g_errOverflow);
#endif

#ifdef _WIN32
    if (isOwnConsole())
    {
        printf("\n[运行结束] 按回车键退出...");
        std::cin.clear();
        std::cin.get();
    }
#endif
    return g_errorCount ? 1 : 0;   // 出过错 → 非 0 退出码，脚本串联/CI 能判出来
}

// 递归和深层表达式都在啃原生栈，默认 1MB 太浅（400 层左右就爆），
// 所以真正的执行放到一个开了大栈的线程里跑（Windows 用 CreateThread，POSIX 用 pthread）
struct EscRunCtx
{
    int argc;
    char **argv;
    int rc;
};

#ifdef _WIN32
static unsigned long __stdcall escRunThread(void *p)
#else
static void *escRunThread(void *p)
#endif
{
    EscRunCtx *c = (EscRunCtx *)p;
    try
    {
        c->rc = escMain(c->argc, c->argv);
    }
    catch (...)
    {
        c->rc = 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    EscRunCtx ctx{argc, argv, 0};
    void *h = CreateThread(nullptr, 256ull * 1024ull * 1024ull, escRunThread, &ctx, 0, nullptr);
    if (h)
    {
        WaitForSingleObject(h, 0xFFFFFFFFu);
        CloseHandle(h);
        return ctx.rc;
    }
#else
    EscRunCtx ctx{argc, argv, 0};
    // 线程栈要够大：解析器是深递归（无 AST），默认栈跑稍复杂的脚本就爆
    // 但各系统允许的上限不同，macOS 上 256MB 会 setstacksize 失败 → 退回默认 512KB → 解析直接崩
    static const size_t kStackSizes[] = {
#ifdef __APPLE__
        (size_t)64 * 1024 * 1024, (size_t)32 * 1024 * 1024, (size_t)16 * 1024 * 1024
#else
        (size_t)256 * 1024 * 1024, (size_t)64 * 1024 * 1024, (size_t)32 * 1024 * 1024
#endif
    };
    pthread_t th;
    bool started = false;
    for (size_t si = 0; si < sizeof(kStackSizes) / sizeof(kStackSizes[0]) && !started; ++si)
    {
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) != 0) break;
        if (pthread_attr_setstacksize(&attr, kStackSizes[si]) == 0)
            started = (pthread_create(&th, &attr, escRunThread, &ctx) == 0);
        pthread_attr_destroy(&attr);
    }
    if (started)
    {
        pthread_join(th, nullptr);
        return ctx.rc;
    }
#endif
    return escMain(argc, argv);
}



