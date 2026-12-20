// ===================== 语言服务器（esc --lsp） =====================
// 极简 JSON-RPC over stdio：initialize / 文档同步 / completion / hover，
// 诊断直接起一个自己的 --diagnose 子进程来做，保证和命令行报的错一模一样。
// 一个进程只服务一个编辑器窗口，吃不掉 UI 线程，也不需要额外依赖。

// -Fast 构建（-O1，只给迭代验证用）在版本号后面带个标记，release.ps1 会拒收这种产物
#ifdef ESC_FAST_BUILD
static const std::string ESC_VERSTR_S = std::string(ESC_VERSION) + " (dev-fast)";
#else
static const std::string ESC_VERSTR_S = ESC_VERSION;
#endif
#define ESC_VERSTR ESC_VERSTR_S.c_str()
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
    std::string extra;        // import 用的原始路径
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

// import 路径 → 自动命名空间名：取最后一段，去掉 .esc 和 @版本；不是合法标识符就返回空
static std::string nsOfImportPath(const std::string &pathIn)
{
    std::string path = pathIn;
    for (size_t i = 0; i < path.size(); i++)
        if (path[i] == '\\') path[i] = '/';
    if (path.compare(0, 4, "pkg:") == 0) path = path.substr(4);
    size_t at = path.rfind('@');
    if (at != std::string::npos && at > path.rfind('/')) path = path.substr(0, at);
    size_t s = path.find_last_of('/');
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
            // import "lib/str.esc" [as s] / import lib/str.esc / import "pkg:xx" [as p]
            size_t q = p;
            skipSp(line, q);
            std::string path;
            if (q < line.size() && (line[q] == '"' || line[q] == '\''))
            {
                char Q = line[q++];
                size_t e = q;
                while (e < line.size() && line[e] != Q) e++;
                path = line.substr(q, e - q);
                q = (e < line.size()) ? e + 1 : e;
            }
            else
            {
                size_t st = q;
                while (q < line.size() && !isspace((unsigned char)line[q])) q++;
                path = line.substr(st, q - st);
            }
            skipSp(line, q);
            std::string alias;
            if (line.compare(q, 2, "as") == 0 && (q + 2 >= line.size() || !isIdChar(line[q + 2])))
            {
                q += 2;
                skipSp(line, q);
                alias = takeId(line, q);
            }
            Sym s;
            s.name = alias.empty() ? nsOfImportPath(path) : alias;
            s.kind = "import";
            s.detail = "import " + path + (alias.empty() ? "" : " as " + alias);
            s.extra = path;
            s.line = (int)ln;
            d.imports.push_back(s);
        }
        else
        {
            // 变量：类型 名字（w1 是类型，t2 是名字）；typed 泛型 array<int> x 另算
            std::string t2 = takeId(line, p);
            if (t2.empty()) continue;
            std::string name = t2;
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
                name = takeId(line, p);
                if (name.empty()) continue;
            }
            bool known = isTypeWord(w1);
            for (auto &ty : d.types) if (ty.name == w1) { known = true; break; }
            if (known)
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
        "try", "catch", "finally", "throw", "defer", "label", "goto",
        "let", "var", "any", "int", "float", "bool", "str", "string", "chr", "array", "dict", "ptr", "void",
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
        "isPrime", "nextPrime", "stackTrace", "str", "substr", "timeParts", "trim", "type", "typeof", "tuple", "httpsRequest",
        "upper", "writeFile", "zip", "sum", "clamp", "download", "fetch",
        "spawn", "execOut", "system", "execCode", "interp", "readBin", "writeBin",
        "tcpConnect", "tcpListen", "tcpAccept", "tcpSend", "tcpRecv", "tcpClose", "tcpTimeout", "lockFile", "unlockFile", "sqliteOpen", "sqliteClose", "sqliteExec", "sqliteQuery", "sqliteErr", "sqliteChanges",
        "thread", "threadWait", "threadRunning",
        "worker", "workerReady", "workerWait", "workerResult", "workerCancel",
        "lock", "lockAcquire", "lockRelease", "atomic", "atomicAdd", "atomicGet", "atomicSet",
        "channel", "chanSend", "chanRecv", "chanTryRecv", "chanClose", "chanLen"};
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
// ---- import 库的成员补全：定位库文件、读它的顶层导出 ----

// file:///e:/code/x.esc → e:/code（%XX 解码，盘符前的斜杠去掉）
static std::string uriDir(const std::string &uri)
{
    std::string p = uri;
    if (p.compare(0, 7, "file://") == 0) p = p.substr(7);
    std::string out;
    for (size_t i = 0; i < p.size(); i++)
    {
        if (p[i] == '%' && i + 2 < p.size())
        {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int a = hex(p[i + 1]), b = hex(p[i + 2]);
            if (a >= 0 && b >= 0) { out += (char)(a * 16 + b); i += 2; continue; }
        }
        out += p[i];
    }
    if (out.size() >= 3 && out[0] == '/' && isalpha((unsigned char)out[1]) && out[2] == ':')
        out = out.substr(1);
    size_t s = out.find_last_of("/\\");
    if (s == std::string::npos) return "";
    return out.substr(0, s);
}

// 按 import 的搜索顺序找库文件：文档目录及往上 4 级 → 当前目录 → 运行时那套规则
static bool lspLoadLib(const std::string &pathIn, const std::string &docDir, std::string &srcOut)
{
    std::string path = pathIn;
    for (size_t i = 0; i < path.size(); i++)
        if (path[i] == '\\') path[i] = '/';
    bool hasExt = path.size() > 4 && path.compare(path.size() - 4, 4, ".esc") == 0;
    std::vector<std::string> cands;
    auto addCand = [&cands](const std::string &c) {
        if (c.empty()) return;
        for (size_t i = 0; i < cands.size(); i++)
            if (cands[i] == c) return;
        cands.push_back(c);
    };
    std::string d = docDir;
    for (int lv = 0; lv < 5 && !d.empty(); lv++)
    {
        addCand(d + "/" + path);
        if (!hasExt) addCand(d + "/" + path + ".esc");
        addCand(d + "/lib/" + path);
        if (!hasExt) addCand(d + "/lib/" + path + ".esc");
        size_t s = d.find_last_of("/\\");
        if (s == std::string::npos) break;
        d = d.substr(0, s);
    }
    addCand(path);
    if (!hasExt) addCand(path + ".esc");
    for (size_t i = 0; i < cands.size(); i++)
        if (loadSourceFile(cands[i], srcOut)) return true;
    std::string real;
    return resolveImportPath(pathIn, srcOut, real);   // pkg: / ESC_LIB / ~/.esc 交给运行时那套
}

// 库里被 export 的名字；没有 export 语句就留空表示「不过滤」
static void collectExports(const std::string &src, std::set<std::string> &out)
{
    std::string cur;
    for (size_t i = 0; i <= src.size(); i++)
    {
        char c = (i < src.size()) ? src[i] : '\n';
        if (c != '\n' && c != '\r') { cur += c; continue; }
        std::string line = cur;
        cur.clear();
        size_t h = line.find('#');
        if (h != std::string::npos) line = line.substr(0, h);
        size_t p = 0;
        skipSp(line, p);
        if (p >= line.size()) continue;
        std::string w = takeId(line, p);
        if (w != "export") continue;
        skipSp(line, p);
        if (p < line.size() && line[p] == '{')
        {
            p++;
            while (p < line.size())
            {
                skipSp(line, p);
                if (p < line.size() && line[p] == ',') { p++; continue; }
                if (p < line.size() && line[p] == '}') break;
                std::string id = takeId(line, p);
                if (id.empty()) { p++; continue; }
                out.insert(id);
            }
            continue;
        }
        for (;;)
        {
            std::string id = takeId(line, p);
            if (id.empty()) break;
            skipSp(line, p);
            out.insert(id);
        }
    }
}

// 库里的顶层函数 / 类型 / 变量，作为 库名. 之后的补全项
static void importMembers(const std::string &libSrc, std::vector<Sym> &out)
{
    DocInfo li = scan(libSrc);
    std::set<std::string> exps;
    collectExports(libSrc, exps);
    bool filtered = !exps.empty();
    auto keep = [&](const std::string &n) {
        if (n.empty()) return false;
        if (filtered) return exps.count(n) > 0;
        return n[0] != '_';         // 没有 export 就列出公开名，内部 _foo 不显示
    };
    for (auto &f : li.funcs) if (keep(f.name)) out.push_back(f);
    for (auto &t : li.types) if (keep(t.name)) out.push_back(t);
    for (auto &v : li.vars) if (keep(v.name)) out.push_back(v);
}

static std::string item(const std::string &label, int kind, const std::string &detail)
{
    std::string o = "{\"label\":\"" + esc(label) + "\",\"kind\":" + std::to_string(kind) +
                    ",\"insertText\":\"" + esc(label) + "\"";
    if (!detail.empty()) o += ",\"detail\":\"" + esc(detail) + "\"";
    o += "}";
    return o;
}

static std::string completion(const std::string &text, int line, int ch, const std::string &uri = "")
{
    DocInfo d = scan(text);
    std::string pre = linePrefix(text, line, ch);
    std::string docDir = uri.empty() ? std::string() : uriDir(uri);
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
            // 同名变量优先（库名和变量撞名时按变量走）
            std::string vtyp;
            bool isVar = false;
            for (auto &v : d.vars)
                if (v.name == recv)
                {
                    size_t sp = v.detail.find(' ');
                    vtyp = v.detail.substr(0, sp);
                    isVar = true;
                    break;
                }
            // 库名. → 那个库里导出的函数 / 类 / 常量
            bool libHit = false;
            if (!isVar)
                for (auto &im : d.imports)
                {
                    if (im.name != recv || im.extra.empty()) continue;
                    std::string libSrc;
                    if (!lspLoadLib(im.extra, docDir, libSrc)) break;
                    std::vector<Sym> mem;
                    importMembers(libSrc, mem);
                    for (auto &m : mem)
                    {
                        int k = (m.kind == "func") ? 2 : (m.kind == "var" ? 5 : 7);
                        items.push_back(item(m.name, k, m.detail));
                    }
                    libHit = true;
                    break;
                }
            if (!libHit)
            {
                // 接收者的类型：变量表里查，查不到就当未知
                std::string typ = vtyp;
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

// 光标处的标识符（返回列区间 [pb, pe)，0 基）
static std::string wordAt(const std::string &text, int line, int ch, size_t &pb, size_t &pe)
{
    std::string full = lineText(text, line);
    size_t p = (size_t)(ch < 0 ? 0 : ch);
    if (p > full.size()) p = full.size();
    size_t e = p;
    while (p > 0 && isIdChar(full[p - 1])) p--;
    while (e < full.size() && isIdChar(full[e])) e++;
    pb = p;
    pe = e;
    return full.substr(p, e - p);
}

static std::string locJson(const std::string &uri, int line, int c0, int c1)
{
    return "{\"uri\":\"" + esc(uri) + "\",\"range\":{\"start\":{\"line\":" + std::to_string(line) +
           ",\"character\":" + std::to_string(c0) + "},\"end\":{\"line\":" + std::to_string(line) +
           ",\"character\":" + std::to_string(c1) + "}}}";
}

// 文档符号（平铺给 outline 用）
static std::string documentSymbols(const std::string &text)
{
    DocInfo d = scan(text);
    std::string arr;
    auto add = [&](const Sym &s, int kind) {
        std::string full = lineText(text, s.line);
        size_t k = full.find(s.name);
        int col = (k == std::string::npos) ? 0 : (int)k;
        int end = col + (int)s.name.size();
        if (!arr.empty()) arr += ",";
        arr += "{\"name\":\"" + esc(s.name) + "\",\"detail\":\"" + esc(s.detail) + "\",\"kind\":" + std::to_string(kind) +
               ",\"range\":{\"start\":{\"line\":" + std::to_string(s.line) + ",\"character\":0},\"end\":{\"line\":" +
               std::to_string(s.line) + ",\"character\":" + std::to_string((int)full.size()) + "}}" +
               ",\"selectionRange\":{\"start\":{\"line\":" + std::to_string(s.line) + ",\"character\":" + std::to_string(col) +
               "},\"end\":{\"line\":" + std::to_string(s.line) + ",\"character\":" + std::to_string(end) + "}}}";
    };
    for (auto &s : d.funcs) add(s, 12);                 // Function
    for (auto &s : d.types) add(s, s.kind == "struct" ? 23 : 5);  // Struct / Class
    for (auto &s : d.vars) add(s, 13);                  // Variable
    for (auto &s : d.imports) add(s, 2);                // Module
    for (auto &kv : d.members)
        for (auto &s : kv.second) add(s, 12);
    return "[" + arr + "]";
}

// ---------- 轻量词法：折叠 / 语义高亮 / 类型提示共用 ----------
// 只做够用的事：认出注释、字符串、数字、标识符、单字符算符，跳过空白。
enum { LT_KW = 0, LT_COMMENT = 1, LT_STR = 2, LT_NUM = 3, LT_ID = 4, LT_OP = 5 };
struct LTok
{
    int line, col, len, kind;
    char ch;   // 只对 LT_OP 有意义
};

static bool lspIsKeyword(const std::string &w)
{
    for (auto &k : keywordList())
        if (k == w) return true;
    return false;
}

static std::vector<std::string> splitLines(const std::string &text)
{
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= text.size())
    {
        size_t e = text.find('\n', p);
        std::string l = (e == std::string::npos) ? text.substr(p) : text.substr(p, e - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return out;
}

static std::vector<LTok> lexLite(const std::string &text)
{
    std::vector<LTok> out;
    int line = 0, col = 0;
    size_t i = 0, n = text.size();
    auto push = [&](int kind, int ln, int c, int len, char ch) {
        LTok t;
        t.line = ln;
        t.col = c;
        t.len = len;
        t.kind = kind;
        t.ch = ch;
        out.push_back(t);
    };
    while (i < n)
    {
        char c = text[i];
        if (c == '\n') { line++; col = 0; i++; continue; }
        if (c == '\r') { i++; continue; }
        if (c == ' ' || c == '\t') { i++; col++; continue; }
        if (c == '#')
        {
            size_t e = text.find('\n', i);
            if (e == std::string::npos) e = n;
            push(LT_COMMENT, line, col, (int)(e - i), 0);
            col += (int)(e - i);
            i = e;
            continue;
        }
        if (c == '/' && i + 1 < n && text[i + 1] == '*')
        {
            size_t e = text.find("*/", i + 2);
            size_t end = (e == std::string::npos) ? n : e + 2;
            int sl = line, sc = col;
            for (size_t k = i; k < end; k++)
            {
                if (text[k] == '\n') { line++; col = 0; }
                else col++;
            }
            push(LT_COMMENT, sl, sc, (int)(end - i), 0);
            i = end;
            continue;
        }
        if (c == '"' || c == '\'')
        {
            char q = c;
            size_t k = i + 1;
            while (k < n && text[k] != q)
            {
                if (text[k] == '\\') k++;
                k++;
            }
            if (k < n) k++;
            int sl = line, sc = col;
            for (size_t m = i; m < k; m++)
            {
                if (text[m] == '\n') { line++; col = 0; }
                else col++;
            }
            push(LT_STR, sl, sc, (int)(k - i), 0);
            i = k;
            continue;
        }
        if (isdigit((unsigned char)c))
        {
            size_t k = i;
            while (k < n && (isalnum((unsigned char)text[k]) || text[k] == '.' || text[k] == '_')) k++;
            push(LT_NUM, line, col, (int)(k - i), 0);
            col += (int)(k - i);
            i = k;
            continue;
        }
        if (isIdChar(c))
        {
            size_t k = i;
            while (k < n && isIdChar(text[k])) k++;
            std::string w = text.substr(i, k - i);
            push(lspIsKeyword(w) ? LT_KW : LT_ID, line, col, (int)w.size(), 0);
            col += (int)w.size();
            i = k;
            continue;
        }
        push(LT_OP, line, col, 1, c);
        col++;
        i++;
    }
    return out;
}

// ---------- 折叠范围 ----------
static std::string foldingRanges(const std::string &text)
{
    std::vector<LTok> ts = lexLite(text);
    std::vector<std::string> lines = splitLines(text);
    std::string arr;
    auto add = [&](int s, int e, const char *kind) {
        if (e <= s) return;
        if (!arr.empty()) arr += ",";
        arr += "{\"startLine\":" + std::to_string(s) + ",\"endLine\":" + std::to_string(e) +
               ",\"kind\":\"" + kind + "\"}";
    };
    std::vector<int> stk;
    for (auto &t : ts)
    {
        if (t.kind != LT_OP) continue;
        if (t.ch == '{') stk.push_back(t.line);
        else if (t.ch == '}')
        {
            if (!stk.empty()) { add(stk.back(), t.line, "region"); stk.pop_back(); }
        }
    }
    auto trimLead = [](const std::string &s) {
        size_t p = 0;
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) p++;
        return s.substr(p);
    };
    int n = (int)lines.size();
    for (int i = 0; i < n; i++)
    {
        std::string t = trimLead(lines[i]);
        if (!t.empty() && t[0] == '#')
        {
            int j = i;
            while (j + 1 < n)
            {
                std::string t2 = trimLead(lines[j + 1]);
                if (t2.empty() || t2[0] != '#') break;
                j++;
            }
            add(i, j, "comment");
            i = j;
        }
        else if (t.rfind("import ", 0) == 0)
        {
            int j = i;
            while (j + 1 < n && trimLead(lines[j + 1]).rfind("import ", 0) == 0) j++;
            add(i, j, "imports");
            i = j;
        }
    }
    return "[" + arr + "]";
}

// ---------- 语义高亮 ----------
// 图例（legend）顺序必须和 lspSemanticTokenTypes 对齐
static std::string semanticTokens(const std::string &text)
{
    std::vector<LTok> ts = lexLite(text);
    std::string data;
    int prevLine = 0, prevCol = 0;
    int count = 0;
    for (size_t i = 0; i < ts.size(); i++)
    {
        const LTok &t = ts[i];
        int type = -1;
        if (t.kind == LT_KW) type = 0;
        else if (t.kind == LT_COMMENT) type = 1;
        else if (t.kind == LT_STR) type = 2;
        else if (t.kind == LT_NUM) type = 3;
        else if (t.kind == LT_ID)
        {
            // 后面紧跟 ( 的当函数名，首字母大写的当类型名，其余当变量
            bool nextIsParen = false;
            if (i + 1 < ts.size() && ts[i + 1].kind == LT_OP && ts[i + 1].ch == '(') nextIsParen = true;
            std::string w = lineText(text, t.line).substr(t.col, (size_t)t.len);
            if (nextIsParen) type = 4;
            else if (!w.empty() && isupper((unsigned char)w[0])) type = 5;
            else type = 6;
        }
        if (type < 0) continue;
        if (count) data += ",";
        data += std::to_string(t.line - prevLine) + "," + std::to_string(t.col - prevCol) + "," +
                std::to_string(t.len) + "," + std::to_string(type) + ",0";
        prevLine = t.line;
        prevCol = t.col;
        count++;
    }
    return "{\"data\":[" + data + "]}";
}

// ---------- 类型提示（inlayHint）----------
// 只做「var x = 表达式」这一种：把推断出来的类型贴在变量名后面，和 Rust/TS 的体验一致。
static std::string inlayHints(const std::string &text, int startLine, int endLine)
{
    std::vector<std::string> lines = splitLines(text);
    DocInfo d = scan(text);
    std::string arr;
    auto add = [&](int ln, int ch, const std::string &lab) {
        if (!arr.empty()) arr += ",";
        arr += "{\"position\":{\"line\":" + std::to_string(ln) + ",\"character\":" + std::to_string(ch) +
               "},\"label\":\"" + esc(lab) + "\",\"kind\":1,\"paddingLeft\":true}";
    };
    for (int i = 0; i < (int)lines.size(); i++)
    {
        if (i < startLine || i > endLine) continue;
        const std::string &raw = lines[i];
        size_t p = 0;
        while (p < raw.size() && (raw[p] == ' ' || raw[p] == '\t')) p++;
        size_t skip = 0;
        if (raw.compare(p, 4, "var ") == 0) skip = 4;
        else if (raw.compare(p, 4, "let ") == 0) skip = 4;
        else if (raw.compare(p, 7, "global ") == 0) skip = 7;
        else
        {
            // x := 1 这种推断声明：名字后面紧跟 :=
            size_t k = p;
            while (k < raw.size() && isIdChar(raw[k])) k++;
            if (k == p) continue;
            size_t q2 = k;
            while (q2 < raw.size() && (raw[q2] == ' ' || raw[q2] == '\t')) q2++;
            if (raw.compare(q2, 2, ":=") != 0) continue;
            skip = 0;
        }
        size_t nameB = p + skip;
        size_t nameE = nameB;
        while (nameE < raw.size() && isIdChar(raw[nameE])) nameE++;
        if (nameE == nameB) continue;
        size_t eq = raw.find('=', nameE);
        if (eq == std::string::npos) continue;
        // 排除 == / >= / <= / != 之类
        if (eq + 1 < raw.size() && raw[eq + 1] == '=') continue;
        if (eq > 0 && (raw[eq - 1] == '=' || raw[eq - 1] == '!' || raw[eq - 1] == '<' || raw[eq - 1] == '>')) continue;        std::string rhs = raw.substr(eq + 1);
        size_t q = 0;
        while (q < rhs.size() && (rhs[q] == ' ' || rhs[q] == '\t')) q++;
        rhs = rhs.substr(q);
        std::string typ;
        if (rhs.empty()) continue;
        if (rhs[0] == '"' || rhs[0] == '\'') typ = "string";
        else if (rhs[0] == '[') typ = "array";
        else if (rhs[0] == '{') typ = "dict";
        else if (rhs.rfind("true", 0) == 0 || rhs.rfind("false", 0) == 0) typ = "bool";
        else if (rhs.rfind("null", 0) == 0) typ = "null";
        else if (isdigit((unsigned char)rhs[0]))
        {
            size_t k = 0;
            bool isFloat = false;
            while (k < rhs.size() && (isalnum((unsigned char)rhs[k]) || rhs[k] == '.' || rhs[k] == '_'))
            {
                if (rhs[k] == '.') isFloat = true;
                k++;
            }
            typ = isFloat ? "float" : "int";
        }
        else
        {
            size_t k = 0;
            while (k < rhs.size() && isIdChar(rhs[k])) k++;
            std::string fn = rhs.substr(0, k);
            for (auto &f : d.funcs)
                if (f.name == fn)
                {
                    size_t arrow = f.detail.find("->");
                    if (arrow != std::string::npos)
                    {
                        std::string rt = f.detail.substr(arrow + 2);
                        size_t b = rt.find(' ');
                        while (b != std::string::npos) { rt.erase(b, 1); b = rt.find(' '); }
                        if (!rt.empty()) typ = rt;
                    }
                    break;
                }
        }
        if (!typ.empty()) add(i, (int)nameE, ": " + typ);
    }
    return "[" + arr + "]";
}

// ---------- 快速修复 ----------
// 现在没有静态分析器给诊断，所以给两条永远有用的：注释掉这行 / 删掉这行。
static std::string codeActions(const std::string &text, const std::string &uri, int l0, int l1)
{
    std::vector<std::string> lines = splitLines(text);
    if (lines.empty()) return "[]";
    if (l0 < 0) l0 = 0;
    if (l1 < l0) l1 = l0;
    if (l0 >= (int)lines.size()) return "[]";
    if (l1 >= (int)lines.size()) l1 = (int)lines.size() - 1;
    std::string out;
    auto pushAction = [&](const std::string &title, const std::string &newText, int a, int b) {
        if (!out.empty()) out += ",";
        out += "{\"title\":\"" + esc(title) + "\",\"kind\":\"quickfix\",\"edit\":{\"changes\":{\"" + esc(uri) +
               "\":[{\"range\":{\"start\":{\"line\":" + std::to_string(a) + ",\"character\":0},\"end\":{\"line\":" +
               std::to_string(b) + ",\"character\":0},\"newText\":\"" + esc(newText) + "\"}]}}}";
    };
    std::string commented;
    for (int i = l0; i <= l1; i++) commented += "# " + lines[i] + "\n";
    pushAction("注释掉第 " + std::to_string(l0 + 1) + " 行", commented, l0, l1 + 1);
    pushAction("删除第 " + std::to_string(l0 + 1) + " 行", "", l0, l1 + 1);
    return "[" + out + "]";
}

// 跳转定义：同名符号的声明行
static std::string definition(const std::string &text, const std::string &uri, int line, int ch)
{
    size_t pb = 0, pe = 0;
    std::string word = wordAt(text, line, ch, pb, pe);
    if (word.empty()) return "null";
    DocInfo d = scan(text);
    std::string arr;
    auto hit = [&](const Sym &s) {
        std::string full = lineText(text, s.line);
        size_t k = full.find(s.name);
        int col = (k == std::string::npos) ? 0 : (int)k;
        if (!arr.empty()) arr += ",";
        arr += locJson(uri, s.line, col, col + (int)s.name.size());
    };
    for (auto &s : d.funcs) if (s.name == word) hit(s);
    for (auto &s : d.types) if (s.name == word) hit(s);
    for (auto &s : d.vars) if (s.name == word) hit(s);
    for (auto &kv : d.members)
        for (auto &s : kv.second) if (s.name == word) hit(s);
    return arr.empty() ? "null" : "[" + arr + "]";
}

// 引用：全文里所有同名标识符（词边界匹配，跳过注释）
static std::string findRefs(const std::string &text, const std::string &uri, const std::string &word, bool decl)
{
    std::string arr;
    size_t pos = 0;
    int ln = 0;
    std::vector<std::string> ls;
    {
        std::string cur;
        for (size_t i = 0; i <= text.size(); i++)
        {
            char c = (i < text.size()) ? text[i] : '\n';
            if (c == '\n') { ls.push_back(cur); cur.clear(); ln++; }
            else if (c != '\r') cur += c;
        }
    }
    DocInfo d = scan(text);
    for (size_t i = 0; i < ls.size(); i++)
    {
        const std::string &s = ls[i];
        // 注释后半行不算
        size_t stop = s.size();
        for (size_t k = 0; k < s.size(); k++)
            if (s[k] == '#') { stop = k; break; }
        for (size_t k = 0; k < stop; k++)
        {
            if (!isIdChar(s[k])) continue;
            size_t st = k;
            while (k < stop && isIdChar(s[k])) k++;
            std::string w = s.substr(st, k - st);
            if (w != word) continue;
            if (!decl)
            {
                bool isDecl = false;
                for (auto &x : d.funcs) if (x.name == word && x.line == (int)i) isDecl = true;
                for (auto &x : d.types) if (x.name == word && x.line == (int)i) isDecl = true;
                for (auto &x : d.vars) if (x.name == word && x.line == (int)i) isDecl = true;
                if (isDecl) continue;
            }
            if (!arr.empty()) arr += ",";
            arr += locJson(uri, (int)i, (int)st, (int)k);
        }
    }
    return arr;
}

static std::string references(const std::string &text, const std::string &uri, int line, int ch, bool includeDecl)
{
    size_t pb = 0, pe = 0;
    std::string word = wordAt(text, line, ch, pb, pe);
    if (word.empty()) return "null";
    std::string arr = findRefs(text, uri, word, includeDecl);
    return arr.empty() ? "null" : "[" + arr + "]";
}

// 重命名：把所有引用处换成新名字
static std::string rename(const std::string &text, const std::string &uri, int line, int ch, const std::string &newName)
{
    size_t pb = 0, pe = 0;
    std::string word = wordAt(text, line, ch, pb, pe);
    if (word.empty() || newName.empty()) return "null";
    std::string arr = findRefs(text, uri, word, true);
    if (arr.empty()) return "null";
    // 切成 TextEdit 数组
    std::string edits;
    size_t pos = 0;
    int n = 0;
    // findRefs 输出的是 Location 数组，这里重跑一遍取位置更直接
    std::vector<std::pair<int, std::pair<int, int>>> spots;
    {
        std::vector<std::string> ls;
        std::string cur;
        for (size_t i = 0; i <= text.size(); i++)
        {
            char c = (i < text.size()) ? text[i] : '\n';
            if (c == '\n') { ls.push_back(cur); cur.clear(); }
            else if (c != '\r') cur += c;
        }
        for (size_t i = 0; i < ls.size(); i++)
        {
            const std::string &s = ls[i];
            size_t stop = s.size();
            for (size_t k = 0; k < s.size(); k++)
                if (s[k] == '#') { stop = k; break; }
            for (size_t k = 0; k < stop; k++)
            {
                if (!isIdChar(s[k])) continue;
                size_t st = k;
                while (k < stop && isIdChar(s[k])) k++;
                if (s.substr(st, k - st) == word) spots.push_back({(int)i, {(int)st, (int)k}});
            }
        }
    }
    for (auto &sp : spots)
    {
        if (!edits.empty()) edits += ",";
        edits += "{\"range\":{\"start\":{\"line\":" + std::to_string(sp.first) + ",\"character\":" +
                 std::to_string(sp.second.first) + "},\"end\":{\"line\":" + std::to_string(sp.first) +
                 ",\"character\":" + std::to_string(sp.second.second) + "}},\"newText\":\"" + esc(newName) + "\"}";
        n++;
    }
    (void)pos;
    if (n == 0) return "null";
    return "{\"changes\":{\"" + esc(uri) + "\":[" + edits + "]}}";
}

// 参数提示：光标前最近的未闭合 '(' 前面的函数名
static std::string signatureHelp(const std::string &text, int line, int ch)
{
    std::string full = lineText(text, line);
    size_t p = (size_t)(ch < 0 ? 0 : ch);
    if (p > full.size()) p = full.size();
    int depth = 0, arg = 0;
    size_t i = p;
    size_t open = std::string::npos;
    while (i > 0)
    {
        i--;
        char c = full[i];
        if (c == ')') depth++;
        else if (c == '(')
        {
            if (depth == 0) { open = i; break; }
            depth--;
        }
    }
    if (open == std::string::npos) return "null";
    size_t q = open;
    while (q > 0 && isIdChar(full[q - 1])) q--;
    std::string fn = full.substr(q, open - q);
    if (fn.empty()) return "null";
    for (size_t k = open + 1; k < p; k++)
        if (full[k] == ',') arg++;
    DocInfo d = scan(text);
    for (auto &f : d.funcs)
    {
        if (f.name != fn) continue;
        // detail 形如 func name(a, b)
        std::string ps;
        size_t a = f.detail.find('(');
        size_t b = f.detail.rfind(')');
        if (a != std::string::npos && b != std::string::npos && b > a) ps = f.detail.substr(a + 1, b - a - 1);
        std::vector<std::string> params;
        std::string cur;
        for (char c : ps)
        {
            if (c == ',') { params.push_back(cur); cur.clear(); }
            else if (c != ' ') cur += c;
        }
        if (!cur.empty()) params.push_back(cur);
        std::string lab = fn + "(" + ps + ")";
        std::string sig = "{\"label\":\"" + esc(lab) + "\",\"parameters\":[";
        for (size_t k = 0; k < params.size(); k++)
        {
            if (k) sig += ",";
            sig += "{\"label\":\"" + esc(params[k]) + "\"}";
        }
        sig += "]}";
        return "{\"signatures\":[" + sig + "],\"activeSignature\":0,\"activeParameter\":" + std::to_string(arg) + "}";
    }
    return "null";
}

// 格式化：复用 --fmt 的那套 fmtLines，整篇替换
static std::string formatting(const std::string &text)
{
    std::vector<std::string> ls;
    std::string cur;
    for (size_t i = 0; i <= text.size(); i++)
    {
        char c = (i < text.size()) ? text[i] : '\n';
        if (c == '\n') { ls.push_back(cur); cur.clear(); }
        else if (c != '\r') cur += c;
    }
    if (!ls.empty() && ls.back().empty()) ls.pop_back();
    std::string out = fmtLines(ls);
    if (out == text) return "[]";
    // 数一下原文件多少行（end 位置）
    int endLine = 0, endCh = 0;
    {
        std::string c2;
        for (size_t i = 0; i < text.size(); i++)
        {
            if (text[i] == '\n') { endLine++; endCh = 0; }
            else if (text[i] != '\r') endCh++;
        }
    }
    return "[{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":" + std::to_string(endLine) +
           ",\"character\":" + std::to_string(endCh) + "}},\"newText\":\"" + esc(out) + "\"}]";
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
            std::string caps = "{\"capabilities\":{\"textDocumentSync\":1,"
                               "\"completionProvider\":{\"triggerCharacters\":[\".\",\"@\"]},"
                               "\"hoverProvider\":true,"
                               "\"definitionProvider\":true,"
                               "\"referencesProvider\":true,"
                               "\"documentSymbolProvider\":true,"
                               "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]},"
                               "\"documentFormattingProvider\":true,"
                               "\"renameProvider\":{\"prepareProvider\":true},"
                               "\"foldingRangeProvider\":true,"
                               "\"codeActionProvider\":true,"
                               "\"inlayHintProvider\":true,"
                               "\"semanticTokensProvider\":{\"legend\":{\"tokenTypes\":"
                               "[\"keyword\",\"comment\",\"string\",\"number\",\"function\",\"type\",\"variable\"],"
                               "\"tokenModifiers\":[]},\"full\":true}}"
                               ",\"serverInfo\":{\"name\":\"esc-lsp\",\"version\":\"" + std::string(ESC_VERSION) + "\"}}";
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
        else if (method == "textDocument/documentSymbol")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP uri = td ? td->get("uri") : lsp::JP();
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            std::string text = docs.count(u) ? docs[u] : std::string();
            reply(lsp::documentSymbols(text));
        }
        else if (method == "textDocument/foldingRange" || method == "textDocument/semanticTokens/full")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP uri = td ? td->get("uri") : lsp::JP();
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            std::string text = docs.count(u) ? docs[u] : std::string();
            if (method == "textDocument/foldingRange") reply(lsp::foldingRanges(text));
            else reply(lsp::semanticTokens(text));
        }
        else if (method == "textDocument/inlayHint" || method == "textDocument/codeAction")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP uri = td ? td->get("uri") : lsp::JP();
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            std::string text = docs.count(u) ? docs[u] : std::string();
            int l0 = 0, l1 = 1000000;
            lsp::JP rg = params ? params->get("range") : lsp::JP();
            if (rg)
            {
                lsp::JP st = rg->get("start"), en = rg->get("end");
                if (st && st->get("line")) l0 = (int)st->get("line")->n;
                if (en && en->get("line")) l1 = (int)en->get("line")->n;
            }
            if (method == "textDocument/inlayHint") reply(lsp::inlayHints(text, l0, l1));
            else reply(lsp::codeActions(text, u, l0, l1));
        }
        else if (method == "textDocument/completion" || method == "textDocument/hover" ||
                 method == "textDocument/definition" || method == "textDocument/references" ||
                 method == "textDocument/signatureHelp" || method == "textDocument/formatting" ||
                 method == "textDocument/rename" || method == "textDocument/prepareRename")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP pos = params ? params->get("position") : lsp::JP();
            if (!td) { reply("null"); continue; }
            if (!pos && method != "textDocument/formatting") { reply("null"); continue; }
            lsp::JP uri = td->get("uri");
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            int L = pos && pos->get("line") ? (int)pos->get("line")->n : 0;
            int C = pos && pos->get("character") ? (int)pos->get("character")->n : 0;
            std::string text = docs.count(u) ? docs[u] : std::string();
            if (method == "textDocument/completion")
                reply("{\"isIncomplete\":false,\"items\":" + lsp::completion(text, L, C, u) + "}");
            else if (method == "textDocument/hover")
                reply(lsp::hover(text, L, C));
            else if (method == "textDocument/definition")
                reply(lsp::definition(text, u, L, C));
            else if (method == "textDocument/references")
            {
                // context.includeDeclaration 决定要不要连声明一起列
                bool inc = true;
                lsp::JP ctx = params->get("context");
                if (ctx)
                {
                    lsp::JP iv = ctx->get("includeDeclaration");
                    if (iv && iv->kind == 1) inc = iv->b;
                }
                reply(lsp::references(text, u, L, C, inc));
            }
            else if (method == "textDocument/signatureHelp")
                reply(lsp::signatureHelp(text, L, C));
            else if (method == "textDocument/formatting")
                reply(lsp::formatting(text));
            else if (method == "textDocument/rename")
            {
                std::string nn;
                lsp::JP nv = params->get("newName");
                if (nv && nv->kind == 3) nn = nv->s;
                reply(lsp::rename(text, u, L, C, nn));
            }
            else
            {
                // prepareRename：回光标处标识符的范围，编辑器据此弹重命名框
                size_t pb = 0, pe = 0;
                std::string w = lsp::wordAt(text, L, C, pb, pe);
                if (w.empty()) reply("null");
                else
                    reply("{\"range\":{\"start\":{\"line\":" + std::to_string(L) + ",\"character\":" + std::to_string((int)pb) +
                          "},\"end\":{\"line\":" + std::to_string(L) + ",\"character\":" + std::to_string((int)pe) +
                          "}},\"placeholder\":\"" + lsp::esc(w) + "\"}");
            }
        }
        else if (!idraw.empty())
        {
            reply("null");   // 其它请求一律回 null，别让编辑器卡住
        }
    }
    return 0;
}

// ===================== 调试适配器（DAP，esc --dap） =====================
// VS Code 的 esc 调试类型直接把这个进程当 debug adapter：stdio 上按 DAP 收发消息。
// 断点 / 单步由 40_runtime 的 dbgHook 转到 dap::pauseAt，暂停时同步读下一条请求。
namespace dap
{
static bool g_on = false;            // 会话还开着（结束时发 exited / terminated）
static long long g_seq = 1;          // 我方消息序号
static std::string g_program;        // launch 里的 program（UTF-8 路径）
static bool g_stepPending = false;   // 单步状态：下一条语句就停
static bool g_terminate = false;     // 客户端要断开：脚本用 EscFatal 收掉
static int g_curLine = 0;            // 当前停在哪一行

static void send(const std::string &body)
{
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body;
    std::cout.flush();
}

static void event(const std::string &name, const std::string &bjson)
{
    std::string b = "{\"seq\":" + std::to_string(g_seq++) + ",\"type\":\"event\",\"event\":\"" + name + "\"";
    if (!bjson.empty()) b += ",\"body\":" + bjson;
    b += "}";
    send(b);
}

static void resp(long long rs, const std::string &cmd, const std::string &bjson)
{
    std::string b = "{\"seq\":" + std::to_string(g_seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(rs) +
                    ",\"success\":true,\"command\":\"" + lsp::esc(cmd) + "\"";
    if (!bjson.empty()) b += ",\"body\":" + bjson;
    b += "}";
    send(b);
}

static void fail(long long rs, const std::string &cmd, const std::string &why)
{
    std::string b = "{\"seq\":" + std::to_string(g_seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(rs) +
                    ",\"success\":false,\"command\":\"" + lsp::esc(cmd) + "\",\"message\":\"" + lsp::esc(why) + "\"}";
    send(b);
}

// print / 报错在会话里必须走 output 事件，否则会插进协议流把客户端搞崩
static void outHook(const std::string &s, int cat)
{
    if (s.empty()) return;
    event("output", std::string("{\"category\":\"") + (cat == 2 ? "stderr" : "stdout") + "\",\"output\":\"" +
                       lsp::esc(s) + "\"}");
}

static bool readMsg(std::string &body)
{
    body.clear();
    size_t len = 0;
    bool any = false;
    std::string line;
    while (true)
    {
        int c = std::cin.get();
        if (c == EOF) return false;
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
    if (!any || len == 0) return true;   // 空包：交给上层当无动作
    body.resize(len);
    std::cin.read(&body[0], (std::streamsize)len);
    return (size_t)std::cin.gcount() == len;
}

static std::string baseName(const std::string &p)
{
    size_t k = p.find_last_of("/\\");
    return k == std::string::npos ? p : p.substr(k + 1);
}

// 某一层的局部变量：ref 1 = 最内层（frames.back()），其它层先不展开（esc 的帧不等于调用栈）
static std::string varsJson(int ref)
{
    std::string arr;
    auto add = [&](const Var &v) {
        if (!arr.empty()) arr += ",";
        arr += "{\"name\":\"" + lsp::esc(v.name) + "\",\"value\":\"" + lsp::esc(toStr(varValue(v))) +
               "\",\"variablesReference\":0}";
    };
    if (ref > 1) return arr;
    if (!frames.empty())
        for (auto &v : frames.back()) add(v);
    else
        for (auto &v : scope) add(v);
    return arr;
}

static std::string stackJson()
{
    int cs = (int)g_callStack.size();
    int depth = std::min(std::max(cs, 1), 20);
    std::string arr;
    for (int i = 0; i < depth; i++)
    {
        std::string fn = "<顶层>";
        int ln = g_curLine;
        if (cs > i)
        {
            fn = g_callStack[cs - 1 - i].func;
            if (i > 0) ln = g_callStack[cs - 1 - i].line;
        }
        if (!arr.empty()) arr += ",";
        arr += "{\"id\":" + std::to_string(i) + ",\"name\":\"" + lsp::esc(fn) + "\",\"line\":" + std::to_string(ln) +
               ",\"column\":1,\"source\":{\"name\":\"" + lsp::esc(baseName(g_program)) + "\",\"path\":\"" +
               lsp::esc(g_program) + "\"}}";
    }
    return arr;
}

static std::string evalExpr(const std::string &expr)
{
    // 求值失败的报错走 output 事件就够，别把它算进会话的错误数（那会让退出码变脏）
    int savedErr = g_errorCount;
    std::string out = "<求值失败>";
    try
    {
        Lexer le(expr);
        Parser pe(le);
        Variant v = pe.parseExpr();
        out = toStr(v);
    }
    catch (...)
    {
    }
    g_errorCount = savedErr;
    return out;
}

enum { A_NONE = 0, A_CONTINUE, A_STEP, A_TERM };

static int handle(const std::string &body)
{
    lsp::Parser jp(body);
    lsp::JP m = jp.val();
    if (!m || m->kind != 5) return A_NONE;
    lsp::JP cmdv = m->get("command");
    lsp::JP seqv = m->get("seq");
    std::string cmd = (cmdv && cmdv->kind == 3) ? cmdv->s : "";
    long long rs = (seqv && seqv->kind == 2) ? (long long)seqv->n : 0;
    lsp::JP a = m->get("arguments");

    if (cmd == "initialize")
    {
        resp(rs, cmd, "{\"supportsConfigurationDoneRequest\":true,\"supportsEvaluateForHovers\":true,"
                      "\"supportsTerminateRequest\":true,\"supportsConditionalBreakpoints\":false}");
        return A_NONE;
    }
    if (cmd == "launch" || cmd == "attach")
    {
        if (a)
        {
            lsp::JP p = a->get("program");
            if (p && p->kind == 3 && !p->s.empty()) g_program = p->s;
        }
        resp(rs, cmd, "");
        event("initialized", "");
        return A_NONE;
    }
    if (cmd == "setBreakpoints")
    {
        g_breakpoints.clear();
        std::string verified;
        if (a)
        {
            lsp::JP src = a->get("source");
            if (src)
            {
                lsp::JP p = src->get("path");
                if (p && p->kind == 3 && g_program.empty()) g_program = p->s;
            }
            lsp::JP bps = a->get("breakpoints");
            if (bps && bps->kind == 4)
                for (auto &b : bps->arr)
                {
                    lsp::JP ln = b->get("line");
                    if (!ln || ln->kind != 2) continue;
                    int L = (int)ln->n;
                    if (L > 0) g_breakpoints.insert(L);
                    if (!verified.empty()) verified += ",";
                    verified += "{\"verified\":true,\"line\":" + std::to_string(L) + "}";
                }
        }
        resp(rs, cmd, "{\"breakpoints\":[" + verified + "]}");
        return A_NONE;
    }
    if (cmd == "setExceptionBreakpoints" || cmd == "setFunctionBreakpoints")
    {
        resp(rs, cmd, "{\"breakpoints\":[]}");
        return A_NONE;
    }
    if (cmd == "source" || cmd == "loadedSources")
    {
        resp(rs, cmd, "");
        return A_NONE;
    }
    if (cmd == "configurationDone")
    {
        resp(rs, cmd, "");
        return A_NONE;
    }
    if (cmd == "threads")
    {
        resp(rs, cmd, "{\"threads\":[{\"id\":1,\"name\":\"main\"}]}");
        return A_NONE;
    }
    if (cmd == "stackTrace")
    {
        resp(rs, cmd, "{\"stackFrames\":[" + stackJson() + "],\"totalFrames\":" +
                           std::to_string(std::max((int)g_callStack.size(), 1)) + "}");
        return A_NONE;
    }
    if (cmd == "scopes")
    {
        long long fid = 0;
        if (a) { lsp::JP f = a->get("frameId"); if (f && f->kind == 2) fid = (long long)f->n; }
        resp(rs, cmd, "{\"scopes\":[{\"name\":\"局部\",\"variablesReference\":" + std::to_string((int)fid + 1) +
                       ",\"expensive\":false}]}");
        return A_NONE;
    }
    if (cmd == "variables")
    {
        long long ref = 1;
        if (a) { lsp::JP r = a->get("variablesReference"); if (r && r->kind == 2) ref = (long long)r->n; }
        resp(rs, cmd, "{\"variables\":[" + varsJson((int)ref) + "]}");
        return A_NONE;
    }
    if (cmd == "evaluate")
    {
        std::string ex;
        if (a) { lsp::JP e = a->get("expression"); if (e && e->kind == 3) ex = e->s; }
        resp(rs, cmd, "{\"result\":\"" + lsp::esc(evalExpr(ex)) + "\",\"variablesReference\":0}");
        return A_NONE;
    }
    if (cmd == "continue")
    {
        resp(rs, cmd, "{\"allThreadsContinued\":true}");
        return A_CONTINUE;
    }
    if (cmd == "next" || cmd == "stepIn" || cmd == "stepOut")
    {
        resp(rs, cmd, "");
        return A_STEP;
    }
    if (cmd == "pause")
    {
        fail(rs, cmd, "esc 只在语句之间暂停，运行中收到 pause 无法响应");
        return A_NONE;
    }
    if (cmd == "disconnect" || cmd == "terminate")
    {
        resp(rs, cmd, "");
        return A_TERM;
    }
    resp(rs, cmd, "");   // 其它请求一律回成功空包，别让客户端卡住
    return A_NONE;
}

// 启动前握手：一直处理到 configurationDone（期间会收到 launch / setBreakpoints）
static bool prelude()
{
    g_on = true;
    while (true)
    {
        std::string b;
        if (!readMsg(b)) return false;
        if (b.empty()) continue;
        lsp::Parser jp(b);
        lsp::JP m = jp.val();
        if (!m || m->kind != 5) continue;
        lsp::JP cmdv = m->get("command");
        std::string cmd = (cmdv && cmdv->kind == 3) ? cmdv->s : "";
        if (cmd == "configurationDone") { handle(b); return true; }
        handle(b);
    }
}

// 语句钩子：断点命中或单步时停下，同步处理客户端请求
static void pauseAt(int line)
{
    if (!g_on) return;
    if (g_terminate) throw EscFatal{0};
    bool bp = g_breakpoints.count(line) > 0;
    if (!bp && !g_stepPending) return;
    g_stepPending = false;
    g_curLine = line;
    event("stopped", std::string("{\"reason\":\"") + (bp ? "breakpoint" : "step") +
                         "\",\"threadId\":1,\"allThreadsStopped\":true}");
    while (true)
    {
        std::string b;
        if (!readMsg(b)) { g_terminate = true; throw EscFatal{0}; }
        if (b.empty()) continue;
        int act = handle(b);
        if (act == A_CONTINUE) return;
        if (act == A_STEP) { g_stepPending = true; return; }
        if (act == A_TERM) { g_terminate = true; throw EscFatal{0}; }
    }
}

static void finish(int code)
{
    if (!g_on) return;
    g_on = false;
    event("exited", "{\"exitCode\":" + std::to_string(code) + "}");
    event("terminated", "");
}
}   // namespace dap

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
    bool doDap = false;     // --dap：VS Code 调试适配器（stdio 上按 DAP 收发）
bool doLsp = false;     // --lsp：以语言服务器方式跑（stdio JSON-RPC）
    std::string asyncRunName;   // --async-run <函数>：子进程模式，只解析顶层再单独调这个函数
    std::string asyncOutFile;   // --async-out <文件>：async 结果写这里（父进程 await 读回）
    bool doTrialRun = false;   // --run：配 --diagnose 用，真跑一遍把运行期错误也收进诊断
    bool doFmt = false;
    bool doLintMode = false;
    bool writeBack = false;
    bool fmtVerify = false;   // --fmt --verify：只判断有没有需要格式化的地方
    bool doTime = false;
    bool doProfile = false;
    bool doWatch = false;   // --watch：文件一改就重跑
    bool doDoc = false;     // --doc：把类的函数导成 markdown
    bool doTest = false;    // --test / test 子命令：跑 test_*.esc 并汇总
    // esc test [目录...] 子命令：只有在没有同名脚本文件时才当命令
    if (argc >= 2 && std::string(argv[1]) == "test" && !fileExistsP(argv[1]))
    {
        std::vector<std::string> tg;
        for (int i = 2; i < argc; i++) tg.push_back(argv[i]);
        return testRun(argv[0], tg);
    }
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        if (a == "--help" || a == "-h" || a == "/?") { printUsage(); return 0; }
        if (a == "--version" || a == "-v") { printf("EasyScript %s\n", ESC_VERSTR); return 0; }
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
        if (a == "--dap")   // 调试适配器：VS Code 的 esc 调试类型连这个
        {
            doDap = true;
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
        if (a == "--async-run" && i + 1 < argc) { asyncRunName = argv[++i]; continue; }
        if (a == "--async-out" && i + 1 < argc) { asyncOutFile = argv[++i]; continue; }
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
        if (a == "--cov" || a == "--coverage") { g_covOn = true; continue; }   // 跑完打语句覆盖率
        if (a == "--watch") { doWatch = true; continue; }   // 配脚本路径：esc --watch x.esc
        if (a == "--doc") { doDoc = true; continue; }       // 配脚本路径：esc --doc x.esc
        if (a == "--test") { doTest = true; continue; }     // 配目录/文件：esc --test [目录]
                if (a == "--profile" || a == "--prof") { doProfile = true; g_profMode = true; continue; }
        if (a == "--continue-on-error") { g_stopOnError = false; continue; }
        if (a == "--stop-on-error") { g_stopOnError = true; continue; }
        rest.push_back(a);
    }

    if (doLsp) return lspRun(argc, argv);
    if (doTest) return testRun(argv[0], rest);           // 扫 test_*.esc 跑一遍并汇总

    // --dap：先在 stdio 上和编辑器握完手（走掉 launch / setBreakpoints / configurationDone），
    // 拿到脚本路径后照常往下跑，断点由 dbgHook 转到 dap::pauseAt
    if (doDap)
    {
        g_dapMode = true;
        g_debugMode = true;
        g_dapOut = dap::outHook;
        g_dapPauseHook = dap::pauseAt;
        if (!dap::prelude()) return 0;
        if (!dap::g_program.empty()) rest.insert(rest.begin(), dap::g_program);
    }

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

#ifdef ESC_WASM
    if (g_wasmSrc) rest.push_back("<playground>");   // 有源码了：别掉进交互模式
#endif

    if (rest.empty() && !packedSelf)
    {
        if (doWatch || doDoc)
        {
            printf("用法： esc --watch <脚本.esc>  |  esc --doc <脚本.esc>\n");
            return 2;
        }
        printf("EasyScript %s  ·  交互模式（:help 看命令，exit 退出）\n", ESC_VERSTR);
        // 交互模式：作用域和函数表都留着；未闭合的 { ( [ 和行尾 ':' 会自动续行
        std::string pending;
        std::string carry;
        int quitCode = -1;

        // 历史：放 ~/.esc_history，最多留 200 条；:history 看、:!n 重放
        std::vector<std::string> hist;
        std::string histFile;
        {
            const char *hp = std::getenv("HOME");
#ifdef _WIN32
            if (!hp || !*hp) hp = std::getenv("USERPROFILE");
#endif
            if (hp && *hp) histFile = std::string(hp) + "/.esc_history";
            if (!histFile.empty())
            {
                std::ifstream fin(ioPath(histFile).c_str());
                if (fin)
                {
                    std::string l;
                    while (std::getline(fin, l))
                    {
                        while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
                        if (!l.empty()) hist.push_back(l);
                    }
                }
            }
        }
        auto histSave = [&]() {
            if (histFile.empty()) return;
            std::ofstream fout(ioPath(histFile).c_str(), std::ios::binary);
            if (!fout) return;
            size_t st = hist.size() > 200 ? hist.size() - 200 : 0;
            for (size_t i = st; i < hist.size(); i++) fout << hist[i] << "\n";
        };
        auto histAdd = [&](const std::string &s) {
            if (s.empty()) return;
            if (!hist.empty() && hist.back() == s) return;   // 连续重复不记
            hist.push_back(s);
            histSave();
        };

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
                if (cmd == "version" || cmd == "v") { printf("EasyScript %s\n", ESC_VERSTR); continue; }
                if (cmd == "funcs" || cmd == "f") { replListFuncs(); continue; }
                if (cmd == "history" || cmd == "hist")
                {
                    int n = 20;
                    if (!arg.empty()) n = std::atoi(arg.c_str());
                    if (n <= 0) n = 20;
                    int st = (int)hist.size() - n; if (st < 0) st = 0;
                    for (int k = st; k < (int)hist.size(); k++)
                        printf("%3d  %s\n", k + 1, hist[k].c_str());
                    continue;
                }
                if (!cmd.empty() && cmd[0] == '!' )
                {
                    int idx = std::atoi(cmd.c_str() + 1);
                    if (idx <= 0 || idx > (int)hist.size()) { printf("没有第 %d 条历史\n", idx); continue; }
                    std::string replay = hist[idx - 1];
                    printf("%s\n", replay.c_str());
                    pending = replay + "\n";   // 走统一的执行路径，状态处理和普通输入完全一致
                    if (needMoreInput(pending)) continue;
                    execPending();
                    if (quitCode >= 0) return quitCode;
                    continue;
                }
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
            histAdd(t);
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
#ifdef ESC_WASM
    if (g_wasmSrc)   // playground：源码直接给进来，不读文件、不进交互模式
    {
        scriptArg = "<playground>";
        src = g_wasmSrc;
    }
    else
#endif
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
            char tmp[600];
            snprintf(tmp, sizeof tmp, trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), scriptArg.c_str());
            outEmit(tmp, 2);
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
        if (!g_dapMode)
            printf("[debug] %s  ·  断点 %d 个  ·  h 看命令，n 下一步，c 继续，q 退出\n",
                   scriptArg.c_str(), (int)g_breakpoints.size());
    }
    g_scriptDir = packedSelf ? dirOfPath(argv[0]) : dirOfPath(scriptArg);   // import 相对路径按脚本所在目录找
    g_diagFile = scriptArg;   // --diagnose 的 file 字段
    g_scriptFile = packedSelf ? std::string() : scriptArg;   // async 子进程拿它重跑同一份脚本

    // 命令行参数：esc x.esc a b c  ->  args = {"a","b","c"}、argc = 3
    ArrayT argvList;
    for (size_t i = argStart; i < rest.size(); i++) argvList.push_back(Variant(rest[i]));
    scope.push_back(makeVar("args", Variant(argvList)));
    scope.push_back(makeVar("argc", Variant((long long)argvList.size())));
    if (doCheck) { g_exec = false; g_checkMode = true; }   // --check：只解析、预扫，不执行任何语句
    // --async-run：只把顶层解析掉（不执行），函数定义都登记好，随后单独调目标函数
    if (!asyncRunName.empty()) { g_exec = false; g_checkMode = true; g_stopOnError = false; }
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
        outEmit(e.msg + "\n", 2);
        if (!e.stack.empty()) outEmit(e.stack, 2);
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

    if (!asyncRunName.empty())
    {
        // 顶层已经解析完（没执行），这里把目标函数真跑一遍，结果按 "类型\n值" 写进 --async-out
        g_exec = true;
        g_checkMode = false;
        g_diags.clear();
        g_errorCount = 0;
        if (!asyncOutFile.empty())
        {
            // 函数里的 print / 报错别插进父进程终端：转到旁边的日志文件
            freopen((asyncOutFile + ".log").c_str(), "w", stdout);
            freopen((asyncOutFile + ".log").c_str(), "a", stderr);
        }
        std::vector<Variant> av;
        for (size_t i = argStart; i < rest.size(); i++) av.push_back(asyncDecArg(rest[i]));
        bool found = false;
        Variant r(0LL);
        std::string errMsg;
        try
        {
            r = callFuncByName(asyncRunName, av, found);
        }
        catch (const EvalError &e) { errMsg = e.msg; }
        catch (const ExitSignal &) { errMsg = "exit() called inside async func"; }
        catch (...) { errMsg = "async func threw"; }
        if (g_errorCount > 0 && errMsg.empty())
        {
            // 报错已经写进日志了，捞第一条 error: 原文回传给父进程
            fflush(stdout);
            fflush(stderr);
            errMsg = "runtime error in async func";
            if (!asyncOutFile.empty())
            {
                std::ifstream fi(ioPath(asyncOutFile + ".log").c_str());
                std::string ln, firstErr, firstAny;
                while (std::getline(fi, ln))
                {
                    while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ')) ln.pop_back();
                    if (ln.empty()) continue;
                    if (firstAny.empty()) firstAny = ln;
                    if (ln.find("error:") != std::string::npos) { firstErr = ln; break; }
                }
                if (!firstErr.empty()) errMsg = firstErr;
                else if (!firstAny.empty()) errMsg = firstAny;
            }
        }
        std::string txt = errMsg.empty() ? asyncEncResult(r) : ("e\n" + errMsg);
        if (!found) txt = "e\nasync: no such func " + asyncRunName;
        if (!asyncOutFile.empty())
        {
            std::ofstream fo(ioPath(asyncOutFile).c_str(), std::ios::binary);
            if (fo) fo.write(txt.data(), txt.size());
        }
        return found ? 0 : 3;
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
    if (!g_dapMode)
    {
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
    if (g_covOn) printCoverage();
    if (g_errorCount > 0 && !doCheck)
        printf(trMsg("[%d error(s)]\n", "[共 %d 处错误]\n"), g_errorCount);   // 收集模式的汇总行（不含 "error:" 字样）
    if (g_errDupHidden > 0)
        printf(trMsg("[same error repeated %d more time(s), collapsed]\n",
                     "[同一处错误又重复了 %d 次，已合并]\n"), g_errDupHidden);
    if (g_errOverflow > 0)
        printf(trMsg("[%d more issue(s) not shown]\n",
                     "[还有 %d 处错误未显示]\n"), g_errOverflow);
    }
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

// 退出前的收尾：worker 是 detach 出去的，主线程先走会把它们脚下的静态对象拆掉
// （源码池、函数表、GC 池），detach 的 lambda 再摸一下就是 SIGSEGV（Linux 上实测必崩）。
// 先等它们自己收尾（最多 1 秒），等不完就直接 _Exit —— 不做静态析构，整个进程一起收走。
static int escExitCode(int rc)
{
#ifndef ESC_WASM
    for (int guard = 0; guard < 200 && g_liveWorkers.load() > 0; guard++)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    // 起过 worker 就一律 _Exit：计数归零也不代表线程收完尾（lambda 捕获的 slot / wargs 还在析构），
    // 主线程这时进静态析构就是两边同时 free —— Windows 上是 0xC0000374 堆损坏、输出 0 字节。
    if (g_workerUsed.load() || g_liveWorkers.load() > 0)
    {
        fflush(stdout);
        fflush(stderr);
        std::cout.flush();      // LSP / REPL 那几处走的是 cout，_Exit 不会帮它刷
        std::cerr.flush();
        std::_Exit(rc);
    }
#endif
    return rc;
}

int main(int argc, char **argv)
{
#ifdef ESC_WASM
    // 浏览器里没有线程/大栈那套：直接在当前栈上跑（playground 的脚本都是小脚本）
    int rc0 = escMain(argc, argv);
    dap::finish(rc0);
    return escExitCode(rc0);
#elif defined(_WIN32)
    EscRunCtx ctx{argc, argv, 0};
    void *h = CreateThread(nullptr, 256ull * 1024ull * 1024ull, escRunThread, &ctx, 0, nullptr);
    if (h)
    {
        WaitForSingleObject(h, 0xFFFFFFFFu);
        CloseHandle(h);
        dap::finish(ctx.rc);
        return escExitCode(ctx.rc);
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
        dap::finish(ctx.rc);
        return escExitCode(ctx.rc);
    }
#endif
    int rc = escMain(argc, argv);
    dap::finish(rc);
    return escExitCode(rc);
}

#ifdef ESC_WASM
// ---------- 浏览器 playground 的入口 ----------
// 前端每次「运行」都新建一个 wasm 实例（模块可缓存），再把源码字符串写进 wasm 内存传进来：
//   const p = wasi.allocString(src); exports.esc_run(p, 0);
// 输出走 WASI 的 fd 1/2，前端 shim 捕获后渲染；返回值就是 esc 的退出码（0 成功）。
extern "C" __attribute__((export_name("esc_run"))) int esc_run(const char *src, const char *errLang);
// 前端要往 wasm 线性内存里塞源码，得有块可写的内存：直接借 libc 的 malloc
extern "C" __attribute__((export_name("esc_alloc"))) void *esc_alloc(unsigned long n);
extern "C" __attribute__((export_name("esc_free"))) void esc_free(void *p);

extern "C" void *esc_alloc(unsigned long n) { return malloc((size_t)n); }
extern "C" void esc_free(void *p) { free(p); }

extern "C" int esc_run(const char *src, const char *errLang)
{
    static char *wargv[] = {(char *)"esc", nullptr};
    g_wasmSrc = src ? src : "";
    if (errLang && errLang[0])
    {
        std::string u(errLang);
        for (auto &ch : u) ch = (char)tolower((unsigned char)ch);
        if (u == "zh-cn" || u == "zh" || u == "cn" || u == "chinese") g_errorLang = 1;
        else g_errorLang = 0;
    }
    int rc = escMain(1, wargv);
    // escMain 正常跑完是 return 而不是 exit()，stdout/stderr 的缓冲还没落地；
    // 不在这里 flush，浏览器里只能看到第一行（print 自己 flush 过一次）
    fflush(stdout);
    fflush(stderr);
    return rc;
}

// ---------- playground 的「工具」按钮 ----------
// 三个都走命令行那套（docCommand / fmtLines / doLint），只是把源码当成内存文件：
// readLinesOf 认 mem:// 伪路径，直接返回 g_wasmSrc 的行。
// 返回值同命令行：0 正常，1 有问题。
#define ESC_WASM_MEMFILE "mem://playground.esc"

extern "C" __attribute__((export_name("esc_doc"))) int esc_doc(const char *src)
{
    g_wasmSrc = src ? src : "";
    int rc = docCommand(ESC_WASM_MEMFILE);
    fflush(stdout);
    fflush(stderr);
    return rc;
}

extern "C" __attribute__((export_name("esc_fmt"))) int esc_fmt(const char *src)
{
    g_wasmSrc = src ? src : "";
    std::vector<std::string> lines = readLinesOf(ESC_WASM_MEMFILE);
    std::string out = fmtLines(lines);
    fputs(out.c_str(), stdout);
    if (!out.empty() && out.back() != '\n') fputc('\n', stdout);
    fflush(stdout);
    fflush(stderr);
    return 0;
}

extern "C" __attribute__((export_name("esc_lint"))) int esc_lint(const char *src)
{
    g_wasmSrc = src ? src : "";
    int rc = doLint(ESC_WASM_MEMFILE);
    fflush(stdout);
    fflush(stderr);
    return rc;
}
#endif



