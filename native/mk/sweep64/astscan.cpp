// mk/sweep64/astscan.cpp - streaming filter over clang's text AST dump (-Xclang -ast-dump)
// for the 64-bit / ARM / clang sweep (mk/sweep64.py, PLAN_1TO1.md 2.9).
//
//   clang++ <flags> -fsyntax-only -Xclang -ast-dump X.cpp | astscan > findings.txt
//
// The dump prints every node on one line; source locations are delta-encoded (a full
// "path:line:col" only when the file changes, "line:L:C" when the line changes, "col:C"
// otherwise), so the current file/line is tracked across every location token in order, the
// way clang's TextNodeDumper::dumpLocation writes them (spelling locations: code expanded from
// a macro is located in the macro definition, so sizeof findings also name the location of
// their operand, which is the macro argument at the call site). Nodes in absolute paths (SDK
// and toolchain headers) are not reported; the build's compile commands use relative paths.
//
// Findings, one per line, tab separated: KIND, file:line, enclosing function, details.
//   SIZEOF_PTR    sizeof of a pointer type / pointer expression (4 bytes on Win32, 8 here)
//   SIZEOF_LONG   sizeof of long / unsigned long (4 on Win32, 8 here)
//   F2U           floating -> unsigned integral conversion, implicit or explicit. A negative value
//                 is undefined in C++: MSVC x86 converts through a 64-bit integer (__ftol2) and
//                 wraps it; clang/arm64 saturates it to 0 (fcvtzu) for 32/64-bit targets and in
//                 vectorized code; a scalar 8/16-bit cast happens to use fcvtzs (low byte kept).
//                 Write (uintN)(__int64)f where the value can be negative.
//   PTRTRUNC      pointer -> integer -> <= 32-bit integer (explicit truncation through
//                 intptr_t/size_t/long, e.g. (uint32)(intptr_t)p - fix_casts kind (b))
//   PUN           pointer storage reinterpreted as a 32-bit integer or the reverse
//                 ((DWORD*)&ptr, (void**)&dw, (DWORD&)ptr)
//   LONG_DECL     field / variable / parameter / return declared with spelled long or
//                 unsigned long (32-bit in MSVC)
//   UNION_PTR_INT union holding a pointer next to a 4-byte integer (pointer <-> int punning)
//   CALL_ORDER    call / construction with two or more arguments that read from a message or
//                 stream (->ReadX / .ReadX) or draw random numbers (rand, GetRandom*): MSVC x86
//                 evaluates arguments right to left, clang (Itanium ABI) left to right, so the
//                 values land in different parameters
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>

typedef std::string_view sv;

static std::string g_file = "?";
static long g_line = 0;
static bool g_fileReportable = false;

static bool startsWith(sv s, sv p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }
static bool isDigit(char c) { return c >= '0' && c <= '9'; }
static bool isIdent(char c) { return isalnum((unsigned char)c) || c == '_'; }

static bool isLocToken(sv t)
{
    if (startsWith(t, "line:") || startsWith(t, "col:")) return true;
    size_t c2 = t.rfind(':');
    if (c2 == sv::npos || c2 == 0 || c2 + 1 >= t.size()) return false;
    size_t c1 = t.rfind(':', c2 - 1);
    if (c1 == sv::npos || c1 + 1 >= c2) return false;
    for (size_t i = c1 + 1; i < c2; ++i) if (!isDigit(t[i])) return false;
    for (size_t i = c2 + 1; i < t.size(); ++i) if (!isDigit(t[i])) return false;
    return true;
}

// one location token ("path:L:C", "line:L:C", "col:C", "<invalid sloc>", "<built-in>:L:C")
static void applyLoc(sv tok)
{
    while (!tok.empty() && tok[0] == ' ') tok.remove_prefix(1);
    if (tok.empty() || startsWith(tok, "<invalid sloc>") || startsWith(tok, "col:")) return;
    if (startsWith(tok, "line:")) { g_line = atol(tok.data() + 5); return; }
    size_t c2 = tok.rfind(':');
    if (c2 == sv::npos || c2 == 0) return;
    size_t c1 = tok.rfind(':', c2 - 1);
    if (c1 == sv::npos) return;
    for (size_t i = c1 + 1; i < c2; ++i) if (!isDigit(tok[i])) return;
    sv f = tok.substr(0, c1);
    if (f != sv(g_file)) {
        g_file.assign(f.data(), f.size());
        g_fileReportable = !g_file.empty() && g_file[0] != '/' && g_file[0] != '<';
    }
    g_line = atol(tok.data() + c1 + 1);
}

// 'sugared':'canonical' or 'type' starting the search at pos
static void quotedTypes(sv s, size_t pos, sv &sug, sv &can)
{
    sug = sv(); can = sv();
    size_t a = s.find('\'', pos);
    if (a == sv::npos) return;
    size_t b = s.find('\'', a + 1);
    if (b == sv::npos) return;
    sug = s.substr(a + 1, b - a - 1);
    if (b + 2 < s.size() && s[b + 1] == ':' && s[b + 2] == '\'') {
        size_t c = s.find('\'', b + 3);
        if (c != sv::npos) can = s.substr(b + 3, c - b - 3);
    }
    if (can.empty()) can = sug;
}

static std::string typeInfo(sv sug, sv can)
{
    std::string r(sug);
    if (can != sug) { r += " = "; r += can; }
    return r;
}

static sv stripCV(sv t)
{
    for (;;) {
        bool ch = false;
        while (!t.empty() && t.back() == ' ') { t.remove_suffix(1); ch = true; }
        const char *suf[] = { "const", "volatile", "__restrict", "restrict" };
        for (const char *x : suf) {
            size_t n = strlen(x);
            if (t.size() > n && t.compare(t.size() - n, n, x) == 0 && !isIdent(t[t.size() - n - 1])) { t.remove_suffix(n); ch = true; }
        }
        if (!ch) break;
    }
    for (;;) {
        if (startsWith(t, "const ")) t.remove_prefix(6);
        else if (startsWith(t, "volatile ")) t.remove_prefix(9);
        else break;
    }
    return t;
}

static bool isPointerType(sv canon)
{
    sv t = stripCV(canon);
    if (t.empty()) return false;
    if (t.back() == '*') return true;
    return t.find("(*)") != sv::npos || t.find("(^)") != sv::npos || t.find("::*") != sv::npos;
}

static bool pointeeOf(sv canon, sv &pointee)
{
    sv t = stripCV(canon);
    if (t.empty() || t.back() != '*') return false;
    t.remove_suffix(1);
    pointee = stripCV(t);
    return true;
}

// spelled 'long' that is not 'long long' / 'long double'
static bool hasPlainLong(sv s)
{
    size_t p = 0;
    while ((p = s.find("long", p)) != sv::npos) {
        bool l = p == 0 || !isIdent(s[p - 1]);
        bool r = p + 4 >= s.size() || !isIdent(s[p + 4]);
        if (l && r) {
            bool prevLong = p >= 5 && s.compare(p - 5, 5, "long ") == 0;
            bool nextLL = s.compare(p + 4, 5, " long") == 0 || s.compare(p + 4, 7, " double") == 0;
            if (!prevLong && !nextLL) return true;
        }
        p += 4;
    }
    return false;
}

static bool isInt32ish(sv t0)
{
    sv t = stripCV(t0);
    return t == "int" || t == "unsigned int" || t == "float";
}

static bool isNarrowInt(sv t0)
{
    sv t = stripCV(t0);
    return t == "int" || t == "unsigned int" || t == "short" || t == "unsigned short" || t == "char" ||
           t == "signed char" || t == "unsigned char" || t == "wchar_t" || t == "char16_t" || t == "bool";
}

static bool isUnsignedIntegral(sv t0)
{
    sv t = stripCV(t0);
    return startsWith(t, "unsigned ") || t == "wchar_t" || t == "char16_t" || t == "char32_t";
}

struct Loc { std::string file; long line = 0; };
static std::string locStr(const Loc &l) { return l.file + ":" + std::to_string(l.line); }

struct FuncEntry { int depth; std::string name; };
struct CallFrame { int depth; int child; int firstArg; unsigned long long mask; int reads; std::string loc, func, callee; };
struct UnionEntry { int depth; std::string loc; std::string name; bool hasPtr = false; bool hasInt32 = false; std::string fields; };

static void out(const char *kind, const std::string &loc, const std::string &func, const std::string &info)
{
    printf("%s\t%s\t%s\t%s\n", kind, loc.c_str(), func.empty() ? "-" : func.c_str(), info.c_str());
}

int main()
{
    static char buf[1 << 16];
    setvbuf(stdin, nullptr, _IOFBF, 1 << 20);
    std::string lineStore;
    std::vector<FuncEntry> funcs;
    std::vector<UnionEntry> unions;
    std::vector<CallFrame> calls;
    std::unordered_map<std::string, std::string> recordNames; // decl address -> class name
    const std::string emptyName;

    bool pendSizeof = false, pendSizeofDone = false, pendSizeofHasOperand = false; int pendSizeofDepth = 0;
    Loc pendSizeofLoc, pendSizeofOperand;
    std::string pendSizeofFunc, pendSizeofKind, pendSizeofInfo;
    bool pendTrunc = false; int pendTruncDepth = 0; std::string pendTruncLoc, pendTruncFunc, pendTruncType;
    bool pendBit = false, pendBitLV = false; int pendBitDepth = 0; std::string pendBitLoc, pendBitFunc, pendBitDst;

    auto flushSizeof = [&]() {
        std::string where = locStr(pendSizeofLoc);
        if (pendSizeofHasOperand) where += " (operand " + locStr(pendSizeofOperand) + ")";
        out(pendSizeofKind.c_str(), where, pendSizeofFunc, pendSizeofInfo);
        pendSizeof = false;
    };

    while (fgets(buf, sizeof(buf), stdin)) {
        size_t len = strlen(buf);
        lineStore.assign(buf, len);
        while (len > 0 && buf[len - 1] != '\n' && fgets(buf, sizeof(buf), stdin)) {
            len = strlen(buf);
            lineStore.append(buf, len);
        }
        while (!lineStore.empty() && (lineStore.back() == '\n' || lineStore.back() == '\r')) lineStore.pop_back();
        sv line(lineStore);

        size_t k = 0;
        while (k < line.size() && (line[k] == '|' || line[k] == ' ' || line[k] == '-' || line[k] == '`')) ++k;
        if (k >= line.size() || !isalpha((unsigned char)line[k])) continue;
        int depth = (int)(k / 2);
        size_t sp = line.find(' ', k);
        sv kind = line.substr(k, sp == sv::npos ? sv::npos : sp - k);

        while (!funcs.empty() && funcs.back().depth >= depth) funcs.pop_back();
        while (!unions.empty() && unions.back().depth >= depth) {
            UnionEntry &u = unions.back();
            if (u.hasPtr && u.hasInt32) out("UNION_PTR_INT", u.loc, "-", u.name + " {" + u.fields + "}");
            unions.pop_back();
        }

        while (!calls.empty() && calls.back().depth >= depth) {
            CallFrame &c = calls.back();
            if (c.reads >= 2)
                out("CALL_ORDER", c.loc, c.func, (c.callee.empty() ? std::string("?") : c.callee) + ": " +
                    std::to_string(c.reads) + " arguments read a message/stream or draw random numbers");
            calls.pop_back();
        }
        if (!calls.empty() && calls.back().depth == depth - 1) ++calls.back().child;
        {
            bool isRead = false;
            if (kind == "MemberExpr") {
                size_t r = line.find(" ->Read");
                if (r == sv::npos) r = line.find(" .Read");
                isRead = r != sv::npos;
                if (!calls.empty() && calls.back().child == 0 && calls.back().callee.empty()) {
                    size_t a = line.find(" ->"), b = line.find(" .");
                    size_t m = a != sv::npos ? a + 3 : (b != sv::npos ? b + 2 : sv::npos);
                    if (m != sv::npos) {
                        size_t e = line.find(' ', m);
                        calls.back().callee.assign(line.substr(m, e == sv::npos ? sv::npos : e - m));
                    }
                }
            } else if (kind == "DeclRefExpr") {
                size_t f = line.find(" Function 0x");
                if (f != sv::npos) {
                    size_t q = line.find('\'', f);
                    size_t q2 = q == sv::npos ? sv::npos : line.find('\'', q + 1);
                    if (q2 != sv::npos) {
                        sv nm = line.substr(q + 1, q2 - q - 1);
                        isRead = nm == "rand" || startsWith(nm, "GetRandom");
                        if (!calls.empty() && calls.back().child == 0 && calls.back().callee.empty())
                            calls.back().callee.assign(nm);
                    }
                }
            }
            if (isRead)
                for (CallFrame &c : calls)
                    if (c.child >= c.firstArg && c.child < 64 && !(c.mask & (1ull << c.child))) { c.mask |= 1ull << c.child; ++c.reads; }
        }

        // location range: first " <" after the node kind (skips "prev 0x.."/"parent 0x..")
        Loc nodeLoc; bool haveNodeLoc = false;
        size_t after = sv::npos;
        size_t lt = line.find(" <", k);
        if (lt != sv::npos && !(lt + 3 < line.size() && line[lt + 2] == '<' && line[lt + 3] == '<')) {
            size_t p = lt + 2; int nest = 1;
            for (; p < line.size() && nest > 0; ++p) {
                if (line[p] == '<') ++nest;
                else if (line[p] == '>') --nest;
            }
            sv range = line.substr(lt + 2, (p - 1) - (lt + 2));
            size_t comma = sv::npos; int n2 = 0;
            for (size_t i = 0; i + 1 < range.size(); ++i) {
                if (range[i] == '<') ++n2; else if (range[i] == '>') --n2;
                else if (n2 == 0 && range[i] == ',' && range[i + 1] == ' ') { comma = i; break; }
            }
            sv t0 = comma == sv::npos ? range : range.substr(0, comma);
            bool looksLoc = isLocToken(t0) || startsWith(t0, "<invalid sloc>") || startsWith(t0, "<scratch space>") ||
                            startsWith(t0, "<built-in>");
            if (looksLoc) {
                applyLoc(t0);
                nodeLoc.line = g_line; haveNodeLoc = true;
                if (g_fileReportable) nodeLoc.file = g_file;
                if (comma != sv::npos) applyLoc(range.substr(comma + 2));
                after = p;
                if (after < line.size() && line[after] == ' ') {
                    size_t e = line.find(' ', after + 1);
                    sv t = line.substr(after + 1, e == sv::npos ? sv::npos : e - after - 1);
                    if (isLocToken(t)) { applyLoc(t); after = e == sv::npos ? line.size() : e; }
                }
            }
        }
        if (!haveNodeLoc) { nodeLoc.line = g_line; if (g_fileReportable) nodeLoc.file = g_file; }
        bool rep = !nodeLoc.file.empty();

        // ---- pending child checks --------------------------------------------------------------
        if (pendSizeof) {
            if (depth == pendSizeofDepth + 1 && !pendSizeofDone) {
                sv sug, can; quotedTypes(line, k, sug, can);
                if (isPointerType(can)) pendSizeofKind = "SIZEOF_PTR";
                else if (hasPlainLong(can)) pendSizeofKind = "SIZEOF_LONG";
                pendSizeofInfo = typeInfo(sug, can);
                pendSizeofDone = true;
                if (pendSizeofKind.empty()) pendSizeof = false;
            }
            if (pendSizeof && depth > pendSizeofDepth && !pendSizeofHasOperand && haveNodeLoc && rep &&
                (nodeLoc.line != pendSizeofLoc.line || nodeLoc.file != pendSizeofLoc.file)) {
                pendSizeofOperand = nodeLoc; pendSizeofHasOperand = true;
            }
            if (pendSizeof && depth <= pendSizeofDepth) flushSizeof();
        }
        if (pendTrunc) {
            if (depth == pendTruncDepth + 1) {
                bool transparent = kind == "ParenExpr" || line.find("<NoOp>") != sv::npos;
                if (line.find("<PointerToIntegral>") != sv::npos) {
                    sv sug, can; quotedTypes(line, k, sug, can);
                    out("PTRTRUNC", pendTruncLoc, pendTruncFunc, "to " + pendTruncType + " via " + typeInfo(sug, can));
                    pendTrunc = false;
                } else if (transparent) pendTruncDepth = depth;
                else pendTrunc = false;
            } else if (depth <= pendTruncDepth) pendTrunc = false;
        }
        if (pendBit) {
            if (depth == pendBitDepth + 1) {
                sv sug, can; quotedTypes(line, k, sug, can);
                if (kind == "ParenExpr") pendBitDepth = depth;
                else {
                    sv dst(pendBitDst), sp2, dp;
                    if (pendBitLV) {
                        if ((isPointerType(can) && isInt32ish(dst)) || (isInt32ish(can) && isPointerType(dst)))
                            out("PUN", pendBitLoc, pendBitFunc, "lvalue " + std::string(sug) + " as " + pendBitDst);
                    } else if (pointeeOf(can, sp2) && pointeeOf(dst, dp)) {
                        if ((isPointerType(sp2) && isInt32ish(dp)) || (isInt32ish(sp2) && isPointerType(dp)))
                            out("PUN", pendBitLoc, pendBitFunc, std::string(sug) + " -> " + pendBitDst);
                    }
                    pendBit = false;
                }
            } else if (depth <= pendBitDepth) pendBit = false;
        }

        // ---- scopes ----------------------------------------------------------------------------
        sv rest = after != sv::npos && after < line.size() ? line.substr(after) : sv();
        if (kind == "CXXRecordDecl" || kind == "RecordDecl" || kind == "ClassTemplateSpecializationDecl") {
            size_t ae = line.find(' ', sp + 1);
            std::string addr(line.substr(sp + 1, ae - sp - 1));
            const char *kw[] = { " class ", " struct ", " union " };
            for (const char *w : kw) {
                size_t q = rest.find(w);
                if (q == sv::npos) continue;
                size_t s = q + strlen(w);
                size_t e = rest.find(' ', s);
                std::string name(rest.substr(s, e == sv::npos ? sv::npos : e - s));
                if (name == "definition") name = "(anonymous)";
                recordNames[addr] = name;
                if (strcmp(w, " union ") == 0 && rest.find("definition") != sv::npos && rep)
                    unions.push_back(UnionEntry{depth, locStr(nodeLoc), name});
                break;
            }
            continue;
        }
        if (kind == "FunctionDecl" || kind == "CXXMethodDecl" || kind == "CXXConstructorDecl" ||
            kind == "CXXDestructorDecl" || kind == "CXXConversionDecl") {
            size_t q = rest.find('\'');
            sv head = rest.substr(0, q);
            sv name;
            size_t p = 0;
            while (p < head.size()) {
                while (p < head.size() && head[p] == ' ') ++p;
                size_t e = head.find(' ', p);
                sv t = head.substr(p, e == sv::npos ? sv::npos : e - p);
                if (!t.empty() && t != "used" && t != "referenced" && t != "implicit" && t != "invalid" &&
                    t != "constexpr" && t != "static" && t != "inline" && t != "virtual" && t != "extern" && t != "friend")
                    name = t;
                if (e == sv::npos) break;
                p = e + 1;
            }
            std::string nm(name);
            size_t pp = line.find(" parent ");
            if (pp != sv::npos && pp < lt) {
                size_t ae = line.find(' ', pp + 8);
                auto it = recordNames.find(std::string(line.substr(pp + 8, ae - pp - 8)));
                if (it != recordNames.end()) nm = it->second + "::" + nm;
            }
            funcs.push_back(FuncEntry{depth, nm});
            if (rep && line.find(" implicit ") == sv::npos) {
                sv sug, can; quotedTypes(rest, 0, sug, can);
                size_t paren = sug.find('(');
                sv ret = paren == sv::npos ? sug : sug.substr(0, paren);
                if (hasPlainLong(ret)) out("LONG_DECL", locStr(nodeLoc), nm, "return " + std::string(ret));
            }
            continue;
        }

        if (kind == "CallExpr" || kind == "CXXMemberCallExpr" || kind == "CXXConstructExpr" || kind == "CXXTemporaryObjectExpr") {
            CallFrame c{depth, -1, (kind == "CallExpr" || kind == "CXXMemberCallExpr") ? 1 : 0, 0, 0, std::string(), std::string(), std::string()};
            if (rep) {
                c.loc = locStr(nodeLoc);
                c.func = funcs.empty() ? emptyName : funcs.back().name;
                if (c.firstArg == 0) { sv sug, can; quotedTypes(line, k, sug, can); c.callee.assign(sug); }
            } else c.reads = -1000; // not reported
            calls.push_back(c);
        }

        if (!rep) continue;
        const std::string &fn = funcs.empty() ? emptyName : funcs.back().name;

        // ---- node rules ------------------------------------------------------------------------
        if (kind == "UnaryExprOrTypeTraitExpr") {
            size_t s = line.find(" sizeof", k);
            if (s != sv::npos && (s + 7 == line.size() || line[s + 7] == ' ')) {
                if (s + 7 < line.size()) {
                    sv sug, can; quotedTypes(line, s + 7, sug, can);
                    if (isPointerType(can)) out("SIZEOF_PTR", locStr(nodeLoc), fn, typeInfo(sug, can));
                    else if (hasPlainLong(can)) out("SIZEOF_LONG", locStr(nodeLoc), fn, typeInfo(sug, can));
                } else {
                    pendSizeof = true; pendSizeofDone = false; pendSizeofDepth = depth; pendSizeofLoc = nodeLoc;
                    pendSizeofFunc = fn; pendSizeofKind.clear(); pendSizeofInfo.clear(); pendSizeofHasOperand = false;
                }
            }
            continue;
        }
        bool isCast = kind == "ImplicitCastExpr" || kind == "CStyleCastExpr" || kind == "CXXStaticCastExpr" ||
                      kind == "CXXFunctionalCastExpr" || kind == "CXXReinterpretCastExpr";
        if (isCast) {
            sv sug, can; quotedTypes(line, k, sug, can);
            if (line.find("<FloatingToIntegral>") != sv::npos && isUnsignedIntegral(can))
                out("F2U", locStr(nodeLoc), fn,
                    std::string(kind == "ImplicitCastExpr" && line.find("part_of_explicit_cast") == sv::npos ? "implicit " : "explicit ") + typeInfo(sug, can));
            if (line.find("<IntegralCast>") != sv::npos && isNarrowInt(can)) {
                pendTrunc = true; pendTruncDepth = depth; pendTruncLoc = locStr(nodeLoc); pendTruncFunc = fn;
                pendTruncType = typeInfo(sug, can);
            }
            if (line.find("<BitCast>") != sv::npos || line.find("<LValueBitCast>") != sv::npos) {
                pendBit = true; pendBitDepth = depth; pendBitLoc = locStr(nodeLoc); pendBitFunc = fn;
                pendBitDst.assign(can.data(), can.size());
                pendBitLV = line.find("<LValueBitCast>") != sv::npos;
            }
            continue;
        }
        if (kind == "FieldDecl" || kind == "VarDecl" || kind == "ParmVarDecl") {
            size_t q = rest.find('\'');
            if (q != sv::npos) {
                sv head = rest.substr(0, q);
                sv sug, can; quotedTypes(rest, q, sug, can);
                while (!head.empty() && head.back() == ' ') head.remove_suffix(1);
                size_t ls = head.rfind(' ');
                sv name = ls == sv::npos ? head : head.substr(ls + 1);
                if (hasPlainLong(sug) && line.find(" implicit ") == sv::npos)
                    out("LONG_DECL", locStr(nodeLoc), fn, std::string(kind) + " " + std::string(name) + " '" + std::string(sug) + "'");
                if (kind == "FieldDecl" && !unions.empty() && unions.back().depth == depth - 1) {
                    UnionEntry &u = unions.back();
                    if (isPointerType(can)) u.hasPtr = true;
                    sv c = stripCV(can);
                    if (c == "int" || c == "unsigned int") u.hasInt32 = true;
                    if (!u.fields.empty()) u.fields += "; ";
                    u.fields += std::string(sug) + " " + std::string(name);
                }
            }
        }
    }
    if (pendSizeof && !pendSizeofKind.empty()) flushSizeof();
    while (!calls.empty()) {
        CallFrame &c = calls.back();
        if (c.reads >= 2)
            out("CALL_ORDER", c.loc, c.func, (c.callee.empty() ? std::string("?") : c.callee) + ": " +
                std::to_string(c.reads) + " arguments read a message/stream or draw random numbers");
        calls.pop_back();
    }
    while (!unions.empty()) {
        UnionEntry &u = unions.back();
        if (u.hasPtr && u.hasInt32) out("UNION_PTR_INT", u.loc, "-", u.name + " {" + u.fields + "}");
        unions.pop_back();
    }
    return 0;
}
