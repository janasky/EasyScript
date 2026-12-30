struct Variant;

// ---------------- 任意精度整数 ----------------
// int 不封顶（和 Python 一样）：小整数还是 long long（快），一旦溢出就自动提升成 BigInt，
// 结果落回 long long 范围再降回去——用户看到的始终是一个 int 类型。
struct BigInt
{
    int sign = 0;                 // -1 / 0 / 1
    std::vector<uint32_t> mag;    // 小端 32 位 limb，无前导零

    static const int MAX_BITS = 1 << 22;    // 上限约 126 万位十进制，防止 2**100000000 撑爆内存

    int bits() const
    {
        if (mag.empty()) return 0;
        uint32_t top = mag.back();
        int b = 32 * ((int)mag.size() - 1);
        while (top) { b++; top >>= 1; }
        return b;
    }
    bool isZero() const { return sign == 0; }
    void norm()
    {
        while (!mag.empty() && mag.back() == 0) mag.pop_back();
        if (mag.empty()) sign = 0;
    }
    static BigInt zero() { return BigInt(); }
    static BigInt fromLL(long long v)
    {
        BigInt r;
        if (v == 0) return r;
        r.sign = (v < 0) ? -1 : 1;
        unsigned long long u = (v < 0) ? (0ULL - (unsigned long long)v) : (unsigned long long)v;
        while (u) { r.mag.push_back((uint32_t)(u & 0xFFFFFFFFu)); u >>= 32; }
        return r;
    }
    // 能塞进 long long 就塞，塞不进返回 false
    bool toLL(long long &out) const
    {
        if (sign == 0) { out = 0; return true; }
        if (mag.size() > 2) return false;
        unsigned long long u = mag[0];
        if (mag.size() > 1) u |= ((unsigned long long)mag[1]) << 32;
        if (sign > 0)
        {
            if (u > 0x7FFFFFFFFFFFFFFFULL) return false;
            out = (long long)u;
            return true;
        }
        if (u > 0x8000000000000000ULL) return false;
        out = (long long)(0ULL - u);
        return true;
    }
    std::string str() const
    {
        if (sign == 0) return "0";
        std::vector<uint32_t> t = mag;
        std::vector<uint32_t> parts;          // 低位段在前，每段 9 个十进制位
        const uint32_t BASE = 1000000000u;
        while (!t.empty())
        {
            unsigned long long rem = 0;
            for (int i = (int)t.size() - 1; i >= 0; i--)
            {
                unsigned long long cur = (rem << 32) | t[i];
                t[i] = (uint32_t)(cur / BASE);
                rem = cur % BASE;
            }
            while (!t.empty() && t.back() == 0) t.pop_back();
            parts.push_back((uint32_t)rem);
        }
        std::string out;
        char buf[16];
        snprintf(buf, sizeof(buf), "%u", parts.back());      // 最高段不补零
        out += buf;
        for (int i = (int)parts.size() - 2; i >= 0; i--)
        {
            snprintf(buf, sizeof(buf), "%09u", parts[i]);
            out += buf;
        }
        if (sign < 0) return "-" + out;
        return out;
    }
    static BigInt parse(const std::string &s, int base = 10)
    {
        BigInt r;
        size_t i = 0;
        bool neg = false;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) { neg = (s[i] == '-'); i++; }
        if (base == 10 && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X'))
        {
            base = 16;
            i += 2;
        }
        else if (base == 10 && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'b' || s[i + 1] == 'B'))
        {
            base = 2;
            i += 2;
        }
        else if (base == 10 && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'o' || s[i + 1] == 'O'))
        {
            base = 8;
            i += 2;
        }
        for (; i < s.size(); i++)
        {
            int d;
            if (isdigit((unsigned char)s[i])) d = s[i] - '0';
            else if (isalpha((unsigned char)s[i])) d = tolower((unsigned char)s[i]) - 'a' + 10;
            else break;
            if (d < 0 || d >= base) break;
            r = mulSmallAdd(r, (uint32_t)base, (uint32_t)d);
        }
        if (neg && r.sign) r.sign = -1;
        return r;
    }
    // r = r * m + a（m、a 都是小整数，用来做十进制/十六进制累乘）
    static BigInt mulSmallAdd(const BigInt &r, uint32_t m, uint32_t a)
    {
        BigInt out;
        out.sign = r.sign;
        out.mag = r.mag;
        unsigned long long carry = a;
        for (size_t i = 0; i < out.mag.size() || carry; i++)
        {
            if (i == out.mag.size()) out.mag.push_back(0);
            unsigned long long cur = (unsigned long long)out.mag[i] * m + carry;
            out.mag[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        if (out.sign == 0 && a != 0) out.sign = 1;
        out.norm();
        return out;
    }
    static int cmpMag(const BigInt &a, const BigInt &b)
    {
        if (a.mag.size() != b.mag.size()) return a.mag.size() < b.mag.size() ? -1 : 1;
        for (int i = (int)a.mag.size() - 1; i >= 0; i--)
            if (a.mag[i] != b.mag[i]) return a.mag[i] < b.mag[i] ? -1 : 1;
        return 0;
    }
    static int cmp(const BigInt &a, const BigInt &b)
    {
        if (a.sign != b.sign) return a.sign < b.sign ? -1 : 1;
        if (a.sign == 0) return 0;
        int c = cmpMag(a, b);
        return (a.sign > 0) ? c : -c;
    }
    static BigInt addMag(const BigInt &a, const BigInt &b)
    {
        BigInt out;
        out.sign = 1;
        const size_t n = std::max(a.mag.size(), b.mag.size());
        out.mag.resize(n + 1, 0);
        unsigned long long carry = 0;
        for (size_t i = 0; i < n; i++)
        {
            unsigned long long cur = carry;
            if (i < a.mag.size()) cur += a.mag[i];
            if (i < b.mag.size()) cur += b.mag[i];
            out.mag[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        out.mag[n] = (uint32_t)carry;
        out.norm();
        return out;
    }
    // |a| - |b|，要求 |a| >= |b|
    static BigInt subMag(const BigInt &a, const BigInt &b)
    {
        BigInt out;
        out.sign = 1;
        out.mag.resize(a.mag.size(), 0);
        long long borrow = 0;
        for (size_t i = 0; i < a.mag.size(); i++)
        {
            long long cur = (long long)a.mag[i] - borrow - (i < b.mag.size() ? (long long)b.mag[i] : 0);
            if (cur < 0) { cur += 4294967296LL; borrow = 1; }
            else borrow = 0;
            out.mag[i] = (uint32_t)cur;
        }
        out.norm();
        return out;
    }
    static BigInt add(const BigInt &a, const BigInt &b)
    {
        if (a.sign == 0) return b;
        if (b.sign == 0) return a;
        if (a.sign == b.sign)
        {
            BigInt r = addMag(a, b);
            r.sign = a.sign;
            return r;
        }
        int c = cmpMag(a, b);
        if (c == 0) return BigInt();
        BigInt r = (c > 0) ? subMag(a, b) : subMag(b, a);
        r.sign = (c > 0) ? a.sign : b.sign;
        return r;
    }
    static BigInt neg(const BigInt &a)
    {
        BigInt r = a;
        r.sign = -r.sign;
        return r;
    }
    static BigInt sub(const BigInt &a, const BigInt &b) { return add(a, neg(b)); }
    static BigInt mul(const BigInt &a, const BigInt &b)
    {
        BigInt out;
        if (a.sign == 0 || b.sign == 0) return out;
        out.sign = a.sign * b.sign;
        out.mag.assign(a.mag.size() + b.mag.size() + 1, 0);
        for (size_t i = 0; i < a.mag.size(); i++)
        {
            unsigned long long carry = 0;
            for (size_t j = 0; j < b.mag.size(); j++)
            {
                unsigned long long cur = (unsigned long long)a.mag[i] * b.mag[j] + out.mag[i + j] + carry;
                out.mag[i + j] = (uint32_t)(cur & 0xFFFFFFFFu);
                carry = cur >> 32;
            }
            size_t k = i + b.mag.size();
            while (carry)
            {
                unsigned long long cur = (unsigned long long)out.mag[k] + carry;
                out.mag[k] = (uint32_t)(cur & 0xFFFFFFFFu);
                carry = cur >> 32;
                k++;
            }
        }
        out.norm();
        return out;
    }
    static BigInt shlBits(const BigInt &a, long long n)
    {
        if (a.sign == 0 || n == 0) return a;
        BigInt out;
        out.sign = a.sign;
        long long limbShift = n / 32, bitShift = n % 32;
        out.mag.assign(a.mag.size() + (size_t)limbShift + 1, 0);
        for (size_t i = 0; i < a.mag.size(); i++)
        {
            unsigned long long v = (unsigned long long)a.mag[i] << bitShift;
            out.mag[i + limbShift] |= (uint32_t)(v & 0xFFFFFFFFu);
            out.mag[i + limbShift + 1] |= (uint32_t)(v >> 32);
        }
        out.norm();
        return out;
    }
    // 算术右移（向负无穷），与 Python 的 >> 一致
    static BigInt shrBits(const BigInt &a, long long n)
    {
        if (a.sign == 0 || n == 0) return a;
        if (a.sign > 0)
        {
            BigInt out;
            out.sign = 1;
            long long limbShift = n / 32, bitShift = n % 32;
            if ((size_t)limbShift >= a.mag.size()) return BigInt();
            out.mag.assign(a.mag.size() - (size_t)limbShift, 0);
            for (size_t i = 0; i + (size_t)limbShift < a.mag.size(); i++)
            {
                unsigned long long v = a.mag[i + (size_t)limbShift] >> bitShift;
                if (bitShift && i + (size_t)limbShift + 1 < a.mag.size())
                    v |= ((unsigned long long)a.mag[i + (size_t)limbShift + 1]) << (32 - bitShift);
                out.mag[i] = (uint32_t)(v & 0xFFFFFFFFu);
            }
            out.norm();
            return out;
        }
        // 负数：floor(a / 2^n) = -ceil(|a| / 2^n)
        BigInt m = BigInt::neg(a);
        BigInt q = shrBits(m, n);
        bool exact = true;
        {   // 检查低 n 位是不是全 0
            long long limbShift = n / 32, bitShift = n % 32;
            for (long long i = 0; i < limbShift && (size_t)i < m.mag.size(); i++)
                if (m.mag[(size_t)i]) { exact = false; break; }
            if (exact && bitShift && (size_t)limbShift < m.mag.size())
                if (m.mag[(size_t)limbShift] & ((1u << bitShift) - 1)) exact = false;
        }
        if (!exact) q = add(q, fromLL(1));
        return neg(q);
    }
    // 截断除法（向零），返回商，余数给 rem；b 不能是 0
    static BigInt divMod(const BigInt &a, const BigInt &b, BigInt &rem)
    {
        BigInt q;
        rem = BigInt();
        if (b.sign == 0) return q;
        if (cmpMag(a, b) < 0) { rem = a; return q; }
        q.sign = a.sign * b.sign;
        q.mag.assign(a.mag.size(), 0);
        BigInt bb = b;
        bb.sign = 1;
        BigInt cur;      // 当前余数
        cur.sign = 0;
        for (int i = a.bits() - 1; i >= 0; i--)
        {
            cur = shlBits(cur, 1);
            if (a.mag[(size_t)(i / 32)] & (1u << (i % 32)))
            {
                if (cur.sign == 0) { cur.sign = 1; cur.mag.assign(1, 1); }
                else cur.mag[0] |= 1u;
            }
            if (cmpMag(cur, bb) >= 0)
            {
                cur = subMag(cur, bb);
                q.mag[(size_t)(i / 32)] |= (1u << (i % 32));
            }
        }
        q.norm();
        rem = cur;
        rem.sign = cur.sign ? a.sign : 0;
        return q;
    }
    static BigInt powLL(const BigInt &a, long long e)
    {
        BigInt r = fromLL(1), base = a;
        while (e > 0)
        {
            if (e & 1) r = mul(r, base);
            e >>= 1;
            if (e) base = mul(base, base);
        }
        return r;
    }
    // 位运算按「无限位二补码」算，和 Python 一致
    static void toTwos(const BigInt &a, std::vector<uint32_t> &out, size_t limbs)
    {
        out.assign(limbs, 0);
        for (size_t i = 0; i < a.mag.size() && i < limbs; i++) out[i] = a.mag[i];
        if (a.sign >= 0) return;
        for (size_t i = 0; i < limbs; i++) out[i] = ~out[i];
        unsigned long long carry = 1;
        for (size_t i = 0; i < limbs && carry; i++)
        {
            unsigned long long cur = (unsigned long long)out[i] + carry;
            out[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
    }
    static BigInt fromTwos(const std::vector<uint32_t> &v)
    {
        BigInt r;
        if (v.empty()) return r;
        bool negv = (v.back() & 0x80000000u) != 0;
        if (!negv)
        {
            r.mag = v;
            r.sign = 1;
            r.norm();
            return r;
        }
        std::vector<uint32_t> t = v;
        for (auto &x : t) x = ~x;
        unsigned long long carry = 1;
        for (size_t i = 0; i < t.size() && carry; i++)
        {
            unsigned long long cur = (unsigned long long)t[i] + carry;
            t[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        r.mag = t;
        r.sign = -1;
        r.norm();
        return r;
    }
    static BigInt bitOp(const BigInt &a, const BigInt &b, char op)
    {
        size_t limbs = std::max(a.mag.size(), b.mag.size()) + 1;
        std::vector<uint32_t> x, y;
        toTwos(a, x, limbs);
        toTwos(b, y, limbs);
        for (size_t i = 0; i < limbs; i++)
        {
            if (op == '&') x[i] &= y[i];
            else if (op == '|') x[i] |= y[i];
            else x[i] ^= y[i];
        }
        return fromTwos(x);
    }
    static BigInt bitNot(const BigInt &a)
    {
        // ~a = -a - 1
        return sub(neg(a), fromLL(1));
    }
};
// ---- 引用环回收（trial deletion）--------------------------------------
// 数组/字典是 shared_ptr 的引用语义，两个容器互 push 就成环，引用计数永远
// 归不了零。所有容器创建时登记到池里；gc 时用「use_count - 池内引用数」判断
// 还有没有池外持有（变量表、C++ 栈上的临时 Variant、生成器栈、指针 holder
// 都算池外持有），只有完全没有池外持有的那批才是环垃圾，清空即断开。
// 判活非常保守：只要可能还有人用，就一律保留。
struct GcPoolEntry
{
    std::weak_ptr<void> w;
    int kind = 1;              // 1 = ArrayT，2 = DictT
};

std::vector<GcPoolEntry> &gcPool();
void gcCollect();
void gcMaybeCollect();

// 每个线程一套池子与计数：worker 线程各自分配、各自回收，互不干扰。
// 池里只放本线程创建的容器；跨线程传出去的容器引用计数是原子的，
// use_count 会更大 → 判定更保守，绝不会清掉别的线程还在用的对象。
extern thread_local long long g_gcAllocCount;
extern thread_local long long g_gcThreshold;
extern thread_local long long g_gcLiveCount;      // 上一次 gc 之后判定存活的容器数

template <class T>
inline void gcReg(const std::shared_ptr<T> &sp, int kind)
{
    GcPoolEntry e;
    e.w = std::shared_ptr<void>(sp);
    e.kind = kind;
    gcPool().push_back(e);
    g_gcAllocCount++;
    gcMaybeCollect();
}

struct GenState;   // 生成器状态（惰性 yield），定义在 frames 之后
using ArrayT = std::vector<Variant>;

// 字典：底层仍是 std::map（查键快、键唯一），另外记一份插入顺序，
// 让 keys() / print / foreach / forEach 这些「用户看得见」的遍历按写入顺序走
struct DictT : std::map<std::string, Variant>
{
    std::vector<std::string> order;   // 插入顺序；删除时有对应清理
    int keyKind = 0;                  // 0 = 只有字符串键，1 = 有数字键，2 = 两种混用（泛型检查用）
    Variant &operator[](const std::string &k);
    size_t erase(const std::string &k);
    using std::map<std::string, Variant>::erase;   // 保留 erase(it) 重载
    void clear();
};

// 结构体实例：类型名 + 一组字段（字段也按 dict 存，.字段 访问和 dict 同一套代码）
// 和数组/字典一样挂着 shared_ptr：只有这样实例才进得了 GC 池，字段互相指成环
// （a.b = c; c.a = b）才回收得掉；按值存 inside variant 时环永远断不开。
struct ObjT {
    std::string type;
    DictT fields;
};

// 集合：不重复的元素，保持插入顺序。
// 底层直接复用 DictT——键是「类型名 + \x1f + 值的文本」，值是原值，
// 这样 1 和 "1"、1 和 1.0 各自独立，查重 O(log n)，遍历顺序就是加入顺序。
struct SetT : DictT { };

// 指针：指向某个变量（可选再带一串下标/键），解引用时按 frame + name 现场找，
// 不存裸地址——栈帧是 vector，随时可能重新分配
struct PtrT {
    bool isNull = true;
    int frame = -1;               // -1 = 全局 scope，>=0 = frames[frame]
    std::string name;
    std::vector<Variant> path;    // p 指向 name[path...]；空就是整个变量
    // 非空：不跟变量走，直接盯着这个值里面的 path（&this字段[i] / 方法里 &d[i] 用）
    // 容器（数组/字典/对象字段）都是共享的，所以写进去能同步回原对象
    std::shared_ptr<Variant> holder;
};

struct Variant {
    // 数组/字典挂 shared_ptr：Variant 之间一赋值就是共享同一份（引用语义），
    // 想要独立副本用 arrCopy / clone()。要拿真正的 vector/map 用 arrOf / dictOf。
    std::variant<std::monostate, long long, double, std::string,
                 std::shared_ptr<ArrayT>, std::shared_ptr<DictT>, PtrT, std::shared_ptr<ObjT>,
                 std::shared_ptr<GenState>, std::shared_ptr<BigInt>,
                 std::shared_ptr<SetT>> data;

    enum TypeTag { TAG_NULL, TAG_INT, TAG_FLOAT, TAG_CHR, TAG_STR, TAG_ARRAY, TAG_DICT, TAG_FUNC, TAG_PTR, TAG_OBJ, TAG_GEN, TAG_BIG, TAG_DEC, TAG_SET } tag;

    Variant() : data(std::monostate{}), tag(TAG_NULL) {}

    // 对象是「值语义」：拷贝一个 Variant 要拷出一份独立字段表，改副本不影响原件。
    // 底层存的是 shared_ptr（为了能进 GC 池、能回收字段环），所以这里显式再拷一份。
    // 注意：这条路只在 tag == TAG_OBJ 时走，热路径（for/while 里拷数字、字符串）
    // 只多一次整数比较，不会掉性能。
    // 复制对象时深拷一份字段表：make_shared 失败直接 terminate（noexcept 换来的
    // 是 vector 重分配一律走移动，热路径才不会因为「可能抛异常」退化成拷贝）
    void dupObj() noexcept
    {
        std::shared_ptr<ObjT> sp = std::make_shared<ObjT>(*std::get<std::shared_ptr<ObjT>>(data));
        data = sp;
        gcReg(sp, 4);
    }
    Variant(const Variant &o) noexcept
        : data(o.data), tag(o.tag), isBool(o.isBool), isTuple(o.isTuple), decScale(o.decScale)
    {
        if (tag == TAG_OBJ) dupObj();
    }
    Variant &operator=(const Variant &o) noexcept
    {
        data = o.data;
        tag = o.tag;
        isBool = o.isBool;
        isTuple = o.isTuple;
        decScale = o.decScale;
        if (tag == TAG_OBJ) dupObj();
        return *this;
    }
    Variant(Variant &&o) noexcept = default;
    Variant &operator=(Variant &&o) noexcept = default;
    Variant(long long v) : data(v), tag(TAG_INT) {}
    Variant(double v) : data(v), tag(TAG_FLOAT) {}
    Variant(char v) : data(std::string(1, v)), tag(TAG_CHR) {}   // chr 存「一个字符」
    Variant(std::string v) : data(v), tag(TAG_STR) {}
    Variant(ArrayT v) : data(std::monostate{}), tag(TAG_ARRAY)
    {
        std::shared_ptr<ArrayT> sp = std::make_shared<ArrayT>(std::move(v));
        data = sp;
        gcReg(sp, 1);
    }
    Variant(DictT v) : data(std::monostate{}), tag(TAG_DICT)
    {
        std::shared_ptr<DictT> sp = std::make_shared<DictT>(std::move(v));
        data = sp;
        gcReg(sp, 2);
    }
    Variant(PtrT v) : data(std::move(v)), tag(TAG_PTR) {}
    Variant(ObjT v) : data(std::monostate{}), tag(TAG_OBJ)
    {
        std::shared_ptr<ObjT> sp = std::make_shared<ObjT>(std::move(v));
        data = sp;
        gcReg(sp, 4);
    }
    Variant(SetT v) : data(std::monostate{}), tag(TAG_SET)
    {
        std::shared_ptr<SetT> sp = std::make_shared<SetT>(std::move(v));
        data = sp;
        gcReg(sp, 3);
    }
    Variant(std::shared_ptr<GenState> v) : data(std::move(v)), tag(TAG_GEN) {}   // 生成器（惰性 yield）
    Variant(BigInt v) : data(std::make_shared<BigInt>(std::move(v))), tag(TAG_BIG) {}

    // 数值回填：能塞回 long long 就塞回去（TAG_INT），否则留 TAG_BIG。
    // 用户看到的永远是一个 int，只是内部表示按大小切换。
    static Variant fromBig(BigInt b)
    {
        long long v;
        if (b.toLL(v)) return Variant(v);
        return Variant(b);
    }

    // 这个 int 其实是布尔：true/false 字面量、比较/逻辑运算、返回真假的那些内置函数。
    // 值仍然是 1/0（bool 就是 int 的别名，参与算术、比较都不变），只是打印成 true/false。
    bool isBool = false;

    // 这个 array 其实是元组：底层数据仍是 TAG_ARRAY 的 shared_ptr<ArrayT>，
    // 只是多一个标记，让 type() 说 tuple、打印用圆括号、写操作一律拒绝。
    // 不新开 TAG 是有意的：元组要能当数组用（下标、len、for 遍历、解构），
    // 另开一个 TAG 就得把 70 多处 TAG_ARRAY 分支全部改成「array 或 tuple」，风险远大于收益。
    bool isTuple = false;

    // 只有 TAG_DEC 用：值是 decMant / 10^decScale
    int decScale = 0;

    // 造一个布尔（int 1/0，带 bool 标记）
    static Variant makeBool(bool b)
    {
        Variant v(b ? 1LL : 0LL);
        v.isBool = true;
        return v;
    }

    // 空值
    static Variant makeNull()
    {
        Variant v;
        return v;
    }

    // 造一个 chr：可以是一个多字节字符（'中' 也是一个字符）
    static Variant makeChar(std::string s)
    {
        Variant v(s);
        v.tag = TAG_CHR;
        return v;
    }

    // 函数名当值用（传给 .map / .filter 这类要回调的地方）
    static Variant makeFunc(std::string name)
    {
        Variant v(name);
        v.tag = TAG_FUNC;
        return v;
    }

    // 空指针
    static Variant makeNullPtr()
    {
        PtrT p;
        return Variant(p);
    }

    // 字典字面量
    static Variant makeDict(DictT d)
    {
        Variant v(std::move(d));
        v.tag = TAG_DICT;
        return v;
    }

    // 共享一份已有的字典（namespace 导出表要跟 math 变量是同一个 DictT）
    static Variant makeDictShared(std::shared_ptr<DictT> p)
    {
        Variant v;
        v.data = p;
        v.tag = TAG_DICT;
        return v;
    }
};

// 数组/字典的读写口：拿到的是 shared_ptr 里那份真正的容器
inline ArrayT &arrOf(Variant &v) { return *std::get<std::shared_ptr<ArrayT>>(v.data); }
inline const ArrayT &arrOf(const Variant &v) { return *std::get<std::shared_ptr<ArrayT>>(v.data); }
inline DictT &dictOf(Variant &v) { return *std::get<std::shared_ptr<DictT>>(v.data); }
inline const DictT &dictOf(const Variant &v) { return *std::get<std::shared_ptr<DictT>>(v.data); }
inline SetT &setOf(Variant &v) { return *std::get<std::shared_ptr<SetT>>(v.data); }
inline const SetT &setOf(const Variant &v) { return *std::get<std::shared_ptr<SetT>>(v.data); }

// DictT 的插入/删除要同步维护 order（写在 Variant 完整定义之后）
inline Variant &DictT::operator[](const std::string &k)
{
    auto it = this->find(k);
    if (it != this->end()) return it->second;
    order.push_back(k);
    return std::map<std::string, Variant>::operator[](k);
}
inline size_t DictT::erase(const std::string &k)
{
    for (size_t i = 0; i < order.size(); i++)
        if (order[i] == k) { order.erase(order.begin() + i); break; }
    return std::map<std::string, Variant>::erase(k);
}
inline void DictT::clear()
{
    order.clear();
    std::map<std::string, Variant>::clear();
}

// 结构体实例在 variant 里挂 shared_ptr<ObjT>，取引用统一走这里
inline ObjT &objRef(const Variant &v) { return *std::get<std::shared_ptr<ObjT>>(v.data); }
inline ObjT &objRef(Variant *v) { return objRef(*v); }

// ---- 引用环回收的实现 -------------------------------------------------
std::vector<GcPoolEntry> &gcPool()
{
    static thread_local std::vector<GcPoolEntry> pool;
    return pool;
}
thread_local long long g_gcAllocCount = 0;
thread_local long long g_gcThreshold = 1 << 16;
thread_local long long g_gcLiveCount = 0;

// 一个 Variant 里直接握着哪些容器（只取裸指针，绝不拷贝 shared_ptr）
static void gcChildPtrs(const Variant &v, std::vector<const void *> &out)
{
    if (v.tag == Variant::TAG_ARRAY)
        out.push_back(std::get<std::shared_ptr<ArrayT>>(v.data).get());
    else if (v.tag == Variant::TAG_DICT)
        out.push_back(std::get<std::shared_ptr<DictT>>(v.data).get());
    else if (v.tag == Variant::TAG_OBJ)
        out.push_back(std::get<std::shared_ptr<ObjT>>(v.data).get());
    else if (v.tag == Variant::TAG_PTR)
    {
        const PtrT &p = std::get<PtrT>(v.data);
        if (p.holder) gcChildPtrs(*p.holder, out);
    }
}

void gcCollect()
{
    auto &pool = gcPool();
    size_t w = 0;
    for (size_t i = 0; i < pool.size(); i++)
        if (!pool[i].w.expired())
        {
            if (w != i) pool[w] = pool[i];
            w++;
        }
    pool.resize(w);
    if (pool.empty())
    {
        g_gcAllocCount = 0;
        g_gcThreshold = 1 << 16;
        return;
    }

    std::vector<std::shared_ptr<void>> holds(pool.size());
    std::unordered_map<const void *, size_t> idx;
    idx.reserve(pool.size() * 2);
    std::vector<long long> ext(pool.size());
    for (size_t i = 0; i < pool.size(); i++)
    {
        holds[i] = pool[i].w.lock();
        idx[holds[i].get()] = i;
        ext[i] = (long long)holds[i].use_count() - 1;   // 减掉 holds 自己这一份
    }

    std::vector<const void *> kids;
    for (size_t i = 0; i < pool.size(); i++)
    {
        kids.clear();
        if (pool[i].kind == 1)
        {
            ArrayT &a = *static_cast<ArrayT *>(holds[i].get());
            for (auto &x : a) gcChildPtrs(x, kids);
        }
        else if (pool[i].kind == 3)
        {
            SetT &s = *static_cast<SetT *>(holds[i].get());
            for (auto &kv : s) gcChildPtrs(kv.second, kids);
        }
        else if (pool[i].kind == 4)
        {
            ObjT &o = *static_cast<ObjT *>(holds[i].get());
            for (auto &kv : o.fields) gcChildPtrs(kv.second, kids);
        }
        else
        {
            DictT &d = *static_cast<DictT *>(holds[i].get());
            for (auto &kv : d) gcChildPtrs(kv.second, kids);
        }
        for (auto *k : kids)
        {
            auto it = idx.find(k);
            if (it != idx.end()) ext[it->second]--;
        }
    }

    std::vector<char> live(pool.size(), 0);
    std::vector<size_t> stk;
    for (size_t i = 0; i < pool.size(); i++)
        if (ext[i] > 0)
        {
            live[i] = 1;
            stk.push_back(i);
        }
    while (!stk.empty())
    {
        size_t i = stk.back();
        stk.pop_back();
        kids.clear();
        if (pool[i].kind == 1)
        {
            ArrayT &a = *static_cast<ArrayT *>(holds[i].get());
            for (auto &x : a) gcChildPtrs(x, kids);
        }
        else if (pool[i].kind == 3)
        {
            SetT &s = *static_cast<SetT *>(holds[i].get());
            for (auto &kv : s) gcChildPtrs(kv.second, kids);
        }
        else if (pool[i].kind == 4)
        {
            ObjT &o = *static_cast<ObjT *>(holds[i].get());
            for (auto &kv : o.fields) gcChildPtrs(kv.second, kids);
        }
        else
        {
            DictT &d = *static_cast<DictT *>(holds[i].get());
            for (auto &kv : d) gcChildPtrs(kv.second, kids);
        }
        for (auto *k : kids)
        {
            auto it = idx.find(k);
            if (it != idx.end() && !live[it->second])
            {
                live[it->second] = 1;
                stk.push_back(it->second);
            }
        }
    }

    long long freed = 0;
    long long alive = 0;
    for (size_t i = 0; i < pool.size(); i++)
        if (!live[i])
        {
            freed++;
            if (pool[i].kind == 1) static_cast<ArrayT *>(holds[i].get())->clear();
            else if (pool[i].kind == 3) static_cast<SetT *>(holds[i].get())->clear();
            else if (pool[i].kind == 4) static_cast<ObjT *>(holds[i].get())->fields.clear();
            else static_cast<DictT *>(holds[i].get())->clear();
        }
        else alive++;
    g_gcLiveCount = alive;
    g_gcAllocCount = 0;
    g_gcThreshold = std::max<long long>(alive * 2, 4096);
}

void gcMaybeCollect()
{
    if (g_gcAllocCount >= g_gcThreshold) gcCollect();
}

// 按插入顺序拿键；order 里可能残留已被 map 丢掉的键（理论上不会），顺手跳过
inline std::vector<std::string> dictKeysOrdered(const DictT &d)
{
    std::vector<std::string> out;
    out.reserve(d.order.size());
    for (auto &k : d.order)
        if (d.find(k) != d.end()) out.push_back(k);
    if (out.size() != d.size())   // 兜底：没登记过的键（老数据/直接 insert）按 map 序补上
    {
        for (auto &kv : d)
        {
            bool seen = false;
            for (auto &k : out) if (k == kv.first) { seen = true; break; }
            if (!seen) out.push_back(kv.first);
        }
    }
    return out;
}

// 显式要一份独立副本（clone / 浅拷贝语义的地方用）
inline ArrayT arrCopy(const Variant &v) { return arrOf(v); }
inline DictT dictCopy(const Variant &v) { return dictOf(v); }

// ---------- yield：函数内的值收集器 ----------
// EasyScript 没有真协程，yield 走「收集式」：每次 yield 把值攒进当前调用的缓冲区，
// 函数结束时如果攒到了东西，就整体当成返回值（数组）交出去；没 yield 过就照常返回。
static std::vector<std::vector<Variant> *> g_yieldStack;
struct YieldScope
{
    std::vector<Variant> buf;
    YieldScope() { g_yieldStack.push_back(&buf); }
    ~YieldScope() { g_yieldStack.pop_back(); }
    YieldScope(const YieldScope &) = delete;
    YieldScope &operator=(const YieldScope &) = delete;
};
inline Variant yieldResult(const Variant &ret, const std::vector<Variant> &buf)
{
    if (buf.empty()) return ret;
    return Variant(buf);
}

// 深拷贝：连里层的数组/字典/对象一起复制一份新的。
// 用在「每次都该是全新初值」的地方：字段默认值（`array items = {}` 不能所有实例共用一份）
Variant deepCopy(const Variant &v);
Variant deepCopy(const Variant &v)
{
    if (v.tag == Variant::TAG_ARRAY)
    {
        ArrayT out;
        const ArrayT &src = arrOf(v);
        out.reserve(src.size());
        for (size_t i = 0; i < src.size(); i++) out.push_back(deepCopy(src[i]));
        return Variant(std::move(out));
    }
    if (v.tag == Variant::TAG_DICT)
    {
        DictT out;
        const DictT &src = dictOf(v);
        for (auto &k : dictKeysOrdered(src))
        {
            auto it = src.find(k);
            if (it != src.end()) out[k] = deepCopy(it->second);
        }
        return Variant(std::move(out));
    }
    if (v.tag == Variant::TAG_OBJ)
    {
        ObjT o = objRef(v);
        for (auto &kv : o.fields) kv.second = deepCopy(kv.second);
        return Variant(std::move(o));
    }
    return v;   // 数字/字符/字符串/指针/函数名：值拷贝就够了
}

struct Var {
    std::string name;
    Variant val;
    bool isConst = false;      // const 声明：赋值时报错
    bool loopLocal = false;    // 顶层循环体里声明的变量：闭包也按值捕获一份
    // 被闭包引用捕获过的变量会搬到堆上（盒子），之后所有读写都走盒子，
    // 这样闭包和外层看到的是同一份；没被捕获的变量 box 为空，行为跟以前一样
    std::shared_ptr<Variant> box;
};

inline Variant *varSlot(Var &v) { return v.box ? &*v.box : &v.val; }
inline Variant &varValue(Var &v) { return v.box ? *v.box : v.val; }
inline const Variant &varValue(const Var &v) { return v.box ? *v.box : v.val; }
inline void varAssign(Var &v, Variant x) { if (v.box) *v.box = std::move(x); else v.val = std::move(x); }

// 新建变量一律住进盒子：闭包捕获时直接把盒子共享出去，
// 不会出现「捕获瞬间搬家、别人手上的指针突然失效」这种问题
inline Var makeVar(const std::string &name, Variant v, bool isConst = false, bool loopLocal = false)
{
    Var x;
    x.name = name;
    x.isConst = isConst;
    x.loopLocal = loopLocal;
    x.box = std::make_shared<Variant>(std::move(v));
    return x;
}

// 顶层作用域（frames 为空时变量就住这儿）。
// 必须是 thread_local：worker 是真线程，共享同一个 vector 的话，两边同时 push_back
// （扩容搬内存）或同时给同一个 Var 的 box 赋值，就是 Windows 上的 0xC0000374 堆损坏。
// worker 启动时会拿到父线程这份表的克隆（每个 Var 各带独立 box），之后各写各的。
thread_local TlsVec<std::vector<Var>> scope;

// ---------- defer：函数出口统一执行（后写的先执行）----------
thread_local TlsVec<std::vector<std::vector<std::vector<Token>>>> g_deferFrames;
thread_local std::vector<std::vector<Token>> *g_curDefers = nullptr;   // 正在录制的函数的 defer 列表

// 当前是否处于「真正要执行」的分支：if/elif/else 里没命中的分支只解析不执行
thread_local bool g_exec = true;

// 粘性版：while / repeat 的循环体是「先整段扫一遍只录 token，再回放执行」，
// 扫的这遍 g_exec 也是 false。但用户函数一旦被调用，callFuncByName 会把 g_exec
// 置回 true，于是函数里的 tcpConnect / writeFile 之类副作用会真跑一次（结果被丢掉，
// 表现为「循环里的网络/文件操作执行了两遍」）。g_recOnly 在整个录制期间恒为 true，
// 用它拦住副作用内置和有副作用的用户函数调用。
thread_local bool g_recOnly = false;

// --check：只查语法。这个模式下 import 也要跟着展开，被导入模块的语法错才算查得出来
bool g_checkMode = false;

// --check 下变量一个都没真正声明，未定义的名字只能给占位值（int 0）。这时候再按「值必须是数组/字典」
// 去校验就是瞎报：推导式迭代、... 展开都会误报。求值前清掉、求值后看这次有没有碰到未知名字，
// 碰到了就跳过形状校验（真字面量给错类型照样报）。
bool g_checkUnknown = false;

// match 臂块体：块内最后一条「表达式语句」的值就是块的值（非空指针时每解析一条就记一次）
Variant *g_blockValPtr = nullptr;
thread_local bool g_blockHasVal = false;

// 控制流信号：break / continue / return / goto 一路往上冒，由最近的循环 / switch / 函数 / 标签所在块消费
enum FlowState { FLOW_NORMAL, FLOW_BREAK, FLOW_CONTINUE, FLOW_RETURN, FLOW_GOTO };
thread_local FlowState g_flow = FLOW_NORMAL;
thread_local int g_loopDepth = 0;     // 判断 break/continue 是不是在循环里
thread_local int g_switchDepth = 0;   // switch 里也允许 break
thread_local int g_funcDepth = 0;     // 判断 return 是不是在函数里
thread_local bool g_curRetVoid = false;   // 当前正在执行的函数声明成 -> void：里面 return 值算错
thread_local Variant g_retVal(0LL);   // return 带回来的值
thread_local bool g_voidCall = false; // 刚执行的是「没有返回值的函数调用」，表达式语句就别打印它的 0 了
thread_local bool g_methodCall = false; // 刚执行的是 a.push(x) 这类方法调用，语句里不打印返回值

// 标签：name: while ... / break name
thread_local std::string g_pendingLabel;   // 下一个循环要用的标签
thread_local std::string g_breakLabel;     // 带标签的 break/continue 想跳去哪
thread_local bool g_fallThrough = false;   // switch 里刚执行了 fallthrough

// ---------- 函数表 ----------
// static 局部变量：跨调用保持；键 = 函数名 + "::" + 变量名
struct StaticVar {
    std::string name;
    std::string key;
    TokenType type = TOK_IDENT;
    std::vector<Token> defToks;
};
std::map<std::string, Variant> g_funcStatics;
std::vector<StaticVar> *g_curStatics = nullptr;   // 正在录制的函数的 static 列表

struct FuncDef {
    std::string name;
    std::vector<std::pair<TokenType, std::string>> params;   // (声明的类型, 参数名)
    std::vector<bool> byRef;                                 // 该参数是不是「引用参数」（int &v）
    std::vector<bool> hasDefault;                            // 该参数有没有默认值
    std::vector<Variant> defaults;                           // 默认值（没默认值时占位）
    std::vector<std::vector<Token>> defaultToks;             // 默认值表达式 token（调用时求值，能引用前参）
    std::vector<std::string> paramNames;                     // 形参名（命名实参重排用）
    TokenType retType = TOK_IDENT;                           // -> 后面写的类型；IDENT = 没写
    std::string retTypeName;                                 // -> 写的是类名时（-> Point）
    std::vector<std::string> retFuncParams;                  // -> func(int, str) -> bool：签名的参数类型
    std::string retFuncRet;                                  // -> func(...) -> bool：签名的返回类型
    bool hasRetFuncSig = false;                              // 写了带签名的 -> func(...) 才检查
    std::vector<Token> body;                                 // 函数体 token，调用时重放
    std::shared_ptr<DictT> modScope;                         // import 的模块函数：模块顶层变量（只读兜底）
    std::string modKey;                                      // 定义它的模块 key（空 = 主脚本）：类可见性检查用
    bool varargs = false;                                    // 最后一个参数是 ...xs，收成数组
    DictT captured;                                          // lambda 定义时抓到的外层变量（值捕获）
    std::map<std::string, std::shared_ptr<Variant>> capBox;  // 引用捕获：盒子和外层变量共用
    std::vector<std::vector<Token>> defers;                  // defer { ... } 的块（函数出口倒序执行）
    std::vector<StaticVar> statics;                          // static 局部变量
    std::vector<std::string> typeParams;                     // func f<T, U>：泛型参数名（实参一致性检查用）
    std::map<std::string, std::vector<std::string>> typeCons;  // T: int|float|str：类型参数的白名单约束（空 = 不限）
    std::vector<char> paramNullable;                         // int? x：允许实参是 null，跳过参数类型转换
    bool retNullable = false;                                // -> int?：返回值是 null 就原样保留，不转成 0
    std::vector<std::string> paramTypeName;                  // 形参类型描述："T" / "array<T>" / "int" / ""（没写）
    bool hasYield = false;                                   // 函数体里有 yield：调用时只造生成器，不执行
    bool memo = false;                                       // @memo：按实参缓存返回值
    bool isAsync = false;                                    // async func：调用时丢到子进程真并行跑，返回任务句柄
};
// @memo 装饰器：下一个 func 定义要带缓存
bool g_memoNext = false;
bool g_asyncNext = false;  // async func：下一个定义是异步函数
bool g_deprNext = false;   // @deprecated：定义时打一行警告
// @memo 函数的返回值缓存：函数名 → (实参拼出的 key → 返回值)
// 每线程一份：worker 并发调 memo 函数时互不踩 map；纯函数缓存，各算各的结果一样。
thread_local std::map<std::string, std::map<std::string, Variant>> g_memoCache;
// 单个函数的缓存条目上限：到顶整批清空，内存不会无界增长
static const size_t kMemoMax = 4096;
// @deprecated 的函数名集合（定义时登记，调用点静态提醒一次）
std::set<std::string> g_deprFuncs;
std::set<std::string> g_deprWarned;
// 当前正在执行的脚本路径（async 子进程要用同一个文件重跑）
std::string g_scriptFile;
// 浏览器 playground（wasm）：脚本源码不来自文件，由导出的 esc_run 直接塞进来
#ifdef ESC_WASM
const char *g_wasmSrc = nullptr;
#endif
// deque 而不是 vector：扩容不搬已有元素，调用点可以放心拿着 FuncDef 的引用
std::deque<FuncDef> funcs;

// 泛型单态化的实例表：同一 (模板, 类型绑定) 只特化一次，之后反复调用直接复用这份
std::deque<FuncDef> g_specInsts;
std::map<std::string, size_t> g_specIndexOf;

// -> func(int, str) -> bool 的返回值检查：必须是函数值，参数个数要能对得上。
// 参数类型只做展示（值是 Variant），不强制转换。
static bool checkRetFuncSig(const Variant &ret, const std::vector<std::string> &sig, const std::string &nm)
{
    if (ret.tag != Variant::TAG_FUNC)
    {
        perr("%s declared as -> func(...) but returned a non-func value\n", nm.c_str());
        return false;
    }
    const std::string &fn = std::get<std::string>(ret.data);
    const FuncDef *fd = nullptr;
    for (auto &f : funcs)
        if (f.name == fn) { fd = &f; break; }
    if (!fd) return true;    // 绑定方法 / 闭包名字对不上：只确认是函数值就够了
    bool wantEllipsis = !sig.empty() && sig.back() == "...";
    size_t have = fd->params.size() - (fd->varargs ? 1 : 0);
    if (wantEllipsis)
    {
        if (!fd->varargs && have < sig.size() - 1)
        {
            perr("%s declared as -> func(%d+ param(s)) but returned a func taking %d\n", nm.c_str(), (int)(sig.size() - 1), (int)have);
            return false;
        }
        return true;
    }
    if (fd->varargs || have != sig.size())
    {
        perr("%s declared as -> func with %d param(s) but returned a func taking %d\n", nm.c_str(), (int)sig.size(), (int)have);
        return false;
    }
    return true;
}

// 正在解析的模块 key（空 = 顶层脚本）；模块里的函数按 "key#名字" 注册，避免跨模块同名覆盖
std::string g_curModKey;

// ---------- export ----------
// 模块里写了 export 的名字记在这里；import 时只暴露这些名字。
// 一个模块完全没写 export 时按老规矩全部公开，所以现有 lib\*.esc 不受影响。
bool g_exportNext = false;
std::map<std::string, std::set<std::string>> g_moduleExports;

// 当前刚定义的名字要不要算作导出（export 只能修饰顶层语句）
static void noteExportName(const std::string &name)
{
    if (!g_exportNext) return;
    g_exportNext = false;
    if (name.empty() || g_curModKey.empty()) return;   // 主脚本里的 export 只是写法，不影响任何东西
    g_moduleExports[g_curModKey].insert(name);
}

// 这个模块有没有写 export（没写 = 全部公开）
static bool moduleHasExports(const std::string &key)
{
    auto it = g_moduleExports.find(key);
    return it != g_moduleExports.end() && !it->second.empty();
}

static bool moduleExportsName(const std::string &key, const std::string &name)
{
    auto it = g_moduleExports.find(key);
    return it != g_moduleExports.end() && it->second.count(name) > 0;
}

// ---------- 结构体 / 类 表 ----------
// 一个方法：和 FuncDef 的结构一样，只是不注册进全局 funcs，而是挂在类上
struct MethodDef {
    std::string name;
    std::vector<std::pair<TokenType, std::string>> params;   // (声明的类型, 参数名)
    std::vector<std::string> paramTypeName;                  // 参数声明的类型描述（T / array<T> / int）：泛型实例化用
    std::vector<bool> byRef;                                 // 引用参数
    bool isPrivate = false;                                  // private func：类外不能调
    bool isStatic = false;                                   // static func：C.make() 直接调
    bool isGetter = false;                                   // func get y()：读 o.y 时调用
    bool isSetter = false;                                   // func set y(v)：写 o.y = v 时调用
    bool isAbstract = false;                                 // 抽象方法：只有签名没有体
    std::vector<bool> hasDefault;
    std::vector<Variant> defaults;
    std::vector<std::vector<Token>> defaultToks;
    TokenType retType = TOK_IDENT;                           // -> 后面写的类型；IDENT = 没写
    std::string retTypeName;                                 // -> 写的是类名时（-> Point）
    std::vector<std::string> retFuncParams;                  // -> func(int) -> bool：签名的参数类型
    std::string retFuncRet;                                  // -> func(...) -> bool：签名的返回类型
    bool hasRetFuncSig = false;                              // 写了带签名的 -> func(...) 才检查
    bool hasYield = false;                                   // 方法体里有 yield：调用时只造生成器
    std::vector<Token> body;                                 // 方法体 token，调用时重放
    std::vector<std::string> typeParams;                     // func map<T>(...)：方法级泛型参数名
    std::map<std::string, std::vector<std::string>> typeCons;  // T: int|float：方法级类型参数约束
    std::vector<char> paramNullable;                         // int? x：允许实参是 null
    bool retNullable = false;                                // -> int?：null 原样返回
    std::vector<std::vector<Token>> defers;                  // defer 块
    std::vector<StaticVar> statics;                          // static 局部变量
};

struct StructDef {
    std::string name;
    std::string base;                                        // class Dog : Animal 的 Animal（= bases[0]）
    std::vector<std::string> bases;                          // 多继承：class C : A, B 的 {A, B}
    bool isClass = false;
    bool isAbstract = false;                                 // abstract class：不能 new
    bool isInterface = false;                                // interface：只能被实现
    std::vector<std::pair<std::string, TokenType>> fields;   // (字段名, 字段类型)
    std::vector<std::string> fieldTypeNames;                 // 字段声明里写的类型（T / array<T> / Point）：泛型实例化要用
    std::vector<std::string> typeParams;                     // class Box<T>：模板的类型参数名；空 = 普通类
    std::map<std::string, std::vector<std::string>> typeCons;  // T: int|float：模板类型参数约束（空 = 不限）
    std::vector<bool> fieldPrivate;                          // private/protected 字段
    std::vector<bool> fieldStatic;                           // static 字段（所有实例共享）
    std::vector<bool> fieldHasDefault;                       // 字段有没有写 = 默认值
    std::vector<bool> fieldNullable;                         // int? n：字段可以是 null，构造时不转成 0
    std::vector<Variant> fieldDefaults;
    std::vector<MethodDef> methods;
    std::string modKey;                                      // 定义它的模块 key（空 = 主脚本）
};
std::vector<StructDef> structs;

// ---------- 异常值 ----------
// throw 的值原样存这里，catch 拿到的就是原值（dict/对象/数字都行），而不是字符串
thread_local bool g_throwHasVal = false;
thread_local Variant g_throwVal(0LL);
// 最近一次被 catch 住的异常信息（lastError() 用）
thread_local std::string g_lastErrType;
thread_local std::string g_lastErrMsg;
thread_local std::string g_lastErrStack;
thread_local int g_lastErrLine = 0;

// 值的类型名（异常匹配 / lastError().type 用）
std::string variantTypeName(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return "int";
        case Variant::TAG_BIG: return "int";   // 大整数在语言里还是 int
        case Variant::TAG_FLOAT: return "float";
        case Variant::TAG_STR: return "str";
        case Variant::TAG_CHR: return "chr";
        case Variant::TAG_ARRAY: return v.isTuple ? "tuple" : "array";
        case Variant::TAG_DICT: return "dict";
        case Variant::TAG_SET: return "set";
        case Variant::TAG_PTR: return "ptr";
        case Variant::TAG_FUNC: return "func";
        case Variant::TAG_NULL: return "null";
        case Variant::TAG_OBJ: return objRef(v).type;
        case Variant::TAG_GEN: return "gen";
        case Variant::TAG_DEC: return "decimal";
    }
    return "?";
}

// ---------- 泛型实参一致性检查 ----------
// func f<T>(T a, T b) / func g<T>(array<T> xs)：同一次调用里同一个 T 收到的
// 实参类型必须一致（int 和 float 都算 num，null 当通配不参与绑定）。
// 返回空串 = 没问题，否则给出人话描述。
static std::string genericKind(const Variant &v)
{
    std::string t = variantTypeName(v);
    if (t == "int" || t == "float") return "num";
    return t;
}

static std::string genericKindOfName(const std::string &t)
{
    if (t == "int" || t == "float") return "num";
    return t;
}

// 泛型类型绑定表：模板一般就 1~2 个类型参数，用固定小数组线性查找就够了。
// 泛型调用是热路径（每次调用都要推断一次），这里刻意不用 std::map —— 省掉节点分配和析构。
// 参数超过 CAP 个的模板（基本不存在）直接标 overflow，整次调用退化成动态版，不做单态化。
struct TypeBind
{
    static const size_t CAP = 6;
    std::pair<std::string, std::string> kv[CAP];
    size_t n = 0;
    bool overflow = false;

    const std::string *find(const std::string &k) const
    {
        for (size_t i = 0; i < n; i++)
            if (kv[i].first == k) return &kv[i].second;
        return nullptr;
    }
    bool has(const std::string &k) const { return find(k) != nullptr; }
    // 取槽位；没有且 create=true 就追加一个
    std::string *slot(const std::string &k, bool create)
    {
        for (size_t i = 0; i < n; i++)
            if (kv[i].first == k) return &kv[i].second;
        if (!create) return nullptr;
        if (n >= CAP) { overflow = true; return nullptr; }
        kv[n].first = k;
        kv[n].second.clear();
        return &kv[n++].second;
    }
    void put(const std::string &k, const std::string &v)
    {
        std::string *p = slot(k, true);
        if (p) *p = v;
    }
    std::string get(const std::string &k) const
    {
        const std::string *p = find(k);
        return p ? *p : std::string();
    }
};

// 文件类内建的路径参数：必须是真字符串、非空。
// 以前是裸 toStr(args[0])，writeFile(0, 0) 会把数字 0 变成文件名 "0"，
// 在当前目录留下一个叫 0 的文件（内容 "0"），事后特别难查。
static bool filePathArg(const std::vector<Variant> &args, size_t i, const char *fn, std::string &out)
{
    if (i >= args.size()) return false;
    if (args[i].tag != Variant::TAG_STR)
    {
        if (g_exec) perr("%s: path must be a string, got %s (check the argument order)\n", fn, variantTypeName(args[i]).c_str());
        return false;
    }
    out = std::get<std::string>(args[i].data);
    if (out.empty() || out.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        if (g_exec) perr("%s: path is empty\n", fn);
        return false;
    }
    return true;
}

static std::string inferGenericArgsCore(const std::vector<std::string> &typeParams,
                                        const std::vector<std::pair<TokenType, std::string>> &params,
                                        const std::vector<std::string> &paramTypeName,
                                        const std::vector<Variant> &args,
                                        TypeBind &bound)
{
    TypeBind at;      // T -> 第一次出现在哪个参数上
    TypeBind kinds;   // T -> 一致性比较用的粗类型（int/float 都算 num）
    std::string err;

    auto bindOne = [&](const std::string &tp, const Variant &v, const std::string &where) {
        std::string k = genericKind(v);
        if (k == "null") return;
        std::string c = variantTypeName(v);     // 具体类型（单态化要用）
        std::string *bp = bound.slot(tp, false);
        if (!bp)
        {
            bound.put(tp, c);
            at.put(tp, where);
            kinds.put(tp, k);
            return;
        }
        const std::string *kp = kinds.find(tp);
        if (!kp)                                // 调用点显式写了 <int>：拿它当基准
        {
            kinds.put(tp, genericKindOfName(*bp));
            at.put(tp, "the declared type argument");
            kp = kinds.find(tp);
        }
        if (kp && *kp != k)
        {
            if (err.empty())
                err = "generic " + tp + " was " + (kp ? *kp : std::string("?")) +
                      " (from " + at.get(tp) + "), but got " + k + " for " + where;
            return;
        }
        if (*bp != c) *bp = "num";   // int 和 float 混着来：不特化，保持动态
    };

    auto isTypeParam = [&](const std::string &nm) {
        for (auto &g : typeParams) if (nm == g) return true;
        return false;
    };

    // 拆 <a, b> 里的顶层实参（嵌套的 <> 里的逗号不算分隔）
    auto splitParts = [](const std::string &inner) {
        std::vector<std::string> parts;
        std::string cur;
        int depth = 0;
        for (char ch : inner)
        {
            if (ch == '<') { depth++; cur += ch; continue; }
            if (ch == '>') { depth--; cur += ch; continue; }
            if (ch == ',' && depth == 0) { parts.push_back(cur); cur.clear(); continue; }
            cur += ch;
        }
        if (!cur.empty()) parts.push_back(cur);
        return parts;
    };

    // 递归匹配「类型描述 vs 值」：T / array<T> / array<array<T>> / dict<str, T> 都能钻进去
    std::function<void(const std::string &, const Variant &, const std::string &)> matchTV;
    matchTV = [&](const std::string &pt, const Variant &v, const std::string &where) {
        if (pt.empty()) return;
        if (isTypeParam(pt)) { bindOne(pt, v, where); return; }
        size_t l = pt.find('<');
        if (l == std::string::npos) return;
        if (pt.empty() || pt.back() != '>') return;
        const std::string inner = pt.substr(l + 1, pt.size() - l - 2);
        const std::vector<std::string> parts = splitParts(inner);
        if (parts.empty()) return;
        if (pt.compare(0, 5, "array") == 0)
        {
            if (v.tag != Variant::TAG_ARRAY) return;
            const ArrayT &a = arrOf(v);
            for (size_t j = 0; j < a.size(); j++)
            {
                matchTV(parts[0], a[j], where + "[" + std::to_string(j) + "]");
                if (!err.empty()) return;
            }
        }
        else if (pt.compare(0, 4, "dict") == 0 && parts.size() >= 2)
        {
            if (v.tag != Variant::TAG_DICT) return;
            const DictT &d = dictOf(v);
            if (isTypeParam(parts[0]))          // K：键类型（数字键当 num，字符串键当 str）
            {
                if (d.keyKind == 2)
                {
                    if (err.empty())
                        err = where + " mixes str and num keys, so K cannot be one type";
                    return;
                }
                bindOne(parts[0], (d.keyKind == 1) ? Variant(0LL) : Variant(std::string("")),
                        where + "'s key");
                if (!err.empty()) return;
            }
            for (auto &kv : d)
            {
                matchTV(parts[1], kv.second, where + "[" + kv.first + "]");
                if (!err.empty()) return;
            }
        }
    };

    for (size_t i = 0; i < params.size() && i < args.size(); i++)
    {
        if (i >= paramTypeName.size()) break;
        const std::string &pt = paramTypeName[i];
        if (pt.empty()) continue;
        const std::string pname = params[i].second;
        matchTV(pt, args[i], pname);
        if (!err.empty()) return err;
    }
    return "";
}

// 函数版 / 方法版的包装
static std::string inferGenericArgs(const FuncDef &def, const std::vector<Variant> &args,
                                    TypeBind &bound)
{
    return inferGenericArgsCore(def.typeParams, def.params, def.paramTypeName, args, bound);
}

static std::string inferGenericArgsMethod(const MethodDef &md, const std::vector<Variant> &args,
                                          TypeBind &bound)
{
    return inferGenericArgsCore(md.typeParams, md.params, md.paramTypeName, args, bound);
}

// ---------- 泛型单态化 ----------
// 能推断出全部类型参数时，就把「T」在这一份函数副本里换成具体类型，
// 得到只为这一个调用点（这一组实参类型）服务的特化版本：
//   func first<T>(array<T> xs) -> T { T s = xs[0]; return s }
//   调 first({1,2}) 时副本变成 func first(array<int> xs) -> int { int s = xs[0]; ... }
// 值层面仍是 Variant（这是解释器，收益不是去掉动态分派），真正的收益有两条：
//   ① 函数体里 T 可以直接当类型名用（T s = xs[0]、T v）
//   ② 每个调用点各拿一份，互不影响；类型对不上时在调用点就报错
static TokenType typeKwOf(const std::string &s, bool &isClass)
{
    isClass = false;
    if (s == "int" || s == "bool") return TOK_INT;
    if (s == "float") return TOK_FLOAT;
    if (s == "str" || s == "string") return TOK_STR;
    if (s == "chr") return TOK_CHR;
    if (s == "array") return TOK_ARRAY;
    if (s == "dict") return TOK_DICT;
    if (s == "ptr") return TOK_PTR;
    isClass = true;   // 其余当类名 / 结构体名
    return TOK_IDENT;
}

static bool genericAllBound(const FuncDef &def, const TypeBind &bnd)
{
    if (bnd.overflow) return false;
    for (auto &tp : def.typeParams)
    {
        const std::string *p = bnd.find(tp);
        if (!p) return false;
        const std::string &t = *p;
        if (t.empty() || t == "num" || t == "null" || t == "func" || t == "?") return false;   // 混合数值 / 推不出：保留动态版
        bool isClass = false;
        typeKwOf(t, isClass);
        if (isClass)
        {
            bool found = false;
            for (auto &sd : structs) if (sd.name == t) { found = true; break; }
            if (!found) return false;
        }
    }
    return true;
}

bool isA(const std::string &t, const std::string &nm);

// 泛型约束校验：func f<T: int|float|str> —— 返回错误串（空 = 通过）
static std::string checkTypeCons(const std::map<std::string, std::vector<std::string>> &cons,
                                 const TypeBind &bnd)
{
    for (const auto &c : cons)
    {
        const std::string t = bnd.get(c.first);
        if (t.empty() || t == "num" || t == "null" || t == "func" || t == "?") continue;   // 推不出：留给 genericAllBound
        bool ok = false;
        std::string allowTxt;
        for (const auto &a : c.second)
        {
            if (!allowTxt.empty()) allowTxt += "|";
            allowTxt += a;
            if (a == "any") ok = true;
            else if (a == t) ok = true;
            else if (a == "int" && t == "bool") ok = true;      // bool 在这是 int 的一种
            else if (a == "float" && t == "int") ok = true;     // int 能进 float
            else if (isA(t, a)) ok = true;                       // 子类 / 实现类也算满足约束
        }
        if (!ok) return c.first + " must be " + allowTxt + ", got " + t;
    }
    return "";
}

// 类型描述串里带类型参数？`T` / `array<T>` / `dict<str, T>` 都算（按词边界找，T2 不算 T）
static bool typeDescMentionsTP(const std::string &d, const TypeBind &bnd)
{
    auto wordch = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    };
    for (size_t i = 0; i < bnd.n; i++)
    {
        const std::string &k = bnd.kv[i].first;
        size_t p = 0;
        while ((p = d.find(k, p)) != std::string::npos)
        {
            bool lb = (p == 0) || !wordch(d[p - 1]);
            size_t e = p + k.size();
            bool rb = (e >= d.size()) || !wordch(d[e]);
            if (lb && rb) return true;
            p = e;
        }
    }
    return false;
}

static std::string substTypeArgs(const std::string &desc, const TypeBind &bnd);
static TokenType tokenTypeOfDesc(const std::string &d);

// 函数/方法体里的「T 名字」是类型位置，换成具体类型；T 出现在别处（表达式、字符串）不动
static void specializeTokens(std::vector<Token> &toks, const TypeBind &bnd)
{
    for (size_t i = 0; i < toks.size(); i++)
    {
        if (toks[i].type != TOK_IDENT) continue;
        const std::string *bp = bnd.find(toks[i].strVal);
        if (!bp) continue;
        // 形状一：`T x`（声明）——后面跟名字
        bool decl = (i + 1 < toks.size() && toks[i + 1].type == TOK_IDENT);
        // 形状二：`array<T>` / `dict<str, T>`（类型实参位置）——前后夹在 < 和 > / , 之间
        bool targ = (i > 0 && toks[i - 1].type == TOK_LT &&
                     i + 1 < toks.size() &&
                     (toks[i + 1].type == TOK_GT || toks[i + 1].type == TOK_COMMA || toks[i + 1].type == TOK_SHR));
        bool targ2 = (i > 0 && (toks[i - 1].type == TOK_COMMA) &&
                      i + 1 < toks.size() &&
                      (toks[i + 1].type == TOK_GT || toks[i + 1].type == TOK_SHR));
        if (!decl && !targ && !targ2) continue;
        const std::string tn = *bp;
        bool isClass = false;
        TokenType tt = typeKwOf(tn, isClass);
        toks[i].type = tt;
        toks[i].strVal = tn;
    }
}

static void specializeFunc(FuncDef &def, const TypeBind &bnd)
{
    auto isTP = [&](const std::string &s) { return bnd.has(s); };
    for (size_t i = 0; i < def.params.size() && i < def.paramTypeName.size(); i++)
    {
        const std::string d = def.paramTypeName[i];
        if (d.empty()) continue;
        if (isTP(d))
        {
            const std::string tn = bnd.get(d);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            if (!isClass) def.params[i].first = tt;
            def.paramTypeName[i] = tn;
        }
        else if (typeDescMentionsTP(d, bnd))   // array<T> / dict<str, T>
        {
            const std::string tn = substTypeArgs(d, bnd);
            def.paramTypeName[i] = tn;
            def.params[i].first = tokenTypeOfDesc(tn);
        }
    }
    if (def.retType == TOK_IDENT && !def.retTypeName.empty())
    {
        if (isTP(def.retTypeName))
        {
            const std::string tn = bnd.get(def.retTypeName);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            def.retType = tt;
            def.retTypeName = isClass ? tn : std::string();
        }
        else if (typeDescMentionsTP(def.retTypeName, bnd))
        {
            const std::string tn = substTypeArgs(def.retTypeName, bnd);
            def.retTypeName = tn;
            def.retType = tokenTypeOfDesc(tn);
        }
    }
    // 函数体里的「T 名字」是类型位置，换成具体类型；T 出现在别处（表达式、字符串）不动
    specializeTokens(def.body, bnd);
    for (auto &d : def.defers) specializeTokens(d, bnd);
    def.typeParams.clear();   // 已经固化，别再检查一遍
}

// 泛型方法（func map<T>(T x) -> T）：和函数一样，按这个调用点的实参特化
static void specializeMethod(MethodDef &md, const TypeBind &bnd)
{
    auto isTP = [&](const std::string &s) { return bnd.has(s); };
    for (size_t i = 0; i < md.params.size() && i < md.paramTypeName.size(); i++)
    {
        const std::string d = md.paramTypeName[i];
        if (d.empty()) continue;
        if (isTP(d))
        {
            const std::string tn = bnd.get(d);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            if (!isClass) md.params[i].first = tt;
            md.paramTypeName[i] = tn;
        }
        else if (typeDescMentionsTP(d, bnd))
        {
            const std::string tn = substTypeArgs(d, bnd);
            md.paramTypeName[i] = tn;
            md.params[i].first = tokenTypeOfDesc(tn);
        }
    }
    if (!md.retTypeName.empty())
    {
        if (isTP(md.retTypeName))
        {
            const std::string tn = bnd.get(md.retTypeName);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            md.retType = tt;
            md.retTypeName = isClass ? tn : std::string();
        }
        else if (typeDescMentionsTP(md.retTypeName, bnd))
        {
            const std::string tn = substTypeArgs(md.retTypeName, bnd);
            md.retTypeName = tn;
            md.retType = tokenTypeOfDesc(tn);
        }
    }
    specializeTokens(md.body, bnd);
    for (auto &d : md.defers) specializeTokens(d, bnd);
    md.typeParams.clear();
}

// ---------- 泛型类（class Box<T>）的单态化 ----------
// 类型描述串 -> TokenType（array<int> 取 base 部分）
static TokenType tokenTypeOfDesc(const std::string &d)
{
    std::string base = d;
    size_t l = base.find('<');
    if (l != std::string::npos) base = base.substr(0, l);
    if (base == "int" || base == "bool") return TOK_INT;
    if (base == "float") return TOK_FLOAT;
    if (base == "str" || base == "string") return TOK_STR;
    if (base == "chr") return TOK_CHR;
    if (base == "array") return TOK_ARRAY;
    if (base == "dict") return TOK_DICT;
    if (base == "ptr") return TOK_PTR;
    return TOK_IDENT;
}

// 把类型描述串里的类型参数换成实参：T -> int、array<T> -> array<int>、dict<str, V> -> dict<str, int>
static std::string substTypeArgs(const std::string &desc, const TypeBind &bnd)
{
    std::string out, word;
    auto flush = [&]() {
        if (word.empty()) return;
        const std::string *p = bnd.find(word);
        out += p ? *p : word;
        word.clear();
    };
    for (char ch : desc)
    {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')
            word += ch;
        else { flush(); out += ch; }
    }
    flush();
    return out;
}

extern std::map<std::string, Variant> g_statics;   // static 字段的真身，定义在后面

// class Box<T> 的实例化：Box<int> 造一份具体类（字段/方法里的 T 都换成 int）。
// 键是 "Box<int>"：同一组实参只造一份，之后再遇到直接复用。
static StructDef *instantiateStruct(const StructDef &tmpl, const std::vector<std::string> &targs)
{
    std::string key = tmpl.name + "<";
    for (size_t i = 0; i < targs.size(); i++) key += (i ? ", " : "") + targs[i];
    key += ">";
    for (auto &s : structs)
        if (s.name == key) return &s;

    TypeBind bnd;
    for (size_t i = 0; i < tmpl.typeParams.size() && i < targs.size(); i++)
        bnd.put(tmpl.typeParams[i], targs[i]);

    // 模板约束：class Box<T: int|float> —— 实参超出白名单就报错（实例照建，错误已经记下了）
    if (g_exec && !tmpl.typeCons.empty())
    {
        std::string cerr = checkTypeCons(tmpl.typeCons, bnd);
        if (!cerr.empty()) perr("%s: %s\n", tmpl.name.c_str(), cerr.c_str());
    }

    StructDef sd = tmpl;
    sd.name = key;
    sd.typeParams.clear();

    for (size_t k = 0; k < sd.fieldTypeNames.size() && k < sd.fields.size(); k++)
    {
        std::string d = substTypeArgs(sd.fieldTypeNames[k], bnd);
        sd.fieldTypeNames[k] = d;
        sd.fields[k].second = tokenTypeOfDesc(d);
    }

    auto isTP = [&](const std::string &s) { return bnd.has(s); };
    auto fixToks = [&](std::vector<Token> &toks, const TypeBind &bb) {
        for (size_t i = 0; i + 1 < toks.size(); i++)
        {
            if (toks[i].type != TOK_IDENT) continue;
            const std::string *bp = bb.find(toks[i].strVal);
            if (!bp) continue;
            if (toks[i + 1].type != TOK_IDENT) continue;
            const std::string tn = *bp;
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            toks[i].type = tt;
            toks[i].strVal = tn;
        }
    };

    // 方法自己声明了 <T> 时，这个 T 在方法内是独立的一套：类的实参不能把它替换掉
    auto bindForMethod = [&](const MethodDef &m) {
        TypeBind mb;
        for (size_t i = 0; i < bnd.n; i++)
        {
            bool own = false;
            for (auto &tp : m.typeParams)
                if (tp == bnd.kv[i].first) { own = true; break; }
            if (!own) mb.put(bnd.kv[i].first, bnd.kv[i].second);
        }
        mb.overflow = bnd.overflow;
        return mb;
    };

    for (auto &m : sd.methods)
    {
        const TypeBind mb = bindForMethod(m);
        for (size_t k = 0; k < m.params.size() && k < m.paramTypeName.size(); k++)
        {
            const std::string d = mb.n == 0 ? m.paramTypeName[k] : substTypeArgs(m.paramTypeName[k], mb);
            m.paramTypeName[k] = d;
            m.params[k].first = tokenTypeOfDesc(d);
        }
        if (isTP(m.retTypeName))
        {
            const std::string d = mb.n == 0 ? m.retTypeName : substTypeArgs(m.retTypeName, mb);
            m.retTypeName = d;
            m.retType = tokenTypeOfDesc(d);
        }
        fixToks(m.body, mb);
        for (auto &d : m.defers) fixToks(d, mb);
    }

    // static 字段：这个实例化的类也要有一份（没构造过对象也能读 Box<int>.count）
    for (size_t k = 0; k < sd.fields.size(); k++)
    {
        if (k >= sd.fieldStatic.size() || !sd.fieldStatic[k]) continue;
        const std::string skey = sd.name + "." + sd.fields[k].first;
        if (g_statics.find(skey) != g_statics.end()) continue;
        Variant dv(0LL);
        if (k < sd.fieldHasDefault.size() && sd.fieldHasDefault[k]) dv = deepCopy(sd.fieldDefaults[k]);
        else
        {
            TokenType ft = sd.fields[k].second;
            if (ft == TOK_FLOAT) dv = Variant(0.0);
            else if (ft == TOK_STR) dv = Variant(std::string(""));
            else if (ft == TOK_CHR) dv = Variant::makeChar("");
            else if (ft == TOK_ARRAY) dv = Variant(ArrayT{});
            else if (ft == TOK_DICT) dv = Variant::makeDict(DictT{});
            else if (ft == TOK_PTR) dv = Variant::makeNullPtr();
        }
        g_statics[skey] = dv;
    }

    structs.push_back(sd);
    return &structs.back();
}

// 值的文本形式（报错信息里用）
std::string toStr(const Variant &v);

// decimal 的前置声明：转换函数要用，定义放在 toDouble 之后
static bool isDec(const Variant &v);
static const BigInt &decMant(const Variant &v);
static BigInt pow10Dec(int n);
Variant makeDec(BigInt mant, int scale);
std::string throwText(const Variant &v)
{
    std::string t = variantTypeName(v);
    if (v.tag == Variant::TAG_OBJ || v.tag == Variant::TAG_ARRAY || v.tag == Variant::TAG_DICT)
        return t + ": " + toStr(v);
    return toStr(v);
}

// static 字段的真身：key = "类名.字段名"
std::map<std::string, Variant> g_statics;

// 当前执行的是哪个类的方法（super 和 this 的类型检查用）；空 = 不在方法里
thread_local std::string g_curClass;

extern thread_local std::string g_nsPrefix;   // 定义在 namespace 那一节

// ---------- 模块上下文 ----------
// 模块里的函数/方法执行时压一个模块 key 进来（主脚本压空串），用来判断
// "这段代码属于哪个模块" —— 模块没 export 的类/结构体只有它自己人看得见。
thread_local std::vector<std::string> g_modCtx;
static std::string curModCtx()
{
    return g_modCtx.empty() ? g_curModKey : g_modCtx.back();
}

// 类/结构体的可见性：模块写了 export 但没导出它 → 模块外按"不存在"处理
static bool structVisible(const StructDef *sd)
{
    if (!sd || sd->modKey.empty()) return true;
    if (curModCtx() == sd->modKey) return true;
    if (!moduleHasExports(sd->modKey)) return true;
    std::string bare = sd->name;
    size_t dot = bare.rfind('.');
    if (dot != std::string::npos) bare = bare.substr(dot + 1);
    return moduleExportsName(sd->modKey, bare);
}

// type 别名：名字 → (目标类型 token, 目标类型名)。
// 基本类型别名 first != TOK_IDENT（type Score = int）；类别名 first == TOK_IDENT（type P = Point）
std::map<std::string, std::pair<TokenType, std::string>> g_typeAlias;

// 模块别名 → 该模块的 class/struct 名单（成员名 → 真实注册名）。
// import "x.esc" as m 之后 m.Secret()、m.Secret 类型标注靠它还原成真类名。
std::map<std::string, std::vector<std::pair<std::string, std::string>>> g_modClasses;
// 别名 → 模块 key：还原 m.X 时确认那个类确实来自这个模块（两个模块同名类会覆盖，别静默拿错）
std::map<std::string, std::string> g_modKeyOfAlias;

// 模块 key → 类名前缀（"m2."）。两个模块各自定义同名类时，后导入那个模块的类统一挂别名前缀，
// 两份都能活着：m1.Point / m2.Point 各拿各的，is 判断也不会串。
std::map<std::string, std::string> g_modClassPrefix;
// 当前正在解析的模块自己定义了哪些类名（裸名），用来判断类型描述里的名字要不要加前缀
std::set<std::string> g_curModClassNames;

// 把类型描述里的本模块类名加前缀：array<Point> → array<m2.Point>；已经是 m.X / geo.X 的不动
static std::string addClassPrefix(const std::string &tn, const std::string &pre, const std::set<std::string> &names)
{
    std::string out;
    size_t i = 0;
    while (i < tn.size())
    {
        char c = tn[i];
        if (isalpha((unsigned char)c) || c == '_')
        {
            size_t j = i;
            while (j < tn.size() && (isalnum((unsigned char)tn[j]) || tn[j] == '_')) j++;
            std::string word = tn.substr(i, j - i);
            bool qualified = (i > 0 && tn[i - 1] == '.');
            if (!qualified && names.count(word)) out += pre + word;
            else out += word;
            i = j;
        }
        else { out += c; i++; }
    }
    return out;
}

// 类型名最后一段（m1.Point → Point，geo.Vec → Vec）
static std::string tailAfterDot(const std::string &s)
{
    size_t d = s.rfind('.');
    return (d == std::string::npos) ? s : s.substr(d + 1);
}

// 扫源码里 class/struct 声明的类名（裸名，跳过注释）。只用来判断「会不会跟别的模块撞名」。
static std::vector<std::string> scanDeclaredClassNames(const std::string &src)
{
    std::vector<std::string> out;
    size_t i = 0, n = src.size();
    while (i < n)
    {
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '/')            // 行注释
        {
            while (i < n && src[i] != '\n') i++;
            continue;
        }
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '*')            // 块注释
        {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) i++;
            i = (i + 1 < n) ? i + 2 : n;
            continue;
        }
        if (src[i] == '#')                                              // 行内指令 / 字符串里的 # 不影响：粗扫
        {
            while (i < n && src[i] != '\n') i++;
            continue;
        }
        if (src[i] == '"' || src[i] == '\'')
        {
            char q = src[i++];
            while (i < n && src[i] != q) { if (src[i] == '\\') i++; i++; }
            i++;
            continue;
        }
        bool isKw = (src.compare(i, 5, "class") == 0 || src.compare(i, 6, "struct") == 0);
        if (isKw)
        {
            i += (src.compare(i, 5, "class") == 0) ? 5 : 6;
            while (i < n && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n')) i++;
            size_t e = i;
            while (e < n && (isalnum((unsigned char)src[e]) || src[e] == '_')) e++;
            if (e > i) out.push_back(src.substr(i, e - i));
            i = e;
            continue;
        }
        if (isalnum((unsigned char)src[i]) || src[i] == '_')
        {
            while (i < n && (isalnum((unsigned char)src[i]) || src[i] == '_')) i++;
            continue;
        }
        i++;
    }
    return out;
}

// 枚举：名字 → 成员值集合。enum Color { RED } 之后 Color 能当类型标注用（Color c = Color.RED），
// 赋值时校验值确实来自这个枚举。
std::set<std::string> g_enumTypes;
std::map<std::string, std::set<long long>> g_enumVals;
std::map<std::string, std::set<std::string>> g_enumStrVals;   // enum Color { RED = "red" } 这种字符串值

// 枚举值带上方法用（Color.RED.name() / .ordinal() / .value()）：
// 成员名 ↔ 值 双向表，顺序表记声明先后。
std::map<std::string, std::map<std::string, Variant>> g_enumMembers;   // 枚举名 → 成员名 → 值
std::map<std::string, std::vector<std::string>> g_enumOrder;           // 枚举名 → 成员名（声明顺序）

const StructDef *findStructRaw(const std::string &nm)
{
    for (size_t i = 0; i < structs.size(); i++)
        if (structs[i].name == nm) return &structs[i];
    return nullptr;
}

// 原始查找 + 模块导出过滤
const StructDef *findStructVis(const std::string &nm)
{
    const StructDef *p = findStructRaw(nm);
    return structVisible(p) ? p : nullptr;
}

// 找结构体。裸名在命名空间里有兜底：namespace geo 里的类注册成 "geo.Vec"，
// 块内写 Vec 也能找到（解析期靠 g_nsPrefix，方法体重放时靠当前类的全名 g_curClass）。
const StructDef *findStruct(const std::string &nm)
{
    // 模块里的裸名：本模块的类挂了别名前缀（m2.Point），先按本模块找，再回退全表裸名
    if (nm.find('.') == std::string::npos)
    {
        auto kp = g_modClassPrefix.find(curModCtx());
        if (kp != g_modClassPrefix.end() && !kp->second.empty())
            if (const StructDef *p = findStructVis(kp->second + nm)) return p;
    }
    if (const StructDef *p = findStructVis(nm)) return p;
    if (nm.find('.') != std::string::npos)
    {
        // m.Secret：模块别名 + 类名 → 该模块里的类（import "x.esc" as m）
        size_t dot = nm.rfind('.');
        auto it = g_modClasses.find(nm.substr(0, dot));
        if (it != g_modClasses.end())
        {
            const std::string want = nm.substr(dot + 1);
            for (size_t i = 0; i < it->second.size(); i++)
                if (it->second[i].first == want)
                {
                    const StructDef *p = findStructVis(it->second[i].second);
                    // 同名类被后 import 的模块顶掉时，别把别人的类当自己的
                    if (p)
                    {
                        auto ka = g_modKeyOfAlias.find(nm.substr(0, dot));
                        if (ka != g_modKeyOfAlias.end() && !p->modKey.empty() && p->modKey != ka->second)
                            return nullptr;
                    }
                    if (p) return p;
                }
        }
        return nullptr;   // 已经是全名，不再兜底
    }
    // type P = Point：类名别名
    if (!g_typeAlias.empty())
    {
        auto it = g_typeAlias.find(nm);
        if (it != g_typeAlias.end() && it->second.first == TOK_IDENT && it->second.second != nm)
            if (const StructDef *p = findStructVis(it->second.second)) return p;
    }
    if (!g_nsPrefix.empty())
        if (const StructDef *p = findStructVis(g_nsPrefix + nm)) return p;
    size_t dot = g_curClass.rfind('.');
    if (dot != std::string::npos)
        if (const StructDef *p = findStructVis(g_curClass.substr(0, dot + 1) + nm)) return p;
    // 兜底：命名空间里的普通函数重放时不知道自己属于哪个命名空间，
    // 全表里只有唯一一个 xxx.nm 时就用它（有歧义就不猜）
    const StructDef *uniq = nullptr;
    const std::string suf = "." + nm;
    for (size_t i = 0; i < structs.size(); i++)
    {
        if (!structVisible(&structs[i])) continue;
        const std::string &s = structs[i].name;
        if (s.size() > suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0)
        {
            if (uniq) return nullptr;
            uniq = &structs[i];
        }
    }
    return uniq;
}

// 从 cls 往上摊开的类表：自己在前，然后按 BFS 走各基类（多继承时先左后右），去重
std::vector<const StructDef *> baseChainOf(const std::string &cls)
{
    std::vector<const StructDef *> out;
    std::vector<std::string> q;
    std::set<std::string> seen;
    q.push_back(cls);
    for (size_t i = 0; i < q.size() && out.size() < 64; i++)
    {
        const StructDef *sd = findStructRaw(q[i]);
        if (!sd) sd = findStruct(q[i]);   // 命名空间裸名兜底；内部链一律用 raw，不受模块导出过滤影响
        if (!sd) continue;
        if (!seen.insert(sd->name).second) continue;
        out.push_back(sd);
        for (size_t b = 0; b < sd->bases.size(); b++) q.push_back(sd->bases[b]);
    }
    return out;
}

// ---------- 命名实参（定义在 Parser 之后，先声明） ----------
// f(1, c = 3)：位置实参占前几位，`形参名 = 值` 按名字填到剩下对应位置。
static bool arrangeNamedArgs(const std::string &who,
                             const std::vector<std::string> &pnames,
                             std::vector<Variant> &args,
                             const std::vector<std::pair<std::string, Variant>> &named,
                             std::vector<char> &given,
                             std::vector<Variant *> *argSlots = nullptr,
                             const std::vector<Variant *> *namedSlots = nullptr);
static std::vector<std::string> paramNamesOfMethod(const MethodDef &md);
static const MethodDef *findMethodByNamed(const std::string &cls, const std::string &m,
                                          const std::vector<std::pair<std::string, Variant>> &named,
                                          std::string &owner, std::set<std::string> &seen);

// t 是不是 nm 本身或它的子类（沿 base 链往上走，含所有基类）
bool isA(const std::string &t, const std::string &nm)
{
    if (t == nm) return true;
    // 声明/判断里写的是 m.Point 这种「模块别名.类名」时还原成真类名再比
    if (nm.find('.') != std::string::npos)
        if (const StructDef *p = findStruct(nm))
            if (p->name != nm) return isA(t, p->name);
    std::vector<const StructDef *> chain = baseChainOf(t);
    for (size_t i = 0; i < chain.size(); i++)
        if (chain[i]->name == nm) return true;
    return false;
}

// 类外能不能碰这个字段：private/protected 只能在声明类（或子类）的方法里访问
bool fieldAccessible(const std::string &cls, const std::string &field)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *s = chain[c];
        for (size_t i = 0; i < s->fields.size(); i++)
            if (s->fields[i].first == field)
            {
                bool priv = (i < s->fieldPrivate.size() && s->fieldPrivate[i]);
                if (!priv) return true;
                return !g_curClass.empty() && isA(g_curClass, s->name);
            }
    }
    return true;
}

// 类（含继承链）里有没有声明这个字段：读字段打错名字时靠它区分"没初始化"和"根本没这个字段"
bool classHasField(const std::string &cls, const std::string &field)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
        for (auto &f : chain[c]->fields)
            if (f.first == field) return true;
    return false;
}

// 沿 base 链找方法定义；找不到返回 nullptr
const MethodDef *findMethod(const std::string &cls, const std::string &m, std::string *owner = nullptr)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *sd = chain[c];
        for (size_t i = 0; i < sd->methods.size(); i++)
            if (sd->methods[i].name == m)
            {
                if (owner) *owner = sd->name;
                return &sd->methods[i];
            }
    }
    return nullptr;
}

// 父类名（"super" 用）：多继承时取第一个；没有父类返回空
std::string baseOf(const std::string &cls)
{
    const StructDef *sd = findStruct(cls);
    if (!sd) return std::string();
    if (!sd->bases.empty()) return sd->bases[0];
    return sd->base;
}

// 方法参数的匹配分：-1 = 不兼容，越大越匹配
static bool argFitsParam(const Variant &a, TokenType t, const std::string &ptd);

int methodScore(const MethodDef &md, std::vector<Variant> &args)
{
    size_t np = md.params.size();
    if (args.size() > np) return -1;
    for (size_t k = args.size(); k < np; k++)
        if (k >= md.hasDefault.size() || !md.hasDefault[k]) return -1;

    int score = 0;
    for (size_t k = 0; k < args.size() && k < np; k++)
    {
        TokenType t = md.params[k].first;
        const Variant &a = args[k];
        if (a.tag == Variant::TAG_NULL) continue;
        // 联合类型 int|str：任一支接得住就算这个重载可用
        if (k < md.paramTypeName.size() && md.paramTypeName[k].find('|') != std::string::npos)
        {
            if (argFitsParam(a, t, md.paramTypeName[k])) { score += 2; continue; }
            return -1;
        }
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
            break;
        }
    }
    return score;
}

// 沿 base 链找方法，同名多个时按实参挑最匹配的（子类优先）
const MethodDef *findMethodOverload(const std::string &cls, const std::string &m,
                                    std::vector<Variant> &args, std::string *owner = nullptr)
{
    const MethodDef *best = nullptr;
    int bestScore = -1;
    std::string bestOwner;
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *sd = chain[c];
        for (size_t i = 0; i < sd->methods.size(); i++)
        {
            if (sd->methods[i].name != m) continue;
            int s = methodScore(sd->methods[i], args);
            if (s < 0) continue;
            s += (int)(64 - c);           // 离自己越近（子类）优先级越高
            if (s > bestScore) { bestScore = s; best = &sd->methods[i]; bestOwner = sd->name; }
        }
    }
    if (best && owner) *owner = bestOwner;
    return best;
}

// 只按名字找方法（不管形参个数），给「方法当值」用
const MethodDef *findMethodByName(const std::string &cls, const std::string &m, std::string *owner = nullptr)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *sd = chain[c];
        for (size_t i = 0; i < sd->methods.size(); i++)
        {
            if (sd->methods[i].name != m) continue;
            if (owner) *owner = sd->name;
            return &sd->methods[i];
        }
    }
    return nullptr;
}

// ---------- 方法当值：let g = o.add; g(5) ----------
struct BoundMethodRT {
    std::string cls;
    std::string m;
    Variant self;
    bool live = false;                      // true：self 只是快照，调用时沿 varName/path 取真身
    std::string varName;                    // 绑定时所在的根变量名
    std::vector<Variant> path;              // 从根变量到对象的路径
    Variant *livePtr = nullptr;             // 直接盯住值的住处（字段槽/元素槽）
};
std::map<std::string, BoundMethodRT> g_boundMethods;
long long g_boundSeq = 0;

bool isBoundKey(const std::string &k)
{
    return k.size() > 7 && k.compare(0, 7, "@bound:") == 0;
}

std::string makeBoundKey(const std::string &cls, const std::string &m, const Variant &self,
                         const std::string &varName = std::string(),
                         const std::vector<Variant> &path = std::vector<Variant>(),
                         Variant *livePtr = nullptr)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "@bound:%lld", ++g_boundSeq);
    std::string k = buf;
    BoundMethodRT bm;
    bm.cls = cls;
    bm.m = m;
    bm.self = self;
    if (livePtr) bm.livePtr = livePtr;
    if (!varName.empty())
    {
        bm.live = true;
        bm.varName = varName;
        bm.path = path;
    }
    g_boundMethods[k] = bm;
    return k;
}
// 把 base 链上的字段按「父在前、子覆盖」的顺序摊平
void collectFields(const std::string &cls, std::vector<std::string> &names, std::vector<TokenType> &types,
                   std::vector<bool> &hasDef, std::vector<Variant> &defs, std::vector<bool> &nullable)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    // 子类先来：自己的字段排在前面，父类字段接在后面。
    // 构造实参按这个顺序往字段里填，所以 B(2) 给的是 B 自己的字段，不会先把父类的覆盖掉。
    for (size_t ci = 0; ci < chain.size(); ci++)
    {
        const StructDef *sd = chain[ci];
        for (size_t k = 0; k < sd->fields.size(); k++)
        {
            // static 字段不进实例：值放在 g_statics 里，全类共享一份
            if (k < sd->fieldStatic.size() && sd->fieldStatic[k])
            {
                std::string key = sd->name + "." + sd->fields[k].first;
                if (g_statics.find(key) == g_statics.end())
                {
                    Variant dv(0LL);
                    if (k < sd->fieldDefaults.size() && k < sd->fieldHasDefault.size() && sd->fieldHasDefault[k])
                        dv = sd->fieldDefaults[k];
                    else
                    {
                        TokenType ft = sd->fields[k].second;
                        if (ft == TOK_FLOAT) dv = Variant(0.0);
                        else if (ft == TOK_STR) dv = Variant(std::string(""));
                        else if (ft == TOK_CHR) dv = Variant::makeChar(std::string(""));
                        else if (ft == TOK_ARRAY) dv = Variant(ArrayT{});
                        else if (ft == TOK_DICT) dv = Variant::makeDict(DictT{});
                        else if (ft == TOK_PTR) dv = Variant::makeNullPtr();
                    }
                    g_statics[key] = dv;
                }
                continue;
            }
            const std::string &fn = sd->fields[k].first;
            bool replaced = false;
            for (size_t j = 0; j < names.size(); j++)
                if (names[j] == fn)   // 子类先到：父类这份同名字段不再覆盖
                {
                    replaced = true;
                    break;
                }
            if (!replaced)
            {
                names.push_back(fn);
                types.push_back(sd->fields[k].second);
                hasDef.push_back(k < sd->fieldHasDefault.size() ? sd->fieldHasDefault[k] : false);
                defs.push_back(k < sd->fieldDefaults.size() ? sd->fieldDefaults[k] : Variant(0LL));
                nullable.push_back(k < sd->fieldNullable.size() ? sd->fieldNullable[k] : false);
            }
        }
    }
}

// ---------- 名字别名（using 别名 replace 目标） ----------
// 只换名字、不复制值：别名和目标是同一份东西，读谁写谁都落在目标上。
// 查找顺序永远是「先找真名，找不到才顺着别名找」，所以同名的真变量能盖住别名。
std::map<std::string, std::string> g_aliases;

std::string resolveAliasName(const std::string &n)
{
    if (g_aliases.empty()) return n;
    auto it = g_aliases.find(n);
    if (it == g_aliases.end()) return n;
    std::string cur = it->second;
    std::set<std::string> seen;
    seen.insert(n);
    for (int i = 0; i < 64; i++)
    {
        auto jt = g_aliases.find(cur);
        if (jt == g_aliases.end()) return cur;
        if (!seen.insert(cur).second) return cur;   // 兜底：真成环就停在这
        cur = jt->second;
    }
    return cur;
}

void registerAlias(const std::string &al, const std::string &tg)
{
    if (al == tg)
    {
        perr("alias %s points to itself\n", al.c_str());
        return;
    }
    std::string cur = tg;
    std::set<std::string> seen;
    seen.insert(al);
    while (g_aliases.count(cur))
    {
        if (!seen.insert(cur).second)
        {
            perr("alias loop: %s -> %s\n", al.c_str(), tg.c_str());
            return;
        }
        cur = g_aliases[cur];
    }
    if (cur == al)
    {
        perr("alias loop: %s -> %s\n", al.c_str(), tg.c_str());
        return;
    }
    g_aliases[al] = tg;
}

// ---------- 变量表 ----------
// 全局变量在 scope；函数调用时压一个栈帧，查找从最内层往外走
// blockFrames 里 true 表示这是一个「块作用域」（if/while 的 {} 块），false 表示函数帧
thread_local std::vector<std::vector<Var>> frames;
thread_local std::vector<bool> frameLevel;      // true = 块作用域，false = 函数帧

// ---------- 生成器（惰性 yield） ----------
// 含 yield 的函数调用时不执行，只返回一个生成器；第一次 next 才真正开始跑。
// 之所以能在 yield 处「停住再继续」，用的是 Win32 Fiber：生成器跑在自己的 fiber 上，
// yield 时切回调用方 fiber，下次 next 再切回去，C++ 栈自动保留。
// Parser 的变量栈（frames 等）是全局的，所以切换时把这些全局状态整体换一遍。
struct GenState
{
    std::string fname;                 // 函数名（打印用）
    int callLine = 0;
    std::vector<Token> body;           // 函数体 token（已特化过的那份）
    std::vector<std::vector<Token>> defers;
    std::vector<Var> frame;            // 形参帧（调用时就已经建好，首次 next 装进 frames）
    bool retVoid = false;
    std::shared_ptr<DictT> modScopeVal;
    std::string modKey;
    std::string curClass;              // 方法生成器：跑的时候 g_curClass 要切回这个类（private / super 用）
    Variant *selfSlot = nullptr;       // 方法生成器：每次 next 之后把 this 写回调用方那个对象槽

    // 生成器自己的执行上下文
    std::vector<std::vector<Var>> frames;
    std::vector<bool> frameLevel;
    FlowState flow = FLOW_NORMAL;
    Variant retVal = Variant(0LL);
    bool exec = true;
    std::vector<CallFrameInfo> callStack;
    std::vector<std::shared_ptr<DictT>> modScope;
    std::vector<std::string> modCtx;
    std::vector<std::vector<std::vector<Token>>> deferFrames;
    bool curRetVoid = false;
    int funcDepth = 0;
    bool voidCall = false, methodCall = false;

    void *mainFiber = nullptr;         // 调用方 fiber
    void *genFiber = nullptr;
    bool done = false;                 // 函数体跑完了
    bool hasValue = false;             // 刚产出了一个值
    Variant value;                     // 刚产出的值
    bool hasError = false;             // 生成器里炸了：交给调用方去报/去 catch
    Variant errVal;                    // 炸出来的 throw 值
};

GenState *g_curGen = nullptr;                                    // 当前正在跑的生成器（yield 时切回调用方）
void *g_curFiberHandle = nullptr;                                // 当前代码跑在哪个 fiber 上（生成器嵌套用）

#if !defined(_WIN32) && !defined(ESC_WASM)
// ---------- POSIX 协程（ucontext）----------
// Windows 的 SwitchToFiber 自己知道「从谁切到谁」，ucontext 要显式给两个上下文，
// 所以每次切换都把「当前在谁身上」记进 g_curFiberHandle，切回来再设回自己：
// 这样生成器里再 yield（嵌套生成器）也能落回正确的位置。
struct EscFiberCtx
{
    ucontext_t uc;
    char *stack = nullptr;
    size_t stackSize = 0;
    void (*start)(void *) = nullptr;
    void *param = nullptr;
};

// 当前跑在哪个上下文上：只由下面三个函数维护。
// 不能借 g_curFiberHandle 判断——yield 里会先把 g_curFiberHandle 改成调用方再切，
// 那样 from 和 to 会变成同一个，切换直接被跳过（生成器全变 null 的坑）。
static EscFiberCtx *g_curCtx = nullptr;

extern "C" void escFiberTramp(unsigned int lo, unsigned int hi)
{
    uintptr_t v = ((uintptr_t)hi << 32) | (uintptr_t)lo;
    EscFiberCtx *f = (EscFiberCtx *)v;
    f->start(f->param);
    // start 正常会在结束时自己切回调用方；真返回了也不能让线程掉进空栈
    for (;;) { }
}

// 相当于 ConvertThreadToFiber：给当前线程建一个上下文对象
static void *escFiberNewThread()
{
    if (!g_curCtx)
    {
        EscFiberCtx *f = new EscFiberCtx();
        if (getcontext(&f->uc) != 0) { delete f; return nullptr; }
        g_curCtx = f;
    }
    return (void *)g_curCtx;
}

static void *escFiberCreate(size_t stackSize, void (*start)(void *), void *param)
{
    char *st = (char *)malloc(stackSize);
    if (!st) return nullptr;
    EscFiberCtx *f = new EscFiberCtx();
    f->stack = st;
    f->stackSize = stackSize;
    f->start = start;
    f->param = param;
    if (getcontext(&f->uc) != 0) { free(st); delete f; return nullptr; }
    f->uc.uc_stack.ss_sp = st;
    f->uc.uc_stack.ss_size = stackSize;
    f->uc.uc_link = nullptr;
    uintptr_t v = (uintptr_t)f;
    makecontext(&f->uc, (void (*)())escFiberTramp, 2,
                (unsigned int)(v & 0xffffffffu), (unsigned int)((v >> 32) & 0xffffffffu));
    return (void *)f;
}

static void escFiberSwitch(void *h)
{
    if (!h) return;
    EscFiberCtx *from = g_curCtx;          // from 是各自栈上的局部变量，切回来还是自己的
    EscFiberCtx *to = (EscFiberCtx *)h;
    if (!from || from == to) return;
    g_curCtx = to;
    swapcontext(&from->uc, &to->uc);
    g_curCtx = from;
}

static void escFiberDelete(void *h)
{
    if (!h) return;
    EscFiberCtx *f = (EscFiberCtx *)h;
    if (f->stack) free(f->stack);
    delete f;
}
#elif defined(ESC_WASM)
// wasm 里没有 ucontext 也没有 fiber：生成器一律不可用。
// 42_runtime 建生成器时拿到 nullptr 会报「创建生成器协程失败」，不会崩。
static void *escFiberNewThread() { return nullptr; }
static void *escFiberCreate(size_t, void (*)(void *), void *) { return nullptr; }
static void escFiberSwitch(void *) { }
static void escFiberDelete(void *) { }
#else
static void *escFiberNewThread() { return ConvertThreadToFiber(nullptr); }
static void *escFiberCreate(size_t stackSize, void (*start)(void *), void *param)
{
    return CreateFiber((unsigned __int64)stackSize, start, param);
}
static void escFiberSwitch(void *h) { SwitchToFiber(h); }
static void escFiberDelete(void *h) { DeleteFiber(h); }
#endif
static bool genNext(std::shared_ptr<GenState> g);                // 取下一个值：真 = 有值，放在 g->value
std::set<std::string> g_globalDecls;   // 用 global 声明过的名字，函数里只认全局
// 用 global 声明过的名字真正住在这里：所有文件（import 进来的模块）共用同一份
std::map<std::string, Var> g_shared;

// 多个 worker 同时执行 `global x = ...` 会往上面这张 map / 下面这个 set 里插节点，
// 改红黑树结构就是明确的数据竞争，在 Windows 上表现为 0xC0000374 堆损坏。
// 所以「新建条目」这条路统一走这把锁；已经存在的名字只做 find，不加锁
// （多个线程并发只读遍历同一张 map 是安全的）。
static std::mutex g_sharedMutex;

// 拿到 name 在共享表里的槽；没有就在锁保护下建一个（v / isConst 只在真正新建时用）
static Var *sharedEnsure(const std::string &name, const Variant &v, bool isConst)
{
    auto it = g_shared.find(name);
    if (it != g_shared.end()) return &it->second;
    std::lock_guard<std::mutex> lk(g_sharedMutex);
    auto it2 = g_shared.find(name);
    if (it2 != g_shared.end()) return &it2->second;
    return &(g_shared[name] = makeVar(name, v, isConst));
}

// global 声明：登记名字 + 首次把值搬进共享表（两步都可能在别的 worker 里同时发生）
static void sharedDeclareGlobal(const std::string &name, const Variant &init)
{
    {
        std::lock_guard<std::mutex> lk(g_sharedMutex);
        g_globalDecls.insert(name);
    }
    sharedEnsure(name, init, false);
}
const int MAX_CALL_DEPTH = 12000;      // 递归深度上限（每层是一个栈帧；exe 用 32MB 栈放着）

// 正在执行的函数所属模块的顶层变量表（import 进来的模块函数读模块常量用）
thread_local TlsVec<std::vector<std::shared_ptr<DictT>>> g_modScope;

// ---------- namespace ----------
// 解析 namespace 块时，导出表放在 g_nsDict 里，函数/变量的登记名加 g_nsPrefix 前缀。
// `math` 本身是个 dict 变量，共享同一个 DictT，所以 math.PI 与块内 PI 是同一份数据。
std::shared_ptr<DictT> g_nsDict;
thread_local std::string g_nsPrefix;

void setVar(const std::string &name, Variant v);
Var *findVarEntry(const std::string &name);

// makeConst=true：这是 const 声明；false：普通赋值
// 碰到已有的 const 变量就报错（普通赋值），或把标记补上（const 声明）
void setVarEx(const std::string &name0, Variant v, bool makeConst)
{
    // 写的要是别名，就写到它指向的那个名字上（别名不自己存值）
    std::string name = name0;
    if (!g_aliases.empty() && findVarEntry(name) == nullptr)
    {
        std::string al = resolveAliasName(name);
        if (al != name) name = al;
    }
    // global 名下：不管在顶层还是在函数里，都写共享表里那一份
    if (g_globalDecls.count(name))
    {
        auto it = g_shared.find(name);
        if (it == g_shared.end())
        {
            sharedEnsure(name, v, makeConst);   // 可能是 worker 线程，走加锁的新建路径
            return;
        }
        if (it->second.isConst && !makeConst) { perr("%s is const\n", name.c_str()); return; }
        if (makeConst) it->second.isConst = true;
        varAssign(it->second, v);
        return;
    }
    if (!frames.empty())
    {
        // 从最内层往外找，撞到函数帧就不再往外（函数里碰不到全局，除非 global 声明过）
        for (int f = (int)frames.size() - 1; f >= 0; f--)
        {
            for (auto &x : frames[f])
                if (x.name == name)
                {
                    if (x.isConst && !makeConst) { perr("%s is const\n", name.c_str()); return; }
                    if (makeConst) x.isConst = true;
                    varAssign(x, v);
                    return;
                }
            if (!frameLevel[f]) break;   // 到函数帧了，打住
        }
        // 模块函数给自己模块的变量赋值（模块级计数器之类）
        if (!g_globalDecls.count(name) && !g_modScope.empty() && g_modScope.back())
        {
            auto it = g_modScope.back()->find(name);
            if (it != g_modScope.back()->end())
            {
                it->second = v;
                return;
            }
        }
        // 新建的变量落在当前最内层（块里建的就只在块里活着）
        frames.back().push_back(makeVar(name, v, makeConst));
        return;
    }
    for (auto &x : scope)
        if (x.name == name)
        {
            if (x.isConst && !makeConst) { perr("%s is const\n", name.c_str()); return; }
            if (makeConst) x.isConst = true;
            varAssign(x, v);
            return;
        }
    scope.push_back(makeVar(name, v, makeConst));
}

void setVar(const std::string &name, Variant v)
{
    setVarEx(name, v, false);
}

// 声明语句专用：强制在当前最内层帧新建/覆盖，绝不落到模块级或外层
// （否则函数里 `float m = ...` 会把模块级的 m 覆盖掉）
void declareLocal(const std::string &name, Variant v, bool isConst = false)
{
    noteExportName(name);   // 只在 export 修饰的顶层声明上生效
    if (frames.empty())
    {
        if (g_globalDecls.count(name))     // global 名下声明：还是住在共享表里
        {
            auto it = g_shared.find(name);
            if (it == g_shared.end()) sharedEnsure(name, v, isConst);
            else
            {
                // 上一轮的盒子已经被闭包拿走：这一轮的声明要换一个新盒子，
                // 循环里 let 出来的变量才会各轮独立（和值捕获时的直觉一致）
                if (it->second.box && it->second.box.use_count() > 1)
                    it->second.box = std::make_shared<Variant>(v);
                else
                    varAssign(it->second, v);
                if (isConst) it->second.isConst = true;
            }
            return;
        }
        for (auto &x : scope)
            if (x.name == name)
            {
                if (x.box && x.box.use_count() > 1)
                    x.box = std::make_shared<Variant>(v);
                else
                    varAssign(x, v);
                if (isConst) x.isConst = true;
                if (g_loopDepth > 0) x.loopLocal = true;   // 顶层循环体里的变量
                return;
            }
        scope.push_back(makeVar(name, v, isConst, g_loopDepth > 0));
        return;
    }
    for (auto &x : frames.back())
        if (x.name == name)
        {
            if (x.box && x.box.use_count() > 1)
                x.box = std::make_shared<Variant>(v);
            else
                varAssign(x, v);
            if (isConst) x.isConst = true;
            return;
        }
    frames.back().push_back(makeVar(name, v, isConst));
}

// 循环变量每轮开头调用：若这个盒子已经被闭包拿走了，就换一个新盒子，
// 这样同一轮里创建的闭包各留各的值，不会最后一轮把所有闭包改成同一个数。
// （盒子没被别人拿着时原地复用，不额外分配）
void refreshLoopBox(const std::string &name)
{
    for (int f = (int)frames.size() - 1; f >= 0; f--)
    {
        for (auto &x : frames[f])
            if (x.name == name)
            {
                if (x.box && x.box.use_count() > 1) x.box = std::make_shared<Variant>(*x.box);
                return;
            }
        if (frameLevel[f]) return;
    }
    for (auto &x : scope)
        if (x.name == name)
        {
            if (x.box && x.box.use_count() > 1) x.box = std::make_shared<Variant>(*x.box);
            return;
        }
}

// 找到变量本身（要看 isConst 用这个，getVar/findVarRef 只给值）
// 方法体里直接写字段名（不写 this.）时，回退到当前 this 的同名字段。
// 只在真名找不到时用，所以局部变量 / 参数永远优先。
static Variant *thisFieldSlot(const std::string &name)
{
    if (g_curClass.empty()) return nullptr;
    for (int f = (int)frames.size() - 1; f >= 0; f--)
        for (auto &x : frames[f])
            if (x.name == "this")
            {
                Variant *self = varSlot(x);
                if (!self || self->tag != Variant::TAG_OBJ) return nullptr;
                DictT &fs = objRef(self).fields;
                auto it = fs.find(name);
                if (it == fs.end()) return nullptr;
                return &it->second;
            }
    return nullptr;
}

Var *findVarEntry(const std::string &name0)
{
    const std::string &name = name0;
    if (g_globalDecls.count(name))
    {
        auto it = g_shared.find(name);
        if (it != g_shared.end()) return &it->second;
    }
    else
    {
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f])
                if (x.name == name) return &x;
    }
    for (auto &x : scope)
        if (x.name == name) return &x;
    // 真名没这东西，才顺着 using 起的别名再找一遍
    if (!g_aliases.empty())
    {
        std::string al = resolveAliasName(name);
        if (al != name)
        {
            if (g_globalDecls.count(al))
            {
                auto it = g_shared.find(al);
                if (it != g_shared.end()) return &it->second;
            }
            else
            {
                for (int f = (int)frames.size() - 1; f >= 0; f--)
                    for (auto &x : frames[f])
                        if (x.name == al) return &x;
            }
            for (auto &x : scope)
                if (x.name == al) return &x;
        }
    }
    return nullptr;
}
Variant *getVar(const std::string &name);
Variant *findVarRef(const std::string &name);

Variant *findVarRef(const std::string &name0)
{
    const std::string &name = name0;
    if (g_globalDecls.count(name))
    {
        auto it = g_shared.find(name);
        if (it != g_shared.end()) return varSlot(it->second);   // global：所有文件共用这一份
    }
    else
    {
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f])
                if (x.name == name) return varSlot(x);
    }
    for (auto &x : scope)
        if (x.name == name) return varSlot(x);
    // 模块函数读自己模块的顶层变量 / const
    if (!g_modScope.empty() && g_modScope.back())
    {
        auto it = g_modScope.back()->find(name);
        if (it != g_modScope.back()->end()) return &it->second;
    }
    // 真名没这东西，才顺着别名再找一遍（using 别名 replace 目标）
    if (!g_aliases.empty())
    {
        std::string al = resolveAliasName(name);
        if (al != name)
        {
            if (g_globalDecls.count(al))
            {
                auto it = g_shared.find(al);
                if (it != g_shared.end()) return varSlot(it->second);
            }
            else
            {
                for (int f = (int)frames.size() - 1; f >= 0; f--)
                    for (auto &x : frames[f])
                        if (x.name == al) return varSlot(x);
            }
            for (auto &x : scope)
                if (x.name == al) return varSlot(x);
            if (!g_modScope.empty() && g_modScope.back())
            {
                auto it = g_modScope.back()->find(al);
                if (it != g_modScope.back()->end()) return &it->second;
            }
        }
    }
    // 都不在：方法体里裸写的字段名，回退到 this 的同名字段
    if (Variant *fld = thisFieldSlot(name)) return fld;
    return nullptr;
}

Variant *getVar(const std::string &name)
{
    Variant *p = findVarRef(name);
    if (p) return p;
    if (g_exec)   // 只解析不执行的分支里，未定义变量不报错
    {
        // 插入符指到那个名字上：token 已经被吃掉，用最近一个标识符的位置
        int sl = g_errLine, sc = g_errCol;
        if (g_lastIdentLine > 0) { g_errLine = g_lastIdentLine; g_errCol = g_lastIdentCol; }
        perr("undefined var %s\n", name.c_str());
        g_errLine = sl;
        g_errCol = sc;
    }
    return nullptr;
}

// ---------- UTF-8 编解码（chr 存一个字符，按字符算不按字节算） ----------
int utf8CharLen(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;   // 非法字节当 1，避免死循环
}

int utf8Len(const std::string &s)
{
    int n = 0;
    for (size_t i = 0; i < s.size(); i += utf8CharLen((unsigned char)s[i])) n++;
    return n;
}

// 第 i 个字符的起始字节位置，越界返回 (size_t)-1
size_t utf8Offset(const std::string &s, long long i)
{
    if (i < 0) return (size_t)-1;
    size_t pos = 0;
    for (long long k = 0; k < i; k++)
    {
        if (pos >= s.size()) return (size_t)-1;
        pos += utf8CharLen((unsigned char)s[pos]);
    }
    if (pos >= s.size()) return (size_t)-1;
    return pos;
}

// 串里第一个字符的码点（chr 当数字用时走这里）
long long utf8Decode(const std::string &s)
{
    if (s.empty()) return 0;
    unsigned char c = (unsigned char)s[0];
    int n = utf8CharLen(c);
    if (n == 1 || (int)s.size() < n) return (long long)c;
    long long cp = (n == 2) ? (c & 0x1F) : (n == 3) ? (c & 0x0F) : (c & 0x07);
    for (int i = 1; i < n; i++) cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
    return cp;
}

// 码点 -> UTF-8 字符
std::string utf8Encode(long long code)
{
    std::string out;
    if (code < 0) code = (long long)(unsigned char)code;
    if (code > 0x10FFFF) code = '?';
    if (code < 0x80)
        out.push_back((char)code);
    else if (code < 0x800)
    {
        out.push_back((char)(0xC0 | (code >> 6)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
    else if (code < 0x10000)
    {
        out.push_back((char)(0xE0 | (code >> 12)));
        out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
    else
    {
        out.push_back((char)(0xF0 | (code >> 18)));
        out.push_back((char)(0x80 | ((code >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
    return out;
}

// UTF-8 <-> UTF-16/32 宽串：正则按「字符」匹配要用宽串
std::wstring utf8ToW(const std::string &s)
{
    std::wstring out;
    size_t i = 0;
    while (i < s.size())
    {
        int n = utf8CharLen((unsigned char)s[i]);
        if (n < 1) n = 1;
        if (i + n > s.size()) n = (int)(s.size() - i);
        long long cp = utf8Decode(s.substr(i, n));
        i += n;
        if (sizeof(wchar_t) == 2 && cp > 0xFFFF)
        {
            cp -= 0x10000;
            out.push_back((wchar_t)(0xD800 + (cp >> 10)));
            out.push_back((wchar_t)(0xDC00 + (cp & 0x3FF)));
        }
        else out.push_back((wchar_t)cp);
    }
    return out;
}

std::string wToUtf8(const std::wstring &s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        unsigned int cp = (unsigned int)s[i];
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size())
        {
            unsigned int lo = (unsigned int)s[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF)
            {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i++;
            }
        }
        out += utf8Encode((long long)cp);
    }
    return out;
}

// ---------- 类型转换（统一入口，避免 std::get 抛异常）----------
// 取出任意精度的值：int/大整数原样，其余按老规矩先转成本来的数
BigInt toBig(const Variant &v)
{
    if (v.tag == Variant::TAG_DEC)
    {
        if (v.decScale <= 0) return decMant(v);
        BigInt rem;
        return BigInt::divMod(decMant(v), pow10Dec(v.decScale), rem);
    }
    if (v.tag == Variant::TAG_BIG) return *std::get<std::shared_ptr<BigInt>>(v.data);
    if (v.tag == Variant::TAG_INT) return BigInt::fromLL(std::get<long long>(v.data));
    if (v.tag == Variant::TAG_FLOAT)
    {
        double d = std::get<double>(v.data);
        if (!(d == d) || d == 0.0) return BigInt();
        bool neg = (d < 0);
        if (neg) d = -d;
        if (d < 1.0) return BigInt();
        int e = 0;
        double m = std::frexp(d, &e);                       // d = m * 2^e, m ∈ [0.5, 1)
        unsigned long long mant = (unsigned long long)std::ldexp(m, 53);
        BigInt r = BigInt::fromLL((long long)mant);
        int sh = e - 53;
        if (sh > 0) r = BigInt::shlBits(r, sh);
        if (neg) r.sign = -r.sign;
        return r;
    }
    if (v.tag == Variant::TAG_CHR) return BigInt::fromLL(utf8Decode(std::get<std::string>(v.data)));
    if (v.tag == Variant::TAG_STR)
    {
        const std::string &s = std::get<std::string>(v.data);
        long long lv = 0;
        bool okNum = !s.empty();
        for (size_t i = 0; okNum && i < s.size(); i++)
            if (!isdigit((unsigned char)s[i]) && !(i == 0 && (s[i] == '-' || s[i] == '+'))) okNum = false;
        if (okNum)
        {
            try { lv = std::stoll(s); return BigInt::fromLL(lv); } catch (...) { return BigInt::parse(s); }
        }
        try { return BigInt::fromLL((long long)std::stod(s)); } catch (...) { return BigInt(); }
    }
    return BigInt();
}

// 大整数转 long long：超范围按低 64 位截断（和 C 的强制转换一个脾气，不崩）
long long bigToLL(const BigInt &b)
{
    long long v = 0;
    if (b.toLL(v)) return v;
    unsigned long long u = b.mag.empty() ? 0 : b.mag[0];
    if (b.mag.size() > 1) u |= ((unsigned long long)b.mag[1]) << 32;
    if (b.sign < 0) return (long long)(0ULL - u);
    return (long long)u;
}

// 大整数转 2~36 进制字符串（format 的 %x / %o 用；%d 直接走 BigInt::str）
// 不能先过 long long：2^64 之类会回绕成 0，用户看到的就是"大数写进去变 0"
static std::string bigToBase(const BigInt &b, int base, bool upper)
{
    if (b.sign == 0) return "0";
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    std::vector<uint32_t> t = b.mag;
    std::string rev;
    while (!t.empty())
    {
        unsigned long long rem = 0;
        for (int i = (int)t.size() - 1; i >= 0; i--)
        {
            unsigned long long cur = (rem << 32) | t[i];
            t[i] = (uint32_t)(cur / (unsigned)base);
            rem = cur % (unsigned)base;
        }
        while (!t.empty() && t.back() == 0) t.pop_back();
        rev += digits[rem % 36];
    }
    if (b.sign < 0) rev += '-';
    std::string out(rev.rbegin(), rev.rend());
    return out;
}

long long toInt(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return std::get<long long>(v.data);
        case Variant::TAG_BIG: return bigToLL(*std::get<std::shared_ptr<BigInt>>(v.data));
        case Variant::TAG_FLOAT: return (long long)std::get<double>(v.data);   // 截断，和 C++ 一致
        case Variant::TAG_CHR: return utf8Decode(std::get<std::string>(v.data));
        case Variant::TAG_STR:
        {
            const std::string &s = std::get<std::string>(v.data);
            if (s.empty()) return 0;
            try { return std::stoll(s); } catch (...) { return 0; }
        }
        case Variant::TAG_ARRAY: return 0;
        case Variant::TAG_NULL: return 0;
        case Variant::TAG_DICT: return 0;
        case Variant::TAG_SET: return 0;
        case Variant::TAG_FUNC: return 0;
        case Variant::TAG_PTR: return 0;
        case Variant::TAG_DEC:
        {
            if (v.decScale <= 0) return bigToLL(decMant(v));
            BigInt rem;
            BigInt q = BigInt::divMod(decMant(v), pow10Dec(v.decScale), rem);
            return bigToLL(q);
        }
    }
    return 0;
}

double toDouble(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return (double)std::get<long long>(v.data);
        case Variant::TAG_BIG:
        {
            const BigInt &b = *std::get<std::shared_ptr<BigInt>>(v.data);
            double d = 0.0;
            for (int i = (int)b.mag.size() - 1; i >= 0; i--) d = d * 4294967296.0 + (double)b.mag[i];
            return (b.sign < 0) ? -d : d;
        }
        case Variant::TAG_FLOAT: return std::get<double>(v.data);
        case Variant::TAG_CHR: return (double)utf8Decode(std::get<std::string>(v.data));
        case Variant::TAG_STR:
        {
            const std::string &s = std::get<std::string>(v.data);
            if (s.empty()) return 0.0;
            try { return std::stod(s); } catch (...) { return 0.0; }
        }
        case Variant::TAG_ARRAY: return 0.0;
        case Variant::TAG_NULL: return 0.0;
        case Variant::TAG_DICT: return 0.0;
        case Variant::TAG_SET: return 0.0;
        case Variant::TAG_FUNC: return 0.0;
        case Variant::TAG_PTR: return 0.0;
        case Variant::TAG_DEC:
        {
            const BigInt &b = decMant(v);
            double d = 0.0;
            for (int i = (int)b.mag.size() - 1; i >= 0; i--) d = d * 4294967296.0 + (double)b.mag[i];
            if (b.sign < 0) d = -d;
            return d / std::pow(10.0, (double)v.decScale);
        }
    }
    return 0.0;
}

// ---------- decimal：任意精度小数 = BigInt 尾数 / 10^标度 ----------
// 标度上限 40 位：再长就不是人看的数字了。归一化只去尾随零（1.50 -> 1.5）。
static const int kDecMaxScale = 40;

static bool isDec(const Variant &v) { return v.tag == Variant::TAG_DEC; }
static const BigInt &decMant(const Variant &v) { return *std::get<std::shared_ptr<BigInt>>(v.data); }
static BigInt pow10Dec(int n) { return BigInt::powLL(BigInt::fromLL(10), n); }

Variant makeDec(BigInt mant, int scale)
{
    if (scale < 0) { mant = BigInt::mul(mant, pow10Dec(-scale)); scale = 0; }
    if (scale > kDecMaxScale)
    {
        BigInt rem;
        mant = BigInt::divMod(mant, pow10Dec(scale - kDecMaxScale), rem);
        scale = kDecMaxScale;
    }
    while (scale > 0)
    {
        BigInt rem;
        BigInt q = BigInt::divMod(mant, BigInt::fromLL(10), rem);
        if (rem.sign != 0) break;
        mant = q;
        scale--;
    }
    Variant v;
    v.data = std::make_shared<BigInt>(std::move(mant));
    v.tag = Variant::TAG_DEC;
    v.decScale = scale;
    return v;
}

// dec 之外的操作数（int / 大整数 / 字符 / 数字串）当标度 0 用
static void decParts(const Variant &v, BigInt &mant, int &scale)
{
    if (v.tag == Variant::TAG_DEC) { mant = decMant(v); scale = v.decScale; return; }
    mant = toBig(v);
    scale = 0;
}

static void decAlign(const Variant &a, const Variant &b, BigInt &A, BigInt &B, int &S)
{
    BigInt am, bm; int as = 0, bs = 0;
    decParts(a, am, as);
    decParts(b, bm, bs);
    S = std::max(as, bs);
    A = (as < S) ? BigInt::mul(am, pow10Dec(S - as)) : am;
    B = (bs < S) ? BigInt::mul(bm, pow10Dec(S - bs)) : bm;
}

static Variant decAdd(const Variant &a, const Variant &b, bool sub)
{
    BigInt A, B; int S;
    decAlign(a, b, A, B, S);
    return makeDec(sub ? BigInt::sub(A, B) : BigInt::add(A, B), S);
}

static Variant decMulDec(const Variant &a, const Variant &b)
{
    BigInt am, bm; int as = 0, bs = 0;
    decParts(a, am, as);
    decParts(b, bm, bs);
    return makeDec(BigInt::mul(am, bm), as + bs);
}

static Variant decDivDec(const Variant &a, const Variant &b)
{
    BigInt am, bm; int as = 0, bs = 0;
    decParts(a, am, as);
    decParts(b, bm, bs);
    if (bm.sign == 0) { if (g_exec) perr("divide by zero\n"); return Variant(0LL); }
    int want = std::max(as, bs) + 18;
    if (want > kDecMaxScale) want = kDecMaxScale;
    BigInt num = BigInt::mul(am, pow10Dec(bs + want));
    BigInt den = BigInt::mul(bm, pow10Dec(as));
    BigInt rem;
    BigInt q = BigInt::divMod(num, den, rem);
    return makeDec(q, want);
}

static Variant decPowDec(const Variant &a, const Variant &b)
{
    BigInt base = decMant(a);
    long long e = toInt(b);
    int scale = a.decScale;
    if (e < 0) return Variant(std::pow(toDouble(a), toDouble(b)));
    if (e > 4000000) { if (g_exec) perr("exponent too large\n"); return Variant(0LL); }
    BigInt r = BigInt::powLL(base, e);
    long long sc = (long long)scale * e;
    if (sc > kDecMaxScale)
    {
        BigInt rem;
        r = BigInt::divMod(r, pow10Dec((int)(sc - kDecMaxScale)), rem);
        sc = kDecMaxScale;
    }
    return makeDec(r, (int)sc);
}

// "123.45" -> 尾数 12345 + 标度 2；不接受指数写法（"1e5" 请先写 int(1e5)）
static bool parseDecStr(const std::string &s, BigInt &mant, int &scale)
{
    std::string t;
    for (size_t k = 0; k < s.size(); k++)
        if (s[k] != ' ' && s[k] != '\t') t += s[k];
    if (t.empty()) return false;
    bool neg = false;
    size_t i = 0;
    if (t[0] == '+' || t[0] == '-') { neg = (t[0] == '-'); i = 1; }
    std::string digits;
    int sc = 0;
    bool dot = false, any = false;
    for (; i < t.size(); i++)
    {
        char ch = t[i];
        if (ch >= '0' && ch <= '9') { digits += ch; any = true; if (dot) sc++; }
        else if (ch == '.' && !dot) dot = true;
        else return false;
    }
    if (!any || sc > kDecMaxScale) return false;
    mant = BigInt::parse(digits);
    if (neg) mant.sign = -mant.sign;
    scale = sc;
    return true;
}

static Variant toDecimalValue(const Variant &v)
{
    if (v.tag == Variant::TAG_DEC) return v;
    if (v.tag == Variant::TAG_FLOAT)
    {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.12g", std::get<double>(v.data));
        BigInt m; int s = 0;
        if (parseDecStr(buf, m, s)) return makeDec(m, s);
        return makeDec(BigInt(), 0);
    }
    if (v.tag == Variant::TAG_STR || v.tag == Variant::TAG_CHR)
    {
        std::string s = std::get<std::string>(v.data);
        BigInt m; int sc = 0;
        if (!parseDecStr(s, m, sc))
        {
            if (g_exec) perr("decimal: bad number '%s'\n", s.c_str());
            return makeDec(BigInt(), 0);
        }
        return makeDec(m, sc);
    }
    return makeDec(toBig(v), 0);
}

static std::string decToStr(const Variant &v)
{
    std::string ds = decMant(v).str();
    bool neg = (!ds.empty() && ds[0] == '-');
    std::string digits = neg ? ds.substr(1) : ds;
    int sc = v.decScale;
    std::string out;
    if (sc <= 0) out = digits;
    else if ((int)digits.size() <= sc) out = "0." + std::string(sc - (int)digits.size(), '0') + digits;
    else out = digits.substr(0, digits.size() - sc) + "." + digits.substr(digits.size() - sc);
    return neg ? ("-" + out) : out;
}

// 只要有一边是浮点，就走浮点运算（和 C++ 的类型提升一致）
bool anyFloat(const Variant &a, const Variant &b)
{
    return a.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_FLOAT;
}

// 字符串化对象时可能回调用户写的 toString()；用它挡住 toString 里再 print(this) 的递归
bool g_inToStr = false;
Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots = nullptr,
                     const std::vector<char> *given = nullptr);

std::string toStr(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT:
            if (v.isBool)
                return std::get<long long>(v.data) ? "true" : "false";
            return std::to_string(std::get<long long>(v.data));
        case Variant::TAG_BIG:
            return std::get<std::shared_ptr<BigInt>>(v.data)->str();
        case Variant::TAG_FLOAT:
        {
            char buf[64];
            snprintf(buf, sizeof(buf), "%.12g", std::get<double>(v.data));
            return std::string(buf);
        }
        case Variant::TAG_CHR:
            return std::get<std::string>(v.data);
        case Variant::TAG_STR:
            return std::get<std::string>(v.data);
        case Variant::TAG_DEC:
            return decToStr(v);
        case Variant::TAG_ARRAY:
        {
            const ArrayT &arr = arrOf(v);
            std::string out = v.isTuple ? "(" : "[";
            for (int i = 0; i < (int)arr.size(); i++)
            {
                if (i) out += ", ";
                out += toStr(arr[i]);
            }
            if (v.isTuple && arr.size() == 1) out += ",";   // 单元素元组打成 (1,)，和 (1) 区分
            out += v.isTuple ? ")" : "]";
            return out;
        }
        case Variant::TAG_DICT:
        {
            std::string out = "{";
            const DictT &d = dictOf(v);
            bool first = true;
            for (auto &k : dictKeysOrdered(d))
            {
                auto it = d.find(k);
                if (it == d.end()) continue;
                if (!first) out += ", ";
                first = false;
                out += k + ": " + toStr(it->second);
            }
            out += "}";
            return out;
        }
        case Variant::TAG_SET:
        {
            const SetT &s = setOf(v);
            std::string out;
            bool first = true;
            for (auto &k : dictKeysOrdered(s))
            {
                auto it = s.find(k);
                if (it == s.end()) continue;
                if (!first) out += ", ";
                first = false;
                out += toStr(it->second);
            }
            if (first) return "set()";   // 空集合打成 set()，和空字典 {} 区分开
            return "{" + out + "}";
        }
        case Variant::TAG_NULL:
            return "null";
        case Variant::TAG_GEN:
        {
            // 生成器打成数组：打印/拼字符串本来就要全部值，这时候把它跑完
            std::shared_ptr<GenState> gp = std::get<std::shared_ptr<GenState>>(v.data);
            if (!gp) return "[]";
            if (!g_exec) return "<gen " + gp->fname + ">";
            std::string out = "[";
            bool first = true;
            while (genNext(gp))
            {
                if (!first) out += ", ";
                first = false;
                out += toStr(gp->value);
            }
            out += "]";
            return out;
        }
        case Variant::TAG_FUNC:
        {
            const std::string &fname = std::get<std::string>(v.data);
            if (fname.size() > 7 && fname.compare(0, 7, "@bound:") == 0)
            {
                auto it = g_boundMethods.find(fname);
                if (it != g_boundMethods.end())
                    return "<func " + it->second.m + " (bound)>";
                return "<func (bound)>";
            }
            return "<func " + fname + ">";
        }
        case Variant::TAG_PTR:
        {
            const PtrT &p = std::get<PtrT>(v.data);
            if (p.isNull) return "null";          // 空指针和 null 一样看待
            std::string out = "<ptr " + p.name;
            for (auto &k : p.path) out += "[" + toStr(k) + "]";
            out += ">";
            return out;
        }
        case Variant::TAG_OBJ:
        {
            const ObjT &o = objRef(v);
            // 类里写了 func toString() -> str 就用它（print / str() / f"" / 拼字符串都吃）
            if (g_exec && !g_inToStr)
            {
                Variant self = v;
                std::vector<Variant> noArgs;
                bool found = false;
                g_inToStr = true;
                Variant r = callMethodOn(o.type, "toString", &self, noArgs, found, nullptr);
                g_inToStr = false;
                if (found) return toStr(r);
            }
            std::string out = o.type + "{";
            bool first = true;
            for (auto &kv : o.fields)
            {
                if (!first) out += ", ";
                first = false;
                out += kv.first + ": " + toStr(kv.second);
            }
            out += "}";
            return out;
        }
    }
    return "";
}

bool isTruthy(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return std::get<long long>(v.data) != 0;
        case Variant::TAG_BIG: return std::get<std::shared_ptr<BigInt>>(v.data)->sign != 0;
        case Variant::TAG_FLOAT: return std::get<double>(v.data) != 0.0;
        case Variant::TAG_CHR: return !std::get<std::string>(v.data).empty() &&
                                      utf8Decode(std::get<std::string>(v.data)) != 0;
        case Variant::TAG_STR: return !std::get<std::string>(v.data).empty();
        case Variant::TAG_ARRAY: return !arrOf(v).empty();
        case Variant::TAG_DICT: return !dictOf(v).empty();
        case Variant::TAG_SET: return !setOf(v).empty();
        case Variant::TAG_NULL: return false;
        case Variant::TAG_FUNC: return true;
        case Variant::TAG_PTR: return !std::get<PtrT>(v.data).isNull;
        case Variant::TAG_OBJ: return true;
        case Variant::TAG_GEN: return true;
        case Variant::TAG_DEC: return decMant(v).sign != 0;
    }
    return false;
}

TokenType checkKeyword(const std::string &s)
{
    if (s == "let")    return TOK_LET;
    if (s == "var")    return TOK_VAR;
    // any：动态类型，写法跟 var 等价；写在参数 / 返回类型 / 泛型约束的位置上表示「不做检查」
    if (s == "any")    return TOK_VAR;
    if (s == "int")    return TOK_INT;
    if (s == "bool")   return TOK_INT;      // bool 当 int 用：bool b = true
    if (s == "float")  return TOK_FLOAT;
    if (s == "chr")    return TOK_CHR;
    if (s == "str")    return TOK_STR;
    if (s == "string") return TOK_STR;   // 类型别名：string 和 str 完全等价
    if (s == "array")  return TOK_ARRAY;
    if (s == "print")  return TOK_PRINT;
    if (s == "input")  return TOK_INPUT;
    if (s == "if")     return TOK_IF;
    if (s == "elif")   return TOK_ELIF;
    if (s == "else")   return TOK_ELSE;
    if (s == "pass")   return TOK_PASS;
    if (s == "while")  return TOK_WHILE;
    if (s == "until")  return TOK_UNTIL;   // until cond { }：条件为假就一直转，等价 while !cond
    if (s == "repeat") return TOK_IDENT;   // 不是保留字：还能当函数名、方法名（"ab".repeat(3)）
    if (s == "loop")   return TOK_IDENT;
    if (s == "do")     return TOK_DO;
    if (s == "switch") return TOK_SWITCH;
    if (s == "case")   return TOK_CASE;
    if (s == "default") return TOK_DEFAULT;
    if (s == "func")   return TOK_FUNC;
    if (s == "funcref") return TOK_FUNC;   // 函数值类型的别名：funcref cb = f
    if (s == "return") return TOK_RETURN;
    if (s == "break")  return TOK_BREAK;
    if (s == "continue") return TOK_CONTINUE;
    if (s == "for")    return TOK_FOR;
    if (s == "foreach") return TOK_FOREACH;
    if (s == "in")     return TOK_IN;
    if (s == "null")   return TOK_NULL;
    if (s == "global") return TOK_GLOBAL;
    if (s == "fallthrough") return TOK_FALLTHROUGH;
    if (s == "try")    return TOK_TRY;
    if (s == "catch")  return TOK_CATCH;
    if (s == "import") return TOK_IMPORT;
    if (s == "namespace") return TOK_NAMESPACE;
    if (s == "dict")   return TOK_DICT;
    if (s == "void")   return TOK_VOID;
    if (s == "ptr")    return TOK_PTR;
    if (s == "const")  return TOK_CONST;
    if (s == "struct") return TOK_STRUCT;
    if (s == "class")  return TOK_CLASS;
    if (s == "enum")   return TOK_ENUM;
    if (s == "throw")  return TOK_THROW;
    if (s == "finally") return TOK_FINALLY;
    if (s == "is")     return TOK_IS;
    // Python 风格的逻辑词：和 && || ! 完全等价（同一批 token，优先级与短路语义都一致）
    if (s == "and")    return TOK_AND;
    if (s == "or")     return TOK_OR;
    if (s == "not")    return TOK_NOT;
    return TOK_IDENT;
}

// 类型关键字：在 "名字." 这种形状里允许当模块名用（import lib/str.esc 之后 str.upper("x")）
bool isTypeKwToken(TokenType t)
{
    return t == TOK_INT || t == TOK_FLOAT || t == TOK_CHR || t == TOK_STR ||
           t == TOK_ARRAY || t == TOK_DICT || t == TOK_VOID || t == TOK_PTR;
}

// 可以作为「类型写法」出现的 token：类型关键字 + 类名（IDENT）
static bool isTypeLikeTok(TokenType t)
{
    return isTypeKwToken(t) || t == TOK_FUNC || t == TOK_IDENT || t == TOK_LET || t == TOK_VAR;
}

// 处理字符串/字符里的转义：\n \t \r \0 \\ \' \" \a \b
std::string processEscapes(const std::string &raw)
{
    std::string out;
    for (size_t i = 0; i < raw.size(); i++)
    {
        if (raw[i] == '\\' && i + 1 < raw.size())
        {
            i++;
            switch (raw[i])
            {
                case 'n':  out += '\n'; break;
                case 't':  out += '\t'; break;
                case 'r':  out += '\r'; break;
                case '0':  out += '\0'; break;
                case 'a':  out += '\a'; break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case '\\': out += '\\'; break;
                case '\'': out += '\''; break;
                case '"':  out += '"';  break;
                // \u4e2d（4 位十六进制码点）/ \x41（2 位十六进制字节）
                case 'u':
                {
                    if (i + 4 < raw.size())
                    {
                        std::string hx = raw.substr(i + 1, 4);
                        bool okHex = true;
                        for (char c : hx) if (!isxdigit((unsigned char)c)) okHex = false;
                        if (okHex)
                        {
                            out += utf8Encode((long long)std::stoul(hx, nullptr, 16));
                            i += 4;
                            break;
                        }
                    }
                    out += "\\u";
                    break;
                }
                case 'x':
                {
                    if (i + 2 < raw.size())
                    {
                        std::string hx = raw.substr(i + 1, 2);
                        bool okHex = true;
                        for (char c : hx) if (!isxdigit((unsigned char)c)) okHex = false;
                        if (okHex)
                        {
                            out += (char)std::stoul(hx, nullptr, 16);
                            i += 2;
                            break;
                        }
                    }
                    out += "\\x";
                    break;
                }
                default:
                    out += '\\';
                    out += raw[i];
                    break;
            }
        }
        else
        {
            out += raw[i];
        }
    }
    return out;
}

// 最近一次「块头 + 冒号」那一行的行首缩进：报错时用来告诉用户下一行缩进是不是没加深
int g_colonIndent = 0;
// 当前这一行的行首缩进宽度（换行时更新）
int g_lineIndent = 0;

// 所有模板（class / struct / func）声明过的类型参数名（T、U、K、V ……）。
// 用途：泛型类的方法体里 `T v = ...` / `T v;` 也能当变量声明解析，不必真的实例化才知道 T 是什么。
std::set<std::string> g_typeParamNames;

static bool isTypeParamName(const std::string &n)
{
    return !n.empty() && g_typeParamNames.count(n) > 0;
}

// ---------- 词法 ----------
// 这些关键字开头的行，行尾是冒号时意味着「下一行开始一个缩进块」。
// 用来区分「真的块头 + 冒号」和多行字典字面量里的 `"key":`（后者的行首是字符串/名字，不是块头）。
static bool isBlockHeadTok(TokenType t)
{
    switch (t)
    {
    case TOK_IF: case TOK_ELIF: case TOK_ELSE:
    case TOK_WHILE: case TOK_UNTIL: case TOK_FOR: case TOK_FOREACH: case TOK_DO:
    case TOK_REPEAT: case TOK_LOOP:
    case TOK_TRY: case TOK_CATCH: case TOK_FINALLY:
    case TOK_FUNC:
    case TOK_CLASS: case TOK_STRUCT: case TOK_ENUM:
        return true;
    // case / default / switch 刻意不在这里：switch 的 case 体是「读到下一个 case 或 } 为止」，
    // 不靠缩进分层，给它们发 INDENT 反而会把 case 体读坏
    default:
        return false;
    }
}
