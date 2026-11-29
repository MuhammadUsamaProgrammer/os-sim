// syslab.cpp - System Call Laboratory: lexer, compiler (C subset -> stack bytecode) and the
// multi-process interpreter (process table, system calls, dispatcher, clock, shell model).
// See syslab.h for the overview. Everything is deterministic and single-threaded.
#include "syslab.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <sstream>

namespace syslab {

// =================================================================== names

const char* builtinName(Builtin b) {
    switch (b) {
        case Builtin::Printf: return "printf"; case Builtin::Puts: return "puts"; case Builtin::Perror: return "perror";
        case Builtin::Fflush: return "fflush"; case Builtin::Fork: return "fork"; case Builtin::Getpid: return "getpid";
        case Builtin::Getppid: return "getppid"; case Builtin::Sleep: return "sleep"; case Builtin::Wait: return "wait";
        case Builtin::Waitpid: return "waitpid"; case Builtin::Exit: return "exit"; case Builtin::UExit: return "_exit";
        case Builtin::Wifexited: return "WIFEXITED"; case Builtin::Wexitstatus: return "WEXITSTATUS";
        case Builtin::Wifsignaled: return "WIFSIGNALED"; case Builtin::Wtermsig: return "WTERMSIG";
        case Builtin::Execl: return "execl"; case Builtin::Execlp: return "execlp"; case Builtin::Execv: return "execv";
        case Builtin::Execvp: return "execvp";
    }
    return "?";
}

const char* pstateName(PState s) {
    switch (s) {
        case PState::Ready: return "Ready"; case PState::Running: return "Running"; case PState::Waiting: return "Waiting";
        case PState::Sleeping: return "Sleeping"; case PState::Zombie: return "Zombie"; case PState::Reaped: return "Reaped";
    }
    return "?";
}

char psStat(PState s) {
    switch (s) {
        case PState::Ready: case PState::Running: return 'R';
        case PState::Waiting: case PState::Sleeping: return 'S';
        case PState::Zombie: return 'Z';
        case PState::Reaped: return 'X';
    }
    return '?';
}

const char* policyName(Policy p) {
    switch (p) {
        case Policy::ParentFirst: return "Automatic: parent first (run until blocked)";
        case Policy::ChildFirst: return "Automatic: child first (run until blocked)";
        case Policy::RoundRobin: return "Automatic: round robin (quantum in instructions)";
        case Policy::Seeded: return "Seeded interleaving (reproducible random order)";
        case Policy::Manual: return "Manual: you pick the process";
    }
    return "?";
}

const char* evName(Ev e) {
    switch (e) {
        case Ev::Launch: return "launch"; case Ev::Fork: return "fork"; case Ev::ForkFail: return "fork failed";
        case Ev::Output: return "output"; case Ev::Call: return "call"; case Ev::Sleep: return "sleep";
        case Ev::Wake: return "wake"; case Ev::WaitBlock: return "wait (blocked)"; case Ev::WaitReap: return "wait (reaped)";
        case Ev::WaitNoChild: return "wait (no child)"; case Ev::WaitNoHang: return "waitpid (WNOHANG)";
        case Ev::Exit: return "exit"; case Ev::Reparent: return "re-parent"; case Ev::Reap: return "reap";
        case Ev::ExecOk: return "exec"; case Ev::ExecFail: return "exec failed"; case Ev::Shell: return "shell";
        case Ev::Clock: return "clock"; case Ev::Limit: return "limit"; case Ev::Fault: return "fault";
        case Ev::Stmt: return "instruction"; case Ev::CopyOnWrite: return "copy-on-write"; case Ev::Warning: return "warning";
    }
    return "?";
}

CompileError::CompileError(int l, int c, const std::string& msg)
    : std::invalid_argument("line " + std::to_string(l) + ", column " + std::to_string(c) + ": " + msg), line(l), col(c) {}

std::vector<int> Program::stmtLines() const {
    std::vector<int> v;
    for (const Instr& in : code)
        if (in.op == Op::Stmt && (v.empty() || v.back() != in.a)) v.push_back(in.a);
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

int Proc::line() const {
    if (state == PState::Zombie || state == PState::Reaped) return exitLine;
    if (!image || image->code.empty()) return 0;
    return image->code[std::min<size_t>(pc, image->code.size() - 1)].line;
}

const Proc* State::find(int pid) const {
    for (const Proc& p : procs) if (p.pid == pid) return &p;
    return nullptr;
}
Proc* State::find(int pid) {
    for (Proc& p : procs) if (p.pid == pid) return &p;
    return nullptr;
}

Counts State::counts() const {
    Counts c;
    for (const Proc& p : procs) {
        if (p.system || p.state == PState::Reaped) continue;
        ++c.existing;
        switch (p.state) {
            case PState::Ready: ++c.ready; break;
            case PState::Running: ++c.running; break;
            case PState::Waiting: ++c.waiting; break;
            case PState::Sleeping: ++c.sleeping; break;
            case PState::Zombie: ++c.zombie; break;
            default: break;
        }
    }
    return c;
}

std::string supportedSyntaxText() {
    return
        "Supported C subset (educational interpreter - no real compilation, no real processes):\n"
        "  #include lines (ignored), int main() / int main(void) / void main()\n"
        "  types: int, pid_t, long, short, unsigned (all integers); char *s = \"text\"; char *args[] = {\"ls\", \"-l\", NULL};\n"
        "  statements: declarations, assignment (= += -= *= /= %=), ++ / --, if / else if / else,\n"
        "              bounded for and while loops, break, continue, return, blocks { }\n"
        "  expressions: + - * / % ! unary -, == != < <= > >=, && || (short-circuit), ?:, casts (int) / (pid_t)\n"
        "  output: printf (%d %i %u %ld %x %c %s %% with width), puts, perror, fflush(stdout)\n"
        "  process calls: fork, getpid, getppid, sleep, wait(NULL) / wait(&status), waitpid(pid, &status, 0 | WNOHANG),\n"
        "                 exit, _exit, WIFEXITED, WEXITSTATUS, WIFSIGNALED, WTERMSIG, errno,\n"
        "                 execl, execlp (argument list ending with NULL), execv, execvp (char *args[] array)\n"
        "  constants: NULL, WNOHANG, EXIT_SUCCESS, EXIT_FAILURE, stdout, stderr\n"
        "Not supported: other functions, pointers (except &status), arrays of int, structs, switch, do-while, goto,\n"
        "  signals, real file I/O, macros (#define). Output is written unbuffered (terminal model).";
}

// =================================================================== lexer

namespace {

enum class T { Ident, Num, Str, Punct, End };
struct Tok { T t = T::End; std::string s; long long v = 0; int line = 1, col = 1; };

std::vector<Tok> lex(const std::string& src) {
    std::vector<Tok> out;
    int line = 1, col = 1;
    size_t i = 0, n = src.size();
    bool lineStart = true;
    auto adv = [&](size_t k = 1) {
        for (size_t j = 0; j < k && i < n; ++j, ++i) {
            if (src[i] == '\n') { ++line; col = 1; lineStart = true; }
            else ++col;
        }
    };
    while (i < n) {
        char c = src[i];
        if (c == '\n' || c == ' ' || c == '\t' || c == '\r') { adv(); continue; }
        if (c == '#' && lineStart) {
            size_t e = src.find('\n', i);
            std::string d = src.substr(i, e == std::string::npos ? std::string::npos : e - i);
            std::string t = d.substr(1);
            t.erase(0, t.find_first_not_of(" \t"));
            if (t.rfind("include", 0) != 0)
                throw CompileError(line, col, "only #include directives are supported (found '" + d.substr(0, 30) + "')");
            adv(d.size());
            continue;
        }
        lineStart = false;
        if (c == '/' && i + 1 < n && src[i + 1] == '/') { while (i < n && src[i] != '\n') adv(); continue; }
        if (c == '/' && i + 1 < n && src[i + 1] == '*') {
            int l0 = line, c0 = col;
            adv(2);
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) adv();
            if (i + 1 >= n) throw CompileError(l0, c0, "unterminated /* comment");
            adv(2);
            continue;
        }
        Tok t;
        t.line = line; t.col = col;
        if (std::isalpha((unsigned char)c) || c == '_') {
            size_t j = i;
            while (j < n && (std::isalnum((unsigned char)src[j]) || src[j] == '_')) ++j;
            t.t = T::Ident; t.s = src.substr(i, j - i);
            adv(j - i);
        } else if (std::isdigit((unsigned char)c)) {
            size_t j = i;
            long long v = 0;
            if (c == '0' && j + 1 < n && (src[j + 1] == 'x' || src[j + 1] == 'X')) {
                j += 2;
                if (j >= n || !std::isxdigit((unsigned char)src[j])) throw CompileError(line, col, "invalid hexadecimal number");
                while (j < n && std::isxdigit((unsigned char)src[j])) {
                    char h = (char)std::tolower(src[j]);
                    v = v * 16 + (std::isdigit((unsigned char)h) ? h - '0' : h - 'a' + 10);
                    if (v > 0x7fffffff) throw CompileError(line, col, "number too large");
                    ++j;
                }
            } else {
                while (j < n && std::isdigit((unsigned char)src[j])) {
                    v = v * 10 + (src[j] - '0');
                    if (v > 2147483647LL) throw CompileError(line, col, "number too large (integers are 32-bit)");
                    ++j;
                }
            }
            while (j < n && (src[j] == 'L' || src[j] == 'l' || src[j] == 'U' || src[j] == 'u')) ++j;
            if (j < n && (std::isalpha((unsigned char)src[j]) || src[j] == '.'))
                throw CompileError(line, col, "invalid number (floating point is not supported)");
            t.t = T::Num; t.v = v; t.s = src.substr(i, j - i);
            adv(j - i);
        } else if (c == '"' || c == '\'') {
            char q = c;
            std::string val;
            size_t j = i + 1;
            while (true) {
                if (j >= n || src[j] == '\n') throw CompileError(line, col, q == '"' ? "unterminated string literal" : "unterminated character literal");
                if (src[j] == q) break;
                if (src[j] == '\\') {
                    if (j + 1 >= n) throw CompileError(line, col, "bad escape sequence");
                    char e = src[j + 1];
                    switch (e) {
                        case 'n': val += '\n'; break; case 't': val += '\t'; break; case 'r': val += '\r'; break;
                        case '\\': val += '\\'; break; case '"': val += '"'; break; case '\'': val += '\''; break;
                        case '0': val += '\0'; break;
                        default: throw CompileError(line, col + (int)(j - i), std::string("unsupported escape sequence \\") + e);
                    }
                    j += 2;
                } else val += src[j++];
            }
            if (q == '\'') {
                if (val.size() != 1) throw CompileError(line, col, "a character literal must hold exactly one character");
                t.t = T::Num; t.v = (unsigned char)val[0];
            } else { t.t = T::Str; t.s = val; }
            adv(j + 1 - i);
        } else {
            static const char* multi[] = {"++", "--", "+=", "-=", "*=", "/=", "%=", "==", "!=", "<=", ">=", "&&", "||",
                                          "->", "<<", ">>", "|=", "&=", "^="};
            std::string p;
            for (const char* m : multi)
                if (src.compare(i, 2, m) == 0) { p = m; break; }
            if (p.empty()) {
                static const std::string singles = "+-*/%<>=!&(){}[];,?:|^~.";
                if (singles.find(c) == std::string::npos)
                    throw CompileError(line, col, std::string("unexpected character '") + c + "'");
                p = std::string(1, c);
            }
            if (p == "->" || p == "<<" || p == ">>" || p == "|=" || p == "&=" || p == "^=" || p == "|" || p == "^" || p == "~" || p == ".")
                throw CompileError(line, col, "operator '" + p + "' is not supported by this educational interpreter");
            t.t = T::Punct; t.s = p;
            adv(p.size());
        }
        out.push_back(t);
    }
    Tok e;
    e.t = T::End; e.line = line; e.col = col; e.s = "end of file";
    out.push_back(e);
    return out;
}

// =================================================================== compiler

enum class Ty { Int, Str, Arr, Null, Addr, Void };

struct VarInfo { int slot = -1; Ty ty = Ty::Int; int arr = -1; };

struct BuiltinSpec { const char* name; Builtin id; int minArgs, maxArgs; };
const BuiltinSpec kBuiltins[] = {
    {"printf", Builtin::Printf, 1, 16}, {"puts", Builtin::Puts, 1, 1}, {"perror", Builtin::Perror, 1, 1},
    {"fflush", Builtin::Fflush, 1, 1}, {"fork", Builtin::Fork, 0, 0}, {"getpid", Builtin::Getpid, 0, 0},
    {"getppid", Builtin::Getppid, 0, 0}, {"sleep", Builtin::Sleep, 1, 1}, {"wait", Builtin::Wait, 1, 1},
    {"waitpid", Builtin::Waitpid, 3, 3}, {"exit", Builtin::Exit, 1, 1}, {"_exit", Builtin::UExit, 1, 1},
    {"WIFEXITED", Builtin::Wifexited, 1, 1}, {"WEXITSTATUS", Builtin::Wexitstatus, 1, 1},
    {"WIFSIGNALED", Builtin::Wifsignaled, 1, 1}, {"WTERMSIG", Builtin::Wtermsig, 1, 1},
    {"execl", Builtin::Execl, 2, 16}, {"execlp", Builtin::Execlp, 2, 16}, {"execv", Builtin::Execv, 2, 2},
    {"execvp", Builtin::Execvp, 2, 2},
};

bool isTypeWord(const std::string& s) {
    return s == "int" || s == "pid_t" || s == "long" || s == "short" || s == "unsigned" || s == "signed" ||
           s == "char" || s == "const" || s == "void";
}

// Number of printf conversions in a format, or -1 for an unsupported conversion.
int countConversions(const std::string& f, std::string& bad) {
    int n = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] != '%') continue;
        ++i;
        if (i < f.size() && f[i] == '%') continue;
        while (i < f.size() && (f[i] == '-' || f[i] == '+' || f[i] == ' ' || f[i] == '0' || f[i] == '#')) ++i;
        while (i < f.size() && std::isdigit((unsigned char)f[i])) ++i;
        while (i < f.size() && (f[i] == 'l' || f[i] == 'h')) ++i;
        if (i >= f.size() || std::string("diuxXcs").find(f[i]) == std::string::npos) {
            bad = i < f.size() ? std::string("%") + f[i] : "%";
            return -1;
        }
        ++n;
    }
    return n;
}

class Compiler {
public:
    Compiler(const std::string& src, Program& p) : tk_(lex(src)), P(p) {}

    void compileUnit() {
        bool haveMain = false;
        while (cur().t != T::End) {
            const Tok& start = cur();
            if (start.t != T::Ident || !isTypeWord(start.s))
                fail(start, "expected a function definition such as 'int main() { ... }'");
            std::string ret = start.s;
            ++p_;
            while (cur().t == T::Ident && isTypeWord(cur().s)) ++p_;
            const Tok& name = cur();
            if (name.t != T::Ident) fail(name, "expected a function name");
            if (name.s != "main")
                fail(name, "only main() can be defined: helper functions are not supported by this interpreter");
            if (haveMain) fail(name, "main() is defined twice");
            if (ret != "int" && ret != "void") fail(start, "main must return int");
            haveMain = true;
            P.mainLine = name.line;
            ++p_;
            expect("(");
            if (isP(")")) ++p_;
            else if (cur().t == T::Ident && cur().s == "void" && peek(1).s == ")") p_ += 2;
            else fail(cur(), "main must be declared as int main() or int main(void) (argc/argv are not supported)");
            if (!isP("{")) fail(cur(), "expected '{' to start the body of main");
            scopes_.emplace_back();
            block();
            scopes_.pop_back();
            P.endLine = tk_[p_ - 1].line;
            // Falling off the end of main returns 0.
            emit(Op::Stmt, P.endLine, 0, P.endLine);
            emit(Op::Push, 0, 0, P.endLine);
            emit(Op::Ret, 0, 0, P.endLine);
        }
        if (!haveMain) fail(cur(), "the program has no main() function");
        P.loops = loopIds_;
    }

private:
    std::vector<Tok> tk_;
    size_t p_ = 0;
    Program& P;
    std::vector<std::vector<std::pair<std::string, VarInfo>>> scopes_;
    struct LoopCtx { std::vector<int> breaks, conts; };
    std::vector<LoopCtx> loopStack_;
    int loopIds_ = 0;

    const Tok& cur() const { return tk_[p_]; }
    const Tok& peek(int k) const { return tk_[std::min(p_ + k, tk_.size() - 1)]; }
    bool isP(const char* s) const { return cur().t == T::Punct && cur().s == s; }
    bool isKw(const char* s) const { return cur().t == T::Ident && cur().s == s; }
    [[noreturn]] void fail(const Tok& t, const std::string& m) const { throw CompileError(t.line, t.col, m); }
    void expect(const char* s) {
        if (!isP(s)) {
            const Tok& t = cur();
            std::string got = t.t == T::End ? "end of file" : "'" + t.s + "'";
            fail(t, std::string("expected '") + s + "' but found " + got);
        }
        ++p_;
    }
    int emit(Op op, int a, int b, int line) {
        P.code.push_back({op, a, b, line});
        return (int)P.code.size() - 1;
    }
    int here() const { return (int)P.code.size(); }
    void patch(int at, int target) { P.code[at].a = target; }

    const VarInfo* lookup(const std::string& n) const {
        for (auto s = scopes_.rbegin(); s != scopes_.rend(); ++s)
            for (auto& [k, v] : *s) if (k == n) return &v;
        return nullptr;
    }
    VarInfo declare(const Tok& t, Ty ty, int arr = -1) {
        for (auto& [k, v] : scopes_.back())
            if (k == t.s) fail(t, "variable '" + t.s + "' is already declared in this block");
        for (const BuiltinSpec& b : kBuiltins)
            if (t.s == b.name) fail(t, "'" + t.s + "' is a function name and cannot be used as a variable");
        VarInfo v;
        v.ty = ty; v.arr = arr;
        if (ty != Ty::Arr) {
            v.slot = (int)P.varNames.size();
            P.varNames.push_back(t.s);
            P.varLines.push_back(t.line);
        }
        scopes_.back().push_back({t.s, v});
        return v;
    }
    int addString(const std::string& s) {
        for (size_t i = 0; i < P.strings.size(); ++i) if (P.strings[i] == s) return (int)i;
        P.strings.push_back(s);
        return (int)P.strings.size() - 1;
    }

    // ---------------------------------------------------------- statements
    void block() {
        expect("{");
        scopes_.emplace_back();
        while (!isP("}")) {
            if (cur().t == T::End) fail(cur(), "missing '}' at the end of a block");
            statement();
        }
        ++p_;
        scopes_.pop_back();
    }

    void statement() {
        const Tok& t = cur();
        if (isP("{")) { block(); return; }
        if (isP(";")) { ++p_; return; }
        if (t.t == T::Ident) {
            if (isTypeWord(t.s)) { declaration(); return; }
            if (t.s == "if") { ifStmt(); return; }
            if (t.s == "for") { forStmt(); return; }
            if (t.s == "while") { whileStmt(); return; }
            if (t.s == "return") {
                ++p_;
                emit(Op::Stmt, t.line, 0, t.line);
                if (isP(";")) emit(Op::Push, 0, 0, t.line);
                else { Ty ty = expr(); if (ty != Ty::Int) fail(t, "main must return an integer"); }
                expect(";");
                emit(Op::Ret, 0, 0, t.line);
                return;
            }
            if (t.s == "break" || t.s == "continue") {
                if (loopStack_.empty()) fail(t, "'" + t.s + "' outside of a loop");
                ++p_;
                expect(";");
                emit(Op::Stmt, t.line, 0, t.line);
                int j = emit(Op::Jmp, 0, 0, t.line);
                (t.s == "break" ? loopStack_.back().breaks : loopStack_.back().conts).push_back(j);
                return;
            }
            if (t.s == "do" || t.s == "switch" || t.s == "goto" || t.s == "case" || t.s == "struct" || t.s == "typedef" ||
                t.s == "else")
                fail(t, "'" + t.s + "' is not supported here (see the supported syntax list)");
        }
        emit(Op::Stmt, t.line, 0, t.line);
        expr();
        expect(";");
        emit(Op::Pop, 0, 0, t.line);
    }

    void declaration() {
        const Tok& first = cur();
        bool isChar = false;
        while (cur().t == T::Ident && isTypeWord(cur().s)) {
            if (cur().s == "char") isChar = true;
            if (cur().s == "void") fail(cur(), "void variables are not allowed");
            ++p_;
        }
        if (isChar) {
            // char *name = "text";   or   char *name[] = {"a", "b", NULL};
            expect("*");
            const Tok& name = cur();
            if (name.t != T::Ident) fail(name, "expected a variable name");
            ++p_;
            if (isP("[")) {
                ++p_;
                if (cur().t == T::Num) ++p_;
                expect("]");
                expect("=");
                expect("{");
                std::vector<int> elems;
                while (true) {
                    if (cur().t == T::Str) { elems.push_back(addString(stringLiteral())); }
                    else if (isKw("NULL")) { ++p_; elems.push_back(-1); }
                    else fail(cur(), "an argument array may only contain string literals and NULL");
                    if (isP(",")) { ++p_; if (isP("}")) break; continue; }
                    break;
                }
                expect("}");
                expect(";");
                if (elems.empty() || elems.back() != -1) fail(name, "the argument array must end with NULL (exec needs a NULL-terminated argv)");
                P.arrays.push_back(elems);
                declare(name, Ty::Arr, (int)P.arrays.size() - 1);
                return;
            }
            VarInfo v = declare(name, Ty::Str);
            if (isP("=")) {
                ++p_;
                emit(Op::Stmt, name.line, 0, name.line);
                Ty ty = expr();
                if (ty != Ty::Str && ty != Ty::Null) fail(name, "a char * variable needs a string literal");
                emit(Op::Store, v.slot, 0, name.line);
                emit(Op::Pop, 0, 0, name.line);
            }
            expect(";");
            return;
        }
        while (true) {
            const Tok& name = cur();
            if (isP("*")) fail(name, "pointer variables are not supported (use &status only as a wait() argument)");
            if (name.t != T::Ident) fail(name, "expected a variable name after the type");
            ++p_;
            if (isP("[")) fail(name, "integer arrays are not supported");
            if (isP("(")) fail(name, "function declarations are not supported");
            // the initialiser is compiled before the name becomes visible (C scope rule)
            if (isP("=")) {
                ++p_;
                emit(Op::Stmt, name.line, 0, name.line);
                Ty ty = assignment();
                if (ty != Ty::Int) fail(name, "an integer variable needs an integer value");
                VarInfo v = declare(name, Ty::Int);
                emit(Op::Store, v.slot, 0, name.line);
                emit(Op::Pop, 0, 0, name.line);
            } else declare(name, Ty::Int);
            if (isP(",")) { ++p_; continue; }
            break;
        }
        (void)first;
        expect(";");
    }

    void ifStmt() {
        const Tok& t = cur();
        ++p_;
        emit(Op::Stmt, t.line, 0, t.line);
        expect("(");
        cond();
        expect(")");
        int jz = emit(Op::Jz, 0, 0, t.line);
        statement();
        if (isKw("else")) {
            ++p_;
            int jmp = emit(Op::Jmp, 0, 0, t.line);
            patch(jz, here());
            statement();
            patch(jmp, here());
        } else patch(jz, here());
    }

    void cond() {
        const Tok& t = cur();
        Ty ty = expr();
        if (ty == Ty::Arr || ty == Ty::Void) fail(t, "this expression cannot be used as a condition");
    }

    void finishLoop(int contTarget, int endTarget) {
        LoopCtx c = loopStack_.back();
        loopStack_.pop_back();
        for (int j : c.breaks) patch(j, endTarget);
        for (int j : c.conts) patch(j, contTarget);
    }

    void forStmt() {
        const Tok& t = cur();
        ++p_;
        expect("(");
        scopes_.emplace_back();
        int id = loopIds_++;
        // init
        if (cur().t == T::Ident && isTypeWord(cur().s)) declaration();      // C99: for (int i = 0; ...)
        else {
            emit(Op::Stmt, t.line, 0, t.line);
            if (!isP(";")) { expr(); emit(Op::Pop, 0, 0, t.line); }
            expect(";");
        }
        emit(Op::LoopInit, id, 0, t.line);
        int jmpCheck = emit(Op::Jmp, 0, 0, t.line);
        // the condition is compiled after the increment in the code, so remember its tokens
        size_t condStart = p_;
        int depth = 0;
        while (!(depth == 0 && isP(";"))) {
            if (cur().t == T::End) fail(t, "unterminated for loop header");
            if (isP("(")) ++depth;
            if (isP(")")) --depth;
            ++p_;
        }
        size_t condEnd = p_;
        ++p_;
        int contAt = here();
        emit(Op::Stmt, t.line, 0, t.line);
        if (!isP(")")) { expr(); emit(Op::Pop, 0, 0, t.line); }
        expect(")");
        size_t bodyStart = p_;
        patch(jmpCheck, here());
        p_ = condStart;
        int jz = -1;
        if (condStart != condEnd) { cond(); jz = emit(Op::Jz, 0, 0, t.line); }
        p_ = bodyStart;
        emit(Op::LoopCheck, id, 0, t.line);
        loopStack_.emplace_back();
        statement();
        emit(Op::Jmp, contAt, 0, t.line);
        int end = here();
        if (jz >= 0) patch(jz, end);
        finishLoop(contAt, end);
        scopes_.pop_back();
    }

    void whileStmt() {
        const Tok& t = cur();
        ++p_;
        int id = loopIds_++;
        emit(Op::LoopInit, id, 0, t.line);
        int top = here();
        emit(Op::Stmt, t.line, 0, t.line);
        expect("(");
        cond();
        expect(")");
        int jz = emit(Op::Jz, 0, 0, t.line);
        emit(Op::LoopCheck, id, 0, t.line);
        loopStack_.emplace_back();
        statement();
        emit(Op::Jmp, top, 0, t.line);
        patch(jz, here());
        finishLoop(top, here());
    }

    // ---------------------------------------------------------- expressions
    std::string stringLiteral() {
        std::string s;
        while (cur().t == T::Str) { s += cur().s; ++p_; }   // adjacent literals are concatenated
        return s;
    }

    Ty expr() { return assignment(); }

    Ty assignment() {
        const Tok& t = cur();
        static const char* ops[] = {"=", "+=", "-=", "*=", "/=", "%="};
        if (t.t == T::Ident && peek(1).t == T::Punct) {
            for (const char* o : ops) {
                if (peek(1).s != o) continue;
                const VarInfo* v = lookup(t.s);
                if (!v) fail(t, "undeclared variable '" + t.s + "'");
                if (v->ty == Ty::Arr) fail(t, "an argument array cannot be assigned");
                p_ += 2;
                std::string op = o;
                if (op != "=") emit(Op::Load, v->slot, 0, t.line);
                Ty ty = assignment();
                if (op == "=") {
                    if (v->ty == Ty::Int && ty != Ty::Int) fail(t, "cannot assign a non-integer value to '" + t.s + "'");
                    if (v->ty == Ty::Str && ty != Ty::Str && ty != Ty::Null) fail(t, "'" + t.s + "' needs a string");
                } else {
                    if (v->ty != Ty::Int || ty != Ty::Int) fail(t, "compound assignment needs integers");
                    emit(op == "+=" ? Op::Add : op == "-=" ? Op::Sub : op == "*=" ? Op::Mul : op == "/=" ? Op::Div : Op::Mod, 0, 0, t.line);
                }
                emit(Op::Store, v->slot, 0, t.line);
                return v->ty;
            }
        }
        return ternary();
    }

    Ty ternary() {
        const Tok& t = cur();
        Ty c = logicalOr();
        if (!isP("?")) return c;
        ++p_;
        int jz = emit(Op::Jz, 0, 0, t.line);
        Ty a = assignment();
        int jmp = emit(Op::Jmp, 0, 0, t.line);
        expect(":");
        patch(jz, here());
        Ty b = ternary();
        patch(jmp, here());
        if ((a == Ty::Int) != (b == Ty::Int) && !(a == Ty::Null || b == Ty::Null)) fail(t, "both branches of ?: must have the same type");
        return a == Ty::Null ? b : a;
    }

    // a || b || c  ->  short-circuit with jumps (fork() calls inside are evaluated only when reached)
    Ty logicalOr() {
        const Tok& t = cur();
        Ty a = logicalAnd();
        if (!isP("||")) return a;
        std::vector<int> toTrue;
        toTrue.push_back(emit(Op::Jnz, 0, 0, t.line));
        while (isP("||")) {
            ++p_;
            logicalAnd();
            toTrue.push_back(emit(Op::Jnz, 0, 0, t.line));
        }
        emit(Op::Push, 0, 0, t.line);
        int j = emit(Op::Jmp, 0, 0, t.line);
        for (int x : toTrue) patch(x, here());
        emit(Op::Push, 1, 0, t.line);
        patch(j, here());
        return Ty::Int;
    }

    Ty logicalAnd() {
        const Tok& t = cur();
        Ty a = equality();
        if (!isP("&&")) return a;
        std::vector<int> toFalse;
        toFalse.push_back(emit(Op::Jz, 0, 0, t.line));
        while (isP("&&")) {
            ++p_;
            equality();
            toFalse.push_back(emit(Op::Jz, 0, 0, t.line));
        }
        emit(Op::Push, 1, 0, t.line);
        int j = emit(Op::Jmp, 0, 0, t.line);
        for (int x : toFalse) patch(x, here());
        emit(Op::Push, 0, 0, t.line);
        patch(j, here());
        return Ty::Int;
    }

    Ty binaryLevel(Ty (Compiler::*next)(), std::initializer_list<std::pair<const char*, Op>> ops) {
        const Tok& t = cur();
        Ty a = (this->*next)();
        while (true) {
            bool hit = false;
            for (auto& [s, op] : ops) {
                if (!isP(s)) continue;
                const Tok& ot = cur();
                ++p_;
                Ty b = (this->*next)();
                bool cmpPtr = (op == Op::Eq || op == Op::Ne) && (a != Ty::Int || b != Ty::Int);
                if (cmpPtr) fail(ot, "only integers can be compared in this interpreter");
                if (a != Ty::Int || b != Ty::Int) fail(ot, std::string("operator '") + s + "' needs integer operands");
                emit(op, 0, 0, ot.line);
                a = Ty::Int;
                hit = true;
                break;
            }
            if (!hit) break;
        }
        (void)t;
        return a;
    }
    Ty equality() { return binaryLevel(&Compiler::relational, {{"==", Op::Eq}, {"!=", Op::Ne}}); }
    Ty relational() { return binaryLevel(&Compiler::additive, {{"<=", Op::Le}, {">=", Op::Ge}, {"<", Op::Lt}, {">", Op::Gt}}); }
    Ty additive() { return binaryLevel(&Compiler::multiplicative, {{"+", Op::Add}, {"-", Op::Sub}}); }
    Ty multiplicative() { return binaryLevel(&Compiler::unary, {{"*", Op::Mul}, {"/", Op::Div}, {"%", Op::Mod}}); }

    Ty unary() {
        const Tok& t = cur();
        if (isP("-") || isP("!") || isP("+")) {
            std::string op = t.s;
            ++p_;
            Ty a = unary();
            if (a != Ty::Int) fail(t, "unary '" + op + "' needs an integer");
            if (op == "-") emit(Op::Neg, 0, 0, t.line);
            else if (op == "!") emit(Op::Not, 0, 0, t.line);
            return Ty::Int;
        }
        if (isP("&")) {
            ++p_;
            const Tok& n = cur();
            const VarInfo* v = n.t == T::Ident ? lookup(n.s) : nullptr;
            if (!v || v->ty != Ty::Int) fail(n, "'&' is only supported on an integer variable (as in wait(&status))");
            ++p_;
            emit(Op::PushAddr, v->slot, 0, t.line);
            return Ty::Addr;
        }
        if (isP("++") || isP("--")) {
            bool inc = t.s == "++";
            ++p_;
            const Tok& n = cur();
            const VarInfo* v = n.t == T::Ident ? lookup(n.s) : nullptr;
            if (!v || v->ty != Ty::Int) fail(n, "++ / -- need an integer variable");
            ++p_;
            emit(Op::Load, v->slot, 0, t.line);
            emit(Op::Push, 1, 0, t.line);
            emit(inc ? Op::Add : Op::Sub, 0, 0, t.line);
            emit(Op::Store, v->slot, 0, t.line);
            return Ty::Int;
        }
        if (isP("*")) fail(t, "pointer dereference is not supported");
        // cast: (int) expr, (pid_t) expr, (long) expr
        if (isP("(") && peek(1).t == T::Ident && isTypeWord(peek(1).s)) {
            ++p_;
            bool ptr = false;
            while (cur().t == T::Ident && isTypeWord(cur().s)) ++p_;
            while (isP("*")) { ++p_; ptr = true; }
            expect(")");
            Ty a = unary();
            return ptr ? a : Ty::Int;
        }
        return postfix();
    }

    Ty postfix() {
        const Tok& t = cur();
        if (t.t == T::Ident && peek(1).t == T::Punct && peek(1).s == "(") return call();
        if (t.t == T::Ident && peek(1).t == T::Punct && (peek(1).s == "++" || peek(1).s == "--")) {
            const VarInfo* v = lookup(t.s);
            if (!v) fail(t, "undeclared variable '" + t.s + "'");
            if (v->ty != Ty::Int) fail(t, "++ / -- need an integer variable");
            bool inc = peek(1).s == "++";
            p_ += 2;
            emit(Op::Load, v->slot, 0, t.line);        // old value stays as the result
            emit(Op::Load, v->slot, 0, t.line);
            emit(Op::Push, 1, 0, t.line);
            emit(inc ? Op::Add : Op::Sub, 0, 0, t.line);
            emit(Op::Store, v->slot, 0, t.line);
            emit(Op::Pop, 0, 0, t.line);
            return Ty::Int;
        }
        Ty a = primary();
        if (isP("[")) {
            if (a != Ty::Arr) fail(cur(), "only an argument array (char *args[]) can be indexed");
            ++p_;
            Ty i = expr();
            if (i != Ty::Int) fail(cur(), "an index must be an integer");
            expect("]");
            emit(Op::Index, 0, 0, t.line);
            return Ty::Str;
        }
        return a;
    }

    Ty primary() {
        const Tok& t = cur();
        if (t.t == T::Num) { ++p_; emit(Op::Push, (int)t.v, 0, t.line); return Ty::Int; }
        if (t.t == T::Str) { int id = addString(stringLiteral()); emit(Op::PushStr, id, 0, t.line); return Ty::Str; }
        if (isP("(")) {
            ++p_;
            Ty a = expr();
            expect(")");
            return a;
        }
        if (t.t == T::Ident) {
            static const std::map<std::string, int> consts = {{"WNOHANG", 1}, {"EXIT_SUCCESS", 0}, {"EXIT_FAILURE", 1},
                                                               {"stdout", 1}, {"stderr", 2}, {"true", 1}, {"false", 0}};
            if (t.s == "NULL") { ++p_; emit(Op::PushNull, 0, 0, t.line); return Ty::Null; }
            if (t.s == "errno") { ++p_; emit(Op::LoadErrno, 0, 0, t.line); return Ty::Int; }
            auto c = consts.find(t.s);
            if (c != consts.end()) { ++p_; emit(Op::Push, c->second, 0, t.line); return Ty::Int; }
            const VarInfo* v = lookup(t.s);
            if (!v) {
                if (isTypeWord(t.s)) fail(t, "unexpected type name '" + t.s + "' (declarations must start a statement)");
                fail(t, "undeclared variable '" + t.s + "'");
            }
            ++p_;
            if (v->ty == Ty::Arr) { emit(Op::PushArr, v->arr, 0, t.line); return Ty::Arr; }
            emit(Op::Load, v->slot, 0, t.line);
            return v->ty;
        }
        if (t.t == T::End) fail(t, "unexpected end of file in an expression");
        fail(t, "unexpected '" + t.s + "' in an expression");
    }

    Ty call() {
        const Tok& t = cur();
        const BuiltinSpec* spec = nullptr;
        for (const BuiltinSpec& b : kBuiltins) if (t.s == b.name) spec = &b;
        if (!spec) {
            std::string list;
            for (const BuiltinSpec& b : kBuiltins) list += std::string(list.empty() ? "" : ", ") + b.name;
            if (lookup(t.s)) fail(t, "'" + t.s + "' is a variable, not a function");
            fail(t, "unknown function '" + t.s + "'. Supported functions: " + list);
        }
        p_ += 2;   // name (
        std::vector<Ty> args;
        std::vector<const Tok*> argTok;
        std::string fmt;
        bool fmtLiteral = false;
        if (!isP(")")) {
            while (true) {
                argTok.push_back(&cur());
                if (args.empty() && spec->id == Builtin::Printf && cur().t == T::Str) {
                    size_t save = p_;
                    fmt = stringLiteral();
                    fmtLiteral = isP(",") || isP(")");
                    p_ = save;
                }
                args.push_back(assignment());
                if (isP(",")) { ++p_; continue; }
                break;
            }
        }
        expect(")");
        int n = (int)args.size();
        std::string nm = spec->name;
        if (n < spec->minArgs || n > spec->maxArgs) {
            std::string want = spec->minArgs == spec->maxArgs ? std::to_string(spec->minArgs) : "at least " + std::to_string(spec->minArgs);
            fail(t, nm + "() takes " + want + " argument(s), " + std::to_string(n) + " given");
        }
        auto need = [&](int i, std::initializer_list<Ty> ok, const char* what) {
            for (Ty x : ok) if (args[i] == x) return;
            fail(*argTok[i], nm + "(): argument " + std::to_string(i + 1) + " must be " + what);
        };
        switch (spec->id) {
            case Builtin::Printf: {
                need(0, {Ty::Str}, "a format string");
                for (int i = 1; i < n; ++i) need(i, {Ty::Int, Ty::Str, Ty::Null}, "an integer or a string");
                if (fmtLiteral) {
                    std::string bad;
                    int conv = countConversions(fmt, bad);
                    if (conv < 0) fail(*argTok[0], "printf: unsupported conversion " + bad + " (supported: %d %i %u %ld %x %c %s %%)");
                    if (conv != n - 1)
                        fail(*argTok[0], "printf: the format has " + std::to_string(conv) + " conversion(s) but " + std::to_string(n - 1) + " argument(s) were given");
                }
                break;
            }
            case Builtin::Puts: case Builtin::Perror: need(0, {Ty::Str}, "a string"); break;
            case Builtin::Sleep: case Builtin::Exit: case Builtin::UExit: case Builtin::Wifexited: case Builtin::Wexitstatus:
            case Builtin::Wifsignaled: case Builtin::Wtermsig: need(0, {Ty::Int}, "an integer"); break;
            case Builtin::Wait: need(0, {Ty::Null, Ty::Addr}, "NULL or &status"); break;
            case Builtin::Waitpid:
                need(0, {Ty::Int}, "a PID");
                need(1, {Ty::Null, Ty::Addr}, "NULL or &status");
                need(2, {Ty::Int}, "0 or WNOHANG");
                break;
            case Builtin::Execl: case Builtin::Execlp:
                for (int i = 0; i < n - 1; ++i) need(i, {Ty::Str}, "a string");
                if (args[n - 1] != Ty::Null) fail(*argTok[n - 1], nm + "(): the argument list must end with NULL");
                break;
            case Builtin::Execv: case Builtin::Execvp:
                need(0, {Ty::Str}, "a path / file name string");
                need(1, {Ty::Arr}, "an argument array declared as char *args[] = {..., NULL}");
                break;
            default: break;
        }
        emit(Op::Call, (int)spec->id, n, t.line);
        return Ty::Int;
    }
};

} // namespace

std::shared_ptr<const Program> compileProgram(const std::string& source, const std::string& name) {
    if (source.size() > 200000) throw CompileError(1, 1, "the program is too long (limit 200 000 characters)");
    auto p = std::make_shared<Program>();
    p->name = name;
    p->source = source;
    Compiler c(source, *p);
    c.compileUnit();
    return p;
}

// =================================================================== runtime helpers

namespace {

const int kEAGAIN = 11, kECHILD = 10, kENOENT = 2;

const char* strerr(int e) {
    switch (e) {
        case 0: return "Success";
        case kEAGAIN: return "Resource temporarily unavailable";
        case kECHILD: return "No child processes";
        case kENOENT: return "No such file or directory";
    }
    return "Unknown error";
}
std::string secs(long long ms) {
    char b[48];
    std::snprintf(b, sizeof b, "%lld.%03lld s", ms / 1000, ms % 1000);
    return b;
}

std::string hexStatus(int st) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%04x", st & 0xffff);
    return b;
}

std::string strOf(const Program& prog, const Value& v) {
    if (v.kind == Value::Str && v.i >= 0 && v.i < (long long)prog.strings.size()) return prog.strings[v.i];
    if (v.kind == Value::Null) return "(null)";
    return "";
}

// printf formatting of the supported conversions.
std::string formatPrintf(const Program& prog, const std::string& f, const std::vector<Value>& args) {
    std::string out;
    size_t ai = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] != '%') { out += f[i]; continue; }
        size_t s = i++;
        if (i < f.size() && f[i] == '%') { out += '%'; continue; }
        while (i < f.size() && std::string("-+ 0#").find(f[i]) != std::string::npos) ++i;
        while (i < f.size() && std::isdigit((unsigned char)f[i])) ++i;
        while (i < f.size() && (f[i] == 'l' || f[i] == 'h')) ++i;
        if (i >= f.size()) { out += f.substr(s); break; }
        std::string spec = f.substr(s, i - s);
        spec.erase(std::remove(spec.begin(), spec.end(), 'l'), spec.end());
        spec.erase(std::remove(spec.begin(), spec.end(), 'h'), spec.end());
        char conv = f[i];
        Value v = ai < args.size() ? args[ai++] : Value::num(0);
        char buf[256];
        if (conv == 's') {
            std::string str = v.kind == Value::Int ? std::to_string(v.i) : strOf(prog, v);
            std::snprintf(buf, sizeof buf, (spec + "s").c_str(), str.substr(0, 200).c_str());
        } else if (conv == 'c') {
            std::snprintf(buf, sizeof buf, (spec + "c").c_str(), (int)(char)v.i);
        } else {
            long long x = v.kind == Value::Int ? v.i : 0;
            std::string sp = spec + "ll" + conv;
            if (conv == 'u' || conv == 'x' || conv == 'X') std::snprintf(buf, sizeof buf, sp.c_str(), (unsigned long long)(unsigned)x);
            else std::snprintf(buf, sizeof buf, sp.c_str(), x);
        }
        out += buf;
    }
    return out;
}

std::string quoteShort(const std::string& s) {
    std::string r;
    for (char c : s) {
        if (c == '\n') r += "\\n";
        else if (c == '\t') r += "\\t";
        else r += c;
        if (r.size() > 70) { r += "..."; break; }
    }
    return "\"" + r + "\"";
}

// Trimmed text of one source line (for the event log).
std::string sourceLine(const Program& prog, int line) {
    size_t start = 0;
    for (int l = 1; l < line; ++l) {
        start = prog.source.find('\n', start);
        if (start == std::string::npos) return "";
        ++start;
    }
    size_t end = prog.source.find('\n', start);
    std::string t = prog.source.substr(start, end == std::string::npos ? std::string::npos : end - start);
    t.erase(0, t.find_first_not_of(" \t"));
    size_t c = t.find("//");
    if (c != std::string::npos) t.erase(c);
    t.erase(t.find_last_not_of(" \t") + 1);
    if (t.size() > 70) t = t.substr(0, 67) + "...";
    return t;
}

std::string baseName(const std::string& p) {
    size_t k = p.find_last_of('/');
    return k == std::string::npos ? p : p.substr(k + 1);
}

} // namespace

// The event / output sink of the step being executed (nullptr while replaying for stateAt()).
struct SysLab::Sink {
    std::vector<Event>* ev;
    std::vector<OutChunk>* out;
    int step;
};

// All state-changing operations of one step. Static functions on (lab, state, sink) so that the
// same code runs live (recording events) and during replay (sink == nullptr).
struct Exec {
    const SysLab& L;
    State& s;
    SysLab::Sink* k;
    const Config& cfg() const { return L.cfg_; }

    int significant = 0;     // events of this step other than notes (copy-on-write, warnings)
    void ev(int pid, Ev kind, int line, int other, const std::string& text) {
        if (kind != Ev::CopyOnWrite && kind != Ev::Warning) ++significant;
        ++s.eventCount;
        if (k) k->ev->push_back({k->step, s.timeMs, pid, kind, line, other, text});
        if (s.eventCount >= cfg().maxEvents && !s.halted)
            halt("Event history limit (" + std::to_string(cfg().maxEvents) + " events) reached");
    }
    void halt(const std::string& why) {
        if (s.halted) return;
        s.halted = true;
        s.haltReason = why + ". The simulation stopped safely; raise the limit or simplify the program.";
        ++s.eventCount;
        if (k) k->ev->push_back({k->step, s.timeMs, 0, Ev::Limit, 0, 0, s.haltReason});
    }
    void output(int pid, bool shell, const std::string& text) {
        if (text.empty()) return;
        std::string t = text;
        int room = cfg().maxOutput - s.stats.outputBytes;
        if (room <= 0) { halt("Output limit (" + std::to_string(cfg().maxOutput) + " bytes) reached"); return; }
        if ((int)t.size() > room) t.resize(room);
        s.stats.outputBytes += (int)t.size();
        s.atLineStart = t.back() == '\n';
        if (k) k->out->push_back({k->step, pid, shell, t});
        if ((int)t.size() < (int)text.size()) halt("Output limit (" + std::to_string(cfg().maxOutput) + " bytes) reached");
    }
    std::string reaperName() const { return cfg().reaperPid == 1 ? "init/systemd (PID 1)" : "subreaper systemd --user (PID " + std::to_string(cfg().reaperPid) + ")"; }

    int allocPid() {
        while (s.find(s.nextPid)) ++s.nextPid;
        return s.nextPid++;
    }
    void removeReady(int pid) { s.ready.erase(std::remove(s.ready.begin(), s.ready.end(), pid), s.ready.end()); }
    void makeReady(Proc& p) {
        p.state = PState::Ready;
        if (std::find(s.ready.begin(), s.ready.end(), p.pid) == s.ready.end()) s.ready.push_back(p.pid);
    }

    // A new program process started by the shell (./name).
    bool launch(bool background) {
        if (s.stats.created >= cfg().maxProcs) { halt("Process limit (" + std::to_string(cfg().maxProcs) + " processes) reached"); return false; }
        Proc p;
        p.pid = allocPid();
        p.ppid = p.origPpid = cfg().shellPid;
        p.name = cfg().programName;
        p.cmd = "./" + cfg().programName;
        p.image = L.prog_;
        p.vars.assign(L.prog_->varNames.size(), Value::num(0));
        p.init.assign(L.prog_->varNames.size(), 0);
        p.cow.assign(L.prog_->varNames.size(), 0);
        p.loops.assign(L.prog_->loops, 0);
        p.createdAt = s.timeMs;
        p.background = background;
        p.state = PState::Ready;
        int pid = p.pid;
        s.procs.push_back(std::move(p));
        s.ready.push_back(pid);
        s.find(cfg().shellPid)->children.push_back(pid);
        ++s.stats.created;
        ev(pid, Ev::Launch, L.prog_->mainLine, cfg().shellPid,
           "bash (PID " + std::to_string(cfg().shellPid) + ") starts ./" + cfg().programName + " as PID " + std::to_string(pid) +
           (background ? " in the background (&)" : " in the foreground") + "; the new process is Ready at main()");
        return true;
    }

    // Process termination: exit(code) or a fatal signal. The process becomes a zombie; its children
    // are re-parented to the reaper; a parent blocked in wait() for it becomes Ready.
    void terminate(Proc& p, int code, int sig, int line) {
        int pid = p.pid;
        p.state = PState::Zombie;
        p.exitedAt = s.timeMs;
        p.exitLine = line;
        p.zombieOrder = ++s.zombieSeq;
        p.termSignal = sig;
        if (sig) { p.exitCode = -1; p.waitStatus = sig & 0x7f; }
        else { p.exitCode = code & 0xff; p.waitStatus = SysLab::encodeExit(code); }
        removeReady(pid);
        if (s.current == pid) s.current = -1;
        std::string how = sig ? "killed by signal " + std::to_string(sig) + (sig == 8 ? " (SIGFPE)" : sig == 11 ? " (SIGSEGV)" : "")
                              : "exit(" + std::to_string(code) + ")";
        std::string note = sig ? "" : (code != (code & 0xff) ? " (only the low 8 bits are kept: " + std::to_string(code & 0xff) + ")" : "");
        ev(pid, Ev::Exit, line, p.ppid,
           "PID " + std::to_string(pid) + " terminates with " + how + note + ": it no longer executes but stays in the process table as a ZOMBIE "
           "holding the encoded wait status " + std::to_string(p.waitStatus) + " (" + hexStatus(p.waitStatus) + ") until its parent " +
           std::to_string(p.ppid) + " collects it");
        // orphans
        std::vector<int> kids = p.children;
        p.children.clear();
        for (int c : kids) {
            Proc* ch = s.find(c);
            if (!ch) continue;
            ch->ppid = cfg().reaperPid;
            s.find(cfg().reaperPid)->children.push_back(c);
            ++s.stats.reparented;
            ev(c, Ev::Reparent, ch->line(), cfg().reaperPid,
               "orphan: parent " + std::to_string(pid) + " terminated before child " + std::to_string(c) + " -> re-parented to the " +
               reaperName() + "; getppid() now returns " + std::to_string(cfg().reaperPid) +
               (ch->state == PState::Zombie ? " (it is already a zombie: the reaper will reap it)" : ""));
        }
        // wake a parent blocked in wait()
        Proc* par = s.find(p.ppid);
        if (par && !par->system && par->state == PState::Waiting && (par->waitFor == -1 || par->waitFor == pid)) {
            makeReady(*par);
            par->waitReason.clear();
            ev(par->pid, Ev::Wake, par->line(), pid,
               "child " + std::to_string(pid) + " terminated: parent " + std::to_string(par->pid) + " leaves Waiting and becomes Ready (wait() can now return)");
        }
    }

    // Removes a zombie from the process table.
    void reap(Proc& z, int by) {
        z.state = PState::Reaped;
        z.reapedAt = s.timeMs;
        z.reapedBy = by;
        ++s.stats.reaped;
        if (Proc* par = s.find(z.ppid))
            par->children.erase(std::remove(par->children.begin(), par->children.end(), z.pid), par->children.end());
    }
};

// =================================================================== SysLab

SysLab::SysLab(const Config& cfg) : cfg_(cfg) {
    if (cfg_.programName.empty() || cfg_.programName.find_first_of("/ \t") != std::string::npos)
        throw std::invalid_argument("program name must be a simple file name such as task1");
    if (cfg_.shellPid <= 1 || cfg_.reaperPid < 1 || cfg_.reaperPid == cfg_.shellPid || cfg_.firstPid <= 1)
        throw std::invalid_argument("invalid simulated PIDs: shell > 1, reaper >= 1, both different, first PID > 1");
    if (cfg_.quantum < 1) throw std::invalid_argument("the round-robin quantum must be at least 1");
    if (cfg_.maxProcs < 1 || cfg_.maxSteps < 1 || cfg_.maxLoopIter < 1 || cfg_.maxOutput < 64 || cfg_.maxEvents < 16)
        throw std::invalid_argument("invalid simulation limits");
    if (cfg_.failNth < 1) cfg_.failNth = 1;
    prog_ = compileProgram(cfg_.source, "./" + cfg_.programName);

    State& s = cur_;
    Proc init;
    init.pid = 1; init.ppid = init.origPpid = 0; init.system = true; init.name = "systemd"; init.cmd = "/sbin/init";
    init.state = PState::Sleeping;
    s.procs.push_back(init);
    if (cfg_.reaperPid != 1) {
        Proc sub;
        sub.pid = cfg_.reaperPid; sub.ppid = sub.origPpid = 1; sub.system = true; sub.name = "systemd";
        sub.cmd = "systemd --user (subreaper)"; sub.state = PState::Sleeping;
        s.procs.push_back(sub);
        s.procs[0].children.push_back(sub.pid);
    }
    Proc sh;
    sh.pid = cfg_.shellPid; sh.ppid = sh.origPpid = cfg_.reaperPid; sh.system = true; sh.name = "bash"; sh.cmd = "bash";
    sh.state = PState::Sleeping;
    sh.waitReason = "waiting for a command";
    s.procs.push_back(sh);
    s.find(cfg_.reaperPid)->children.push_back(sh.pid);
    s.nextPid = cfg_.firstPid;
    s.rng = (uint64_t)cfg_.seed * 2654435761ULL + 12345;
    s.script = cfg_.shellScript;
    if (s.script.empty()) s.script.push_back("./" + cfg_.programName);
    if (s.script.size() > 64) throw std::invalid_argument("at most 64 terminal commands");
    info_.push_back({0, true, 0, 0, 0, 0, 0, 0, "initial state: init, the shell (bash) and the terminal script"});
    checkpoints_.push_back(cur_);
}

std::vector<int> SysLab::runnable() const {
    std::vector<int> v;
    for (const Proc& p : cur_.procs)
        if (!p.system && p.runnable()) v.push_back(p.pid);
    return v;
}

SysLab::Sys SysLab::nextSystem(const State& s) const {
    if (s.halted) return Sys::None;
    for (const Proc& p : s.procs)
        if (p.state == PState::Zombie) {
            const Proc* par = s.find(p.ppid);
            if (par && par->system) return Sys::Reap;
        }
    for (const Proc& p : s.procs)
        if (p.state == PState::Sleeping && p.wakeAt >= 0 && p.wakeAt <= s.timeMs) return Sys::Wake;
    bool anyRunnable = false;
    for (const Proc& p : s.procs) if (!p.system && p.runnable()) anyRunnable = true;
    if (anyRunnable) return Sys::None;          // program processes get the CPU before the shell
    const Proc* sh = s.find(cfg_.shellPid);
    bool shellIdle = s.fgJob < 0 && sh->wakeAt < 0 && sh->waitFor == -2;
    if (shellIdle && s.scriptPos < (int)s.script.size()) return Sys::Shell;
    if (shellIdle && !s.finalPrompt) return Sys::Prompt;
    for (const Proc& p : s.procs)
        if (p.state == PState::Sleeping && p.wakeAt > s.timeMs) return Sys::Clock;
    return Sys::None;
}

bool SysLab::systemPending() const { return nextSystem(cur_) != Sys::None; }

bool SysLab::finished() const {
    if (cur_.halted) return true;
    return nextSystem(cur_) == Sys::None && runnable().empty();
}

void SysLab::doSystem(State& s, Sink* k) const {
    Exec X{*this, s, k};
    ++s.stats.systemActions;
    switch (nextSystem(s)) {
        case Sys::Reap: {
            Proc* z = nullptr;
            for (Proc& p : s.procs)
                if (p.state == PState::Zombie) {
                    const Proc* par = s.find(p.ppid);
                    if (par && par->system && (!z || p.zombieOrder < z->zombieOrder)) z = &p;
                }
            int by = z->ppid;
            int zpid = z->pid;
            std::string st = z->termSignal ? "killed by signal " + std::to_string(z->termSignal) : "exit status " + std::to_string(z->exitCode);
            X.reap(*z, by);
            if (by == cfg_.shellPid) {
                z = s.find(zpid);
                Proc* sh = s.find(cfg_.shellPid);
                if (s.fgJob == zpid) {
                    s.fgJob = -1;
                    s.lastStatus = z->termSignal ? 128 + z->termSignal : z->exitCode;
                    sh->state = PState::Sleeping;
                    sh->waitFor = -2;
                    sh->waitReason = "waiting for a command";
                    X.ev(by, Ev::Reap, 0, zpid, "bash reaps its foreground job " + std::to_string(zpid) + " (" + st + "): the entry is removed from the process table; $? = " +
                                                    std::to_string(s.lastStatus));
                } else {
                    X.ev(by, Ev::Reap, 0, zpid, "bash reaps background job " + std::to_string(zpid) + " (" + st + "): removed from the process table");
                    if (sh->waitFor == -1 && sh->children.empty()) {
                        sh->waitFor = -2;
                        sh->state = PState::Sleeping;
                        sh->waitReason = "waiting for a command";
                    }
                }
            } else {
                X.ev(by, Ev::Reap, 0, zpid, std::string(by == 1 ? "init" : "the subreaper") + " (PID " + std::to_string(by) + ") reaps the adopted orphan " +
                                                std::to_string(zpid) + " (" + st + "): removed from the process table");
            }
            break;
        }
        case Sys::Wake: {
            std::vector<Proc*> due;
            for (Proc& p : s.procs)
                if (p.state == PState::Sleeping && p.wakeAt >= 0 && p.wakeAt <= s.timeMs) due.push_back(&p);
            std::sort(due.begin(), due.end(), [](Proc* a, Proc* b) { return a->wakeAt != b->wakeAt ? a->wakeAt < b->wakeAt : a->pid < b->pid; });
            for (Proc* p : due) {
                p->wakeAt = -1;
                if (p->system) {
                    p->waitReason = "waiting for a command";
                    X.ev(p->pid, Ev::Wake, 0, 0, "bash: sleep finished, the shell continues with the next command");
                } else {
                    p->waitReason.clear();
                    X.makeReady(*p);
                    X.ev(p->pid, Ev::Wake, p->line(), 0, "sleep() finished at " + secs(s.timeMs) + ": PID " + std::to_string(p->pid) + " Sleeping -> Ready");
                }
            }
            break;
        }
        case Sys::Shell: {
            std::string cmd = s.script[s.scriptPos++];
            std::string c = cmd;
            c.erase(0, c.find_first_not_of(" \t"));
            c.erase(c.find_last_not_of(" \t") + 1);
            X.output(cfg_.shellPid, true, std::string(s.atLineStart ? "" : "\n") + "$ " + c + "\n");
            Proc* sh = s.find(cfg_.shellPid);
            if (c.empty()) break;
            bool bg = !c.empty() && c.back() == '&';
            std::string body = c;
            if (bg) { body.pop_back(); body.erase(body.find_last_not_of(" \t") + 1); }
            X.ev(cfg_.shellPid, Ev::Shell, 0, 0, "bash executes: " + c);
            if (body.rfind("./", 0) == 0) {
                if (body.substr(2) != cfg_.programName) {
                    X.output(cfg_.shellPid, true, "bash: " + body + ": No such file or directory\n");
                    s.lastStatus = 127;
                } else if (X.launch(bg)) {
                    int pid = s.procs.back().pid;
                    if (bg) {
                        ++s.jobs;
                        X.output(cfg_.shellPid, true, "[" + std::to_string(s.jobs) + "] " + std::to_string(pid) + "\n");
                        s.lastStatus = 0;
                    } else {
                        s.fgJob = pid;
                        sh = s.find(cfg_.shellPid);
                        sh->state = PState::Waiting;
                        sh->waitFor = pid;
                        sh->waitReason = "waiting for the foreground job " + std::to_string(pid);
                    }
                }
            } else if (body == "echo $$") {
                X.output(cfg_.shellPid, true, std::to_string(cfg_.shellPid) + "\n");
            } else if (body == "echo $?") {
                X.output(cfg_.shellPid, true, std::to_string(s.lastStatus) + "\n");
                s.lastStatus = 0;
            } else if (body.rfind("echo", 0) == 0 && (body.size() == 4 || body[4] == ' ')) {
                X.output(cfg_.shellPid, true, (body.size() > 5 ? body.substr(5) : "") + "\n");
                s.lastStatus = 0;
            } else if (body.rfind("ps", 0) == 0 && (body.size() == 2 || body[2] == ' ')) {
                X.output(cfg_.shellPid, true, shellQuery(s, cfg_, body));
                s.lastStatus = 0;
            } else if (body.rfind("sleep ", 0) == 0) {
                int n = std::atoi(body.c_str() + 6);
                if (n > 0 && n <= 3600) {
                    sh->wakeAt = s.timeMs + n * 1000LL;
                    sh->state = PState::Sleeping;
                    sh->waitReason = "sleep " + std::to_string(n) + " (shell)";
                } else X.output(cfg_.shellPid, true, "sleep: invalid time interval\n");
            } else if (body == "wait") {
                if (!sh->children.empty()) {
                    sh->waitFor = -1;
                    sh->state = PState::Waiting;
                    sh->waitReason = "wait: for all background jobs";
                }
            } else {
                std::string w = body.substr(0, body.find(' '));
                X.output(cfg_.shellPid, true, w + ": command not found (the simulated shell supports ./" + cfg_.programName +
                                                  ", ./" + cfg_.programName + " &, echo, echo $$, echo $?, ps, sleep N, wait)\n");
                s.lastStatus = 127;
            }
            break;
        }
        case Sys::Prompt:
            s.finalPrompt = true;
            X.output(cfg_.shellPid, true, std::string(s.atLineStart ? "" : "\n") + "$ ");
            s.atLineStart = false;
            X.ev(cfg_.shellPid, Ev::Shell, 0, 0, "bash prints the prompt: the terminal script is finished (later output of other processes appears after it)");
            break;
        case Sys::Clock: {
            long long t = -1;
            for (const Proc& p : s.procs)
                if (p.state == PState::Sleeping && p.wakeAt > s.timeMs && (t < 0 || p.wakeAt < t)) t = p.wakeAt;
            X.ev(0, Ev::Clock, 0, 0, "idle: no process can run; the simulated clock jumps from " + secs(s.timeMs) + " to " + secs(t) +
                                         " (no real waiting)");
            s.timeMs = t;
            break;
        }
        case Sys::None: break;
    }
}

int SysLab::choose(State& s) const {
    const Proc* curP = s.current >= 0 ? s.find(s.current) : nullptr;
    bool curRun = curP && curP->state == PState::Running;
    switch (cfg_.policy) {
        case Policy::ParentFirst: case Policy::ChildFirst:
            if (curRun) return curP->pid;
            return s.ready.empty() ? -1 : s.ready.front();
        case Policy::RoundRobin:
            if (curRun && (s.quantumUsed < cfg_.quantum || s.ready.empty())) return curP->pid;
            return s.ready.empty() ? (curRun ? curP->pid : -1) : s.ready.front();
        case Policy::Seeded: {
            std::vector<int> c;
            if (curRun) c.push_back(curP->pid);
            for (int p : s.ready) c.push_back(p);
            if (c.empty()) return -1;
            uint64_t r = s.rng * 6364136223846793005ULL + 1442695040888963407ULL;
            return c[(size_t)((r >> 33) % c.size())];
        }
        case Policy::Manual: return -1;
    }
    return -1;
}

// One instruction of process pid: runs bytecode until the next statement boundary, or until a
// system call that ends the instruction (fork, wait, sleep, exit, exec) or blocks the process.
void SysLab::doUser(State& s, int pid, Sink* k) const {
    Exec X{*this, s, k};
    if (s.stats.instructions >= cfg_.maxSteps) {
        X.halt("Instruction limit (" + std::to_string(cfg_.maxSteps) + " executed instructions) reached");
        return;
    }
    int pi = -1;
    for (size_t i = 0; i < s.procs.size(); ++i) if (s.procs[i].pid == pid) pi = (int)i;
    if (pi < 0) return;
    // dispatch: the previous holder of the CPU (if still runnable) goes back to the ready queue
    if (s.current != pid) {
        if (Proc* c = s.current >= 0 ? s.find(s.current) : nullptr; c && c->state == PState::Running) X.makeReady(*c);
        s.current = pid;
        s.quantumUsed = 0;
    }
    X.removeReady(pid);
    auto P = [&]() -> Proc& { return s.procs[pi]; };
    P().state = PState::Running;
    ++s.quantumUsed;
    s.timeMs += cfg_.stmtCostMs;
    ++P().instructions;
    ++s.stats.instructions;
    const Program& prog = *P().image;
    auto img = P().image;                    // keep the image alive even if exec replaces it
    int executed = 0, guard = 0;
    bool boundary = false;                   // a step-ending system call was executed
    auto pop = [&]() -> Value {
        if (P().stack.empty()) return Value::num(0);
        Value v = P().stack.back();
        P().stack.pop_back();
        return v;
    };
    auto push = [&](Value v) { P().stack.push_back(v); };
    auto fault = [&](int sig, const std::string& why, int line) {
        X.ev(pid, Ev::Fault, line, 0, why);
        X.terminate(P(), 0, sig, line);
    };
    int stmtLine = P().line();
    bool resumed = P().pc < (int)prog.code.size() && prog.code[P().pc].op != Op::Stmt;
    std::string notes;                       // condition results and stored values of this instruction
    while (!s.halted && P().state == PState::Running) {
        if (P().image.get() != &prog) break;              // exec replaced the image: the step ends
        if (P().pc >= (int)prog.code.size()) { X.terminate(P(), 0, 0, prog.endLine); break; }
        const Instr in = prog.code[P().pc];
        if (in.op == Op::Stmt) {
            if (executed > 0 || boundary) break;
            stmtLine = in.a;
        } else if (boundary && in.op == Op::Call) break;  // after fork/wait/...: stop before the next call
        if (++guard > 100000) { X.halt("An expression executed too many operations"); break; }
        ++executed;
        ++P().pc;
        switch (in.op) {
            case Op::Stmt: break;
            case Op::Push: push(Value::num(in.a)); break;
            case Op::PushStr: push({Value::Str, in.a}); break;
            case Op::PushArr: push({Value::Arr, in.a}); break;
            case Op::PushNull: push({Value::Null, 0}); break;
            case Op::PushAddr: push({Value::Addr, in.a}); break;
            case Op::Load:
                if (!P().init[in.a])
                    X.ev(pid, Ev::Warning, in.line, 0, "reads the uninitialised variable '" + prog.varNames[in.a] + "' (indeterminate in C; the simulator uses 0)");
                push(P().vars[in.a]);
                break;
            case Op::Store: {
                Value v = pop();
                if (P().cow[in.a]) {
                    P().cow[in.a] = 0;
                    X.ev(pid, Ev::CopyOnWrite, in.line, 0, "copy-on-write: first write to '" + prog.varNames[in.a] +
                                                              "' after fork() - this process gets its own private copy of the page (conceptual)");
                }
                P().vars[in.a] = v;
                P().init[in.a] = 1;
                push(v);
                if (v.kind == Value::Int) notes += (notes.empty() ? "" : ", ") + prog.varNames[in.a] + " = " + std::to_string(v.i);
                break;
            }
            case Op::Pop: pop(); break;
            case Op::Neg: { Value v = pop(); push(Value::num(-(int)v.i)); break; }
            case Op::Not: { Value v = pop(); push(Value::num(v.kind == Value::Null ? 1 : (v.kind == Value::Int ? v.i == 0 : 0))); break; }
            case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: case Op::Mod: case Op::Lt: case Op::Le: case Op::Gt:
            case Op::Ge: case Op::Eq: case Op::Ne: {
                long long b = pop().i, a = pop().i, r = 0;
                switch (in.op) {
                    case Op::Add: r = (int)(a + b); break;
                    case Op::Sub: r = (int)(a - b); break;
                    case Op::Mul: r = (int)(a * b); break;
                    case Op::Div: case Op::Mod:
                        if (b == 0) { fault(8, "division by zero: the kernel sends SIGFPE and the process is killed", in.line); break; }
                        r = in.op == Op::Div ? a / b : a % b;
                        break;
                    case Op::Lt: r = a < b; break; case Op::Le: r = a <= b; break;
                    case Op::Gt: r = a > b; break; case Op::Ge: r = a >= b; break;
                    case Op::Eq: r = a == b; break; case Op::Ne: r = a != b; break;
                    default: break;
                }
                if (P().state != PState::Zombie) push(Value::num(r));
                break;
            }
            case Op::Index: {
                long long i = pop().i;
                Value arr = pop();
                const std::vector<int>& a = prog.arrays[arr.i];
                if (i < 0 || i >= (long long)a.size()) { fault(11, "array index " + std::to_string(i) + " out of bounds: SIGSEGV", in.line); break; }
                push(a[i] < 0 ? Value{Value::Null, 0} : Value{Value::Str, a[i]});
                break;
            }
            case Op::Jmp: P().pc = in.a; break;
            case Op::Jz: {
                Value v = pop();
                bool z = v.kind == Value::Null || (v.kind == Value::Int && v.i == 0);
                if (z) P().pc = in.a;
                if (in.line == stmtLine) notes += std::string(notes.empty() ? "" : ", ") + "condition " + (z ? "false" : "true");
                break;
            }
            case Op::Jnz: { Value v = pop(); bool z = v.kind == Value::Null || (v.kind == Value::Int && v.i == 0); if (!z) P().pc = in.a; break; }
            case Op::LoopInit: P().loops[in.a] = 0; break;
            case Op::LoopCheck:
                if (++P().loops[in.a] > cfg_.maxLoopIter)
                    X.halt("Loop iteration limit (" + std::to_string(cfg_.maxLoopIter) + ") reached by PID " + std::to_string(pid) + " at line " + std::to_string(in.line));
                break;
            case Op::LoadErrno: push(Value::num(P().lastErrno)); break;
            case Op::Ret: {
                Value v = pop();
                P().lastCall = "return " + std::to_string(v.i) + " from main";
                X.ev(pid, Ev::Call, in.line, 0, "return " + std::to_string(v.i) + " from main(): same as exit(" + std::to_string(v.i) + ")");
                X.terminate(P(), (int)v.i, 0, in.line);
                break;
            }
            case Op::Call: {
                Builtin b = (Builtin)in.a;
                int n = in.b;
                std::string nm = builtinName(b);
                // arguments are on the stack (last on top)
                auto args = [&]() {
                    std::vector<Value> a(P().stack.end() - std::min<size_t>(n, P().stack.size()), P().stack.end());
                    return a;
                };
                auto dropArgs = [&]() { for (int i = 0; i < n && !P().stack.empty(); ++i) P().stack.pop_back(); };
                switch (b) {
                    case Builtin::Printf: case Builtin::Puts: case Builtin::Perror: {
                        std::vector<Value> a = args();
                        dropArgs();
                        std::string text;
                        if (b == Builtin::Printf) text = formatPrintf(prog, strOf(prog, a[0]), std::vector<Value>(a.begin() + 1, a.end()));
                        else if (b == Builtin::Puts) text = strOf(prog, a[0]) + "\n";
                        else text = strOf(prog, a[0]) + ": " + strerr(P().lastErrno) + "\n";
                        X.output(pid, false, text);
                        ++s.stats.outputEvents;
                        X.ev(pid, Ev::Output, in.line, 0, nm + " -> " + quoteShort(text));
                        push(Value::num((int)text.size()));
                        break;
                    }
                    case Builtin::Fflush: dropArgs(); push(Value::num(0)); break;
                    case Builtin::Getpid:
                        push(Value::num(pid));
                        P().lastCall = "getpid() = " + std::to_string(pid);
                        X.ev(pid, Ev::Call, in.line, 0, "getpid() returns " + std::to_string(pid) + " (looked up in the simulated process table)");
                        break;
                    case Builtin::Getppid: {
                        int pp = P().ppid;
                        push(Value::num(pp));
                        P().lastCall = "getppid() = " + std::to_string(pp);
                        std::string who = pp == cfg_.shellPid ? "the shell bash" : pp == cfg_.reaperPid && pp != P().origPpid ? "the reaper (re-parented)" : "the parent process";
                        X.ev(pid, Ev::Call, in.line, pp, "getppid() returns " + std::to_string(pp) + " (" + who + ")");
                        break;
                    }
                    case Builtin::Fork: {
                        ++s.forkCalls;
                        bool fail = cfg_.forkFail == ForkFail::All || (cfg_.forkFail == ForkFail::Nth && s.forkCalls == cfg_.failNth);
                        boundary = true;
                        if (fail) {
                            push(Value::num(-1));
                            P().lastErrno = kEAGAIN;
                            P().lastForkRet = -1;
                            P().lastCall = "fork() = -1 (EAGAIN)";
                            ++s.stats.forkFail;
                            X.ev(pid, Ev::ForkFail, in.line, 0, "fork() FAILED (simulated): returns -1, errno = EAGAIN (" + std::string(strerr(kEAGAIN)) +
                                                                  "); no child process is created");
                            break;
                        }
                        if (s.stats.created >= cfg_.maxProcs) {
                            X.halt("Process limit (" + std::to_string(cfg_.maxProcs) + " simulated processes) reached at fork() on line " + std::to_string(in.line));
                            break;
                        }
                        Proc c = P();                      // clone the whole execution context
                        c.pid = X.allocPid();
                        c.ppid = c.origPpid = pid;
                        c.children.clear();
                        c.forked.clear();
                        c.instructions = 0;
                        c.createdAt = s.timeMs;
                        c.exitedAt = c.reapedAt = -1;
                        c.reapedBy = -1;
                        c.execs = 0;
                        c.background = false;
                        c.lastForkRet = 0;
                        c.lastErrno = 0;
                        c.lastCall = "fork() = 0 (in the child)";
                        c.stack.push_back(Value::num(0));
                        std::fill(c.cow.begin(), c.cow.end(), 1);
                        std::fill(P().cow.begin(), P().cow.end(), 1);
                        push(Value::num(c.pid));
                        P().lastForkRet = c.pid;
                        P().lastCall = "fork() = " + std::to_string(c.pid) + " (in the parent)";
                        P().children.push_back(c.pid);
                        P().forked.push_back(c.pid);
                        int cpid = c.pid;
                        ++s.stats.created;
                        ++s.stats.childrenCreated;
                        ++s.stats.forkOk;
                        // a child that resumes in the middle of "fork();" has nothing left to do: skip the pop
                        while (c.pc < (int)prog.code.size() && prog.code[c.pc].op == Op::Pop) { ++c.pc; c.stack.pop_back(); }
                        if (cfg_.policy == Policy::ChildFirst) {
                            c.state = PState::Running;
                            s.procs.push_back(std::move(c));
                            P().state = PState::Ready;
                            s.ready.push_front(pid);
                            s.current = cpid;
                            s.quantumUsed = 0;
                        } else {
                            c.state = PState::Ready;
                            s.procs.push_back(std::move(c));
                            s.ready.push_back(cpid);
                        }
                        X.ev(pid, Ev::Fork, in.line, cpid,
                             "fork() creates child " + std::to_string(cpid) + " as a copy of " + std::to_string(pid) +
                             " (same code, variables, program counter); it returns " + std::to_string(cpid) + " in the parent and 0 in the child");
                        break;
                    }
                    case Builtin::Sleep: {
                        long long sec = pop().i;
                        boundary = true;
                        push(Value::num(0));
                        if (sec <= 0) { X.ev(pid, Ev::Call, in.line, 0, "sleep(" + std::to_string(sec) + ") returns immediately"); break; }
                        sec = std::min<long long>(sec, 86400);
                        P().state = PState::Sleeping;
                        P().wakeAt = s.timeMs + sec * 1000;
                        P().waitReason = "sleep(" + std::to_string(sec) + "): until t = " + secs(P().wakeAt);
                        P().lastCall = "sleep(" + std::to_string(sec) + ")";
                        X.removeReady(pid);
                        if (s.current == pid) s.current = -1;
                        X.ev(pid, Ev::Sleep, in.line, 0, "sleep(" + std::to_string(sec) + "): Running -> Sleeping until t = " + secs(P().wakeAt) +
                                                            " (simulated time; the GUI never blocks)");
                        break;
                    }
                    case Builtin::Wait: case Builtin::Waitpid: {
                        std::vector<Value> a = args();
                        boundary = true;
                        int target = b == Builtin::Wait ? -1 : (int)a[0].i;
                        Value addr = b == Builtin::Wait ? a[0] : a[1];
                        bool nohang = b == Builtin::Waitpid && (a[2].i & 1);
                        if (target == 0 || target < -1) target = -1;     // process groups are not modelled
                        std::string call = b == Builtin::Wait ? std::string(addr.kind == Value::Addr ? "wait(&" + prog.varNames[addr.i] + ")" : "wait(NULL)")
                                                              : "waitpid(" + std::to_string(a[0].i) + ", ...)";
                        Proc* z = nullptr;
                        bool haveChild = false;
                        for (int c : P().children) {
                            Proc* ch = s.find(c);
                            if (!ch || (target > 0 && c != target)) continue;
                            haveChild = true;
                            if (ch->state == PState::Zombie && (!z || ch->zombieOrder < z->zombieOrder)) z = ch;
                        }
                        if (z) {
                            dropArgs();
                            int zpid = z->pid, st = z->waitStatus;
                            std::string what = z->termSignal ? "killed by signal " + std::to_string(z->termSignal) : "exit code " + std::to_string(z->exitCode);
                            X.reap(*z, pid);
                            if (addr.kind == Value::Addr) {
                                if (P().cow[addr.i]) P().cow[addr.i] = 0;
                                P().vars[addr.i] = Value::num(st);
                                P().init[addr.i] = 1;
                            }
                            push(Value::num(zpid));
                            P().waitFor = -2;
                            P().waitReason.clear();
                            P().lastCall = call + " = " + std::to_string(zpid);
                            X.ev(pid, Ev::WaitReap, in.line, zpid,
                                 call + " returns " + std::to_string(zpid) + ": the zombie child (" + what + ") is REAPED and removed from the process table" +
                                 (addr.kind == Value::Addr ? "; encoded status " + std::to_string(st) + " (" + hexStatus(st) + ") stored in '" + prog.varNames[addr.i] + "'" : ""));
                        } else if (!haveChild) {
                            dropArgs();
                            push(Value::num(-1));
                            P().lastErrno = kECHILD;
                            P().waitFor = -2;
                            P().lastCall = call + " = -1 (ECHILD)";
                            X.ev(pid, Ev::WaitNoChild, in.line, 0, call + " returns -1 immediately: errno = ECHILD (no child processes to wait for)");
                        } else if (nohang) {
                            dropArgs();
                            push(Value::num(0));
                            P().lastCall = call + " = 0 (WNOHANG)";
                            X.ev(pid, Ev::WaitNoHang, in.line, 0, call + " with WNOHANG returns 0: children exist but none has terminated yet");
                        } else {
                            --P().pc;                      // the call runs again when the process is woken up
                            P().state = PState::Waiting;
                            P().waitFor = target;
                            P().waitReason = target > 0 ? call + ": for child " + std::to_string(target) + " to terminate"
                                                        : call + ": for any of " + std::to_string(P().children.size()) + " child(ren) to terminate";
                            P().lastCall = call + " (blocked)";
                            X.removeReady(pid);
                            if (s.current == pid) s.current = -1;
                            X.ev(pid, Ev::WaitBlock, in.line, target > 0 ? target : 0,
                                 call + ": no child has terminated yet -> PID " + std::to_string(pid) + " BLOCKS (Running -> Waiting); it cannot run the next statement");
                        }
                        break;
                    }
                    case Builtin::Exit: case Builtin::UExit: {
                        int code = (int)pop().i;
                        boundary = true;
                        P().lastCall = nm + "(" + std::to_string(code) + ")";
                        X.terminate(P(), code, 0, in.line);
                        break;
                    }
                    case Builtin::Wifexited: { int st = (int)pop().i; push(Value::num(SysLab::wifexited(st)));
                        X.ev(pid, Ev::Call, in.line, 0, "WIFEXITED(" + std::to_string(st) + ") = " + std::to_string(SysLab::wifexited(st)) +
                                                            (SysLab::wifexited(st) ? " (normal termination: low 7 bits are 0)" : " (not a normal exit)"));
                        break; }
                    case Builtin::Wexitstatus: { int st = (int)pop().i; push(Value::num(SysLab::wexitstatus(st)));
                        X.ev(pid, Ev::Call, in.line, 0, "WEXITSTATUS(" + std::to_string(st) + ") = (" + hexStatus(st) + " >> 8) & 0xff = " + std::to_string(SysLab::wexitstatus(st)) +
                                                            " (the decoded exit code)");
                        break; }
                    case Builtin::Wifsignaled: { int st = (int)pop().i; int r = (st & 0x7f) != 0 && (st & 0x7f) != 0x7f; push(Value::num(r)); break; }
                    case Builtin::Wtermsig: { int st = (int)pop().i; push(Value::num(st & 0x7f)); break; }
                    case Builtin::Execl: case Builtin::Execlp: case Builtin::Execv: case Builtin::Execvp: {
                        std::vector<Value> a = args();
                        dropArgs();
                        boundary = true;
                        std::string file = strOf(prog, a[0]);
                        std::vector<std::string> argv;
                        if (b == Builtin::Execl || b == Builtin::Execlp) {
                            for (size_t i = 1; i + 1 < a.size(); ++i) argv.push_back(strOf(prog, a[i]));
                        } else {
                            for (int id : prog.arrays[a[1].i]) { if (id < 0) break; argv.push_back(prog.strings[id]); }
                        }
                        bool searchPath = b == Builtin::Execlp || b == Builtin::Execvp;
                        std::string path = resolveVirtual(file, searchPath, cfg_.programName);
                        std::string joined;
                        for (const std::string& x : argv) joined += (joined.empty() ? "" : " ") + x;
                        std::shared_ptr<const Program> img;
                        if (!path.empty()) {
                            if (path == "/home/student/" + cfg_.programName) img = prog_;
                            else {
                                std::string src = virtualProgramSource(path, argv, cfg_.programName);
                                if (!src.empty()) {
                                    auto np = std::make_shared<Program>(*compileProgram(src, path));
                                    np->generated = true;
                                    img = np;
                                }
                            }
                        }
                        std::string call = nm + "(\"" + file + "\", ...)";
                        if (!img) {
                            push(Value::num(-1));
                            P().lastErrno = kENOENT;
                            P().lastCall = call + " = -1 (ENOENT)";
                            ++s.stats.execFail;
                            X.ev(pid, Ev::ExecFail, in.line, 0, call + " FAILED: returns -1, errno = ENOENT (" + strerr(kENOENT) + ")" +
                                                                    (searchPath ? " - not found in PATH" : file.find('/') == std::string::npos ? " - execl/execv do not search PATH: give the full path" : "") +
                                                                    ". The ORIGINAL program keeps running the next statement");
                            break;
                        }
                        std::string oldName = P().cmd;
                        Proc& p = P();
                        p.image = img;
                        p.pc = 0;
                        p.vars.assign(img->varNames.size(), Value::num(0));
                        p.init.assign(img->varNames.size(), 0);
                        p.cow.assign(img->varNames.size(), 0);
                        p.stack.clear();
                        p.loops.assign(img->loops, 0);
                        p.name = baseName(argv.empty() ? path : argv[0]);
                        p.cmd = joined.empty() ? path : joined;
                        ++p.execs;
                        p.lastCall = call + " (no return)";
                        ++s.stats.execOk;
                        X.ev(pid, Ev::ExecOk, in.line, 0,
                             call + " succeeds: the program image of PID " + std::to_string(pid) + " is REPLACED by " + path + " (argv: " + joined +
                             ") - new code, data, stack and program counter; the PID " + std::to_string(pid) + " and the parent " + std::to_string(p.ppid) +
                             " stay the same, no new process is created, and the old code after the exec call never runs");
                        break;
                    }
                }
                break;
            }
        }
        if (P().state == PState::Zombie) break;
    }
    // A statement whose only remaining work is discarding a value (e.g. "sleep(2);" after the process
    // blocked inside the call) is finished now, so waking up does not cost an empty instruction.
    if (P().alive() && P().image.get() == &prog) {
        int k = P().pc;
        while (k < (int)prog.code.size() && prog.code[k].op == Op::Pop) ++k;
        if (k > P().pc && (k >= (int)prog.code.size() || prog.code[k].op == Op::Stmt)) {
            for (int i = P().pc; i < k && !P().stack.empty(); ++i) P().stack.pop_back();
            P().pc = k;
        }
    }
    if (P().state != PState::Running && s.current == pid) s.current = -1;
    if (X.significant == 0 && !s.halted) {
        std::string t = "line " + std::to_string(stmtLine) + ": " + sourceLine(prog, stmtLine);
        if (resumed && P().instructions == 1 && P().lastForkRet == 0)
            t = "the child resumes inside line " + std::to_string(stmtLine) + " right after fork(), which returned 0 here";
        else if (resumed) t = "completes line " + std::to_string(stmtLine) + ": " + sourceLine(prog, stmtLine);
        if (!notes.empty()) t += "  ->  " + notes;
        X.ev(pid, Ev::Stmt, stmtLine, 0, t);
    }
}

void SysLab::apply(State& s, int decision, Sink* k) const {
    ++s.steps;
    if (decision == 0) { doSystem(s, k); return; }
    int pid = decision / 2;
    bool chosen = decision % 2;
    if (chosen && cfg_.policy == Policy::Seeded) s.rng = s.rng * 6364136223846793005ULL + 1442695040888963407ULL;
    doUser(s, pid, k);
}

void SysLab::record(int decision) { decisions_.push_back(decision); }

bool SysLab::step(int pid, std::string* why) {
    auto refuse = [&](const std::string& m) { if (why) *why = m; return false; };
    if (cur_.halted) return refuse("the simulation was halted: " + cur_.haltReason);
    Sys sys = nextSystem(cur_);
    int decision = 0;
    if (pid <= 0) {
        if (sys == Sys::None) {
            if (cfg_.policy == Policy::Manual) return refuse(runnable().empty() ? "the program has finished" : "Manual mode: choose the process that runs next");
            int c = choose(cur_);
            if (c <= 0) return refuse("the program has finished");
            decision = c * 2 + 1;
        }
    } else {
        if (sys == Sys::Reap || sys == Sys::Wake) return refuse("a system action (reaping / wake-up) is pending: perform it first");
        const Proc* p = cur_.find(pid);
        if (!p || p->system) return refuse("PID " + std::to_string(pid) + " is not a program process");
        if (!p->runnable()) return refuse("PID " + std::to_string(pid) + " is " + pstateName(p->state) + " and cannot execute instructions");
        decision = pid * 2;
    }
    Sink k{&events_, &out_, (int)decisions_.size() + 1};
    StepInfo si;
    si.evBegin = (int)events_.size();
    si.outBegin = (int)out_.size();
    int actor = decision / 2;
    const Proc* ap = actor ? cur_.find(actor) : nullptr;
    si.line = ap ? ap->line() : 0;
    apply(cur_, decision, &k);
    si.actor = actor;
    si.system = decision == 0;
    si.timeMs = cur_.timeMs;
    si.evEnd = (int)events_.size();
    si.outEnd = (int)out_.size();
    // summary: the most telling event of the step (a system call result before a lookup or a note)
    auto rank = [](Ev k) { return k == Ev::Stmt ? 3 : k == Ev::Call ? 2 : (k == Ev::Warning || k == Ev::CopyOnWrite) ? 4 : 1; };
    int best = 5;
    for (int i = si.evBegin; i < si.evEnd; ++i)
        if (rank(events_[i].kind) < best) { best = rank(events_[i].kind); si.summary = events_[i].text; }
    if (si.summary.empty() && si.evEnd > si.evBegin) si.summary = events_[si.evBegin].text;
    if (si.summary.empty()) si.summary = decision == 0 ? "system step" : "PID " + std::to_string(actor) + " executes line " + std::to_string(si.line);
    record(decision);
    info_.push_back(si);
    if ((int)decisions_.size() % kCheckpoint == 0) checkpoints_.push_back(cur_);
    return true;
}

int SysLab::drainSystem() {
    int n = 0;
    while (!cur_.halted && nextSystem(cur_) != Sys::None && n < 100000 && step()) ++n;
    return n;
}

int SysLab::runToEnd() {
    int n = 0;
    int cap = cfg_.maxSteps * 4 + 20000;
    while (!finished() && n < cap) {
        if (cfg_.policy == Policy::Manual && !systemPending()) break;
        if (!step()) break;
        ++n;
    }
    return n;
}

State SysLab::stateAt(int step) const {
    step = std::clamp(step, 0, length());
    if (step == length()) return cur_;
    int c = step / kCheckpoint;
    State s = checkpoints_[c];
    for (int i = c * kCheckpoint; i < step; ++i) apply(s, decisions_[i], nullptr);
    return s;
}

void SysLab::replay(const std::function<void(int, const State&)>& f) const {
    State s = checkpoints_[0];
    f(0, s);
    for (int i = 0; i < length(); ++i) {
        apply(s, decisions_[i], nullptr);
        f(i + 1, s);
    }
}

void SysLab::truncate(int n) {
    n = std::clamp(n, 0, length());
    if (n == length()) return;
    cur_ = stateAt(n);
    decisions_.resize(n);
    info_.resize(n + 1);
    events_.resize(info_[n].evEnd);
    out_.resize(info_[n].outEnd);
    checkpoints_.resize(n / kCheckpoint + 1);
}

std::string SysLab::terminalText(int step) const {
    step = std::clamp(step, 0, length());
    std::string t;
    for (int i = 0; i < info_[step].outEnd; ++i) t += out_[i].text;
    return t;
}

std::string SysLab::shellQuery(const State& s, const Config& cfg, const std::string& cmdIn) {
    std::string cmd = cmdIn;
    cmd.erase(0, cmd.find_first_not_of(" \t"));
    cmd.erase(cmd.find_last_not_of(" \t") + 1);
    if (cmd == "echo $$") return std::to_string(cfg.shellPid) + "\n";
    if (cmd == "echo $?") return std::to_string(s.lastStatus) + "\n";
    if (cmd.rfind("ps", 0) != 0) return "only ps, ps aux | grep <text>, echo $$ and echo $? can inspect the simulated system\n";
    std::string pattern;
    size_t bar = cmd.find('|');
    bool aux = cmd.find("aux") != std::string::npos;
    if (bar != std::string::npos) {
        std::string g = cmd.substr(bar + 1);
        g.erase(0, g.find_first_not_of(" \t"));
        if (g.rfind("grep ", 0) == 0) { pattern = g.substr(5); pattern.erase(0, pattern.find_first_not_of(" \t")); }
    }
    std::vector<const Proc*> v;
    for (const Proc& p : s.procs)
        if (p.state != PState::Reaped && (p.pid == cfg.shellPid || !p.system || aux)) v.push_back(&p);
    std::sort(v.begin(), v.end(), [](const Proc* a, const Proc* b) { return a->pid < b->pid; });
    std::vector<std::string> lines;
    char b[256];
    if (aux) lines.push_back("USER         PID    PPID STAT  TIME COMMAND");
    else lines.push_back("    PID    PPID STAT   TIME CMD");
    for (const Proc* p : v) {
        std::string stat(1, psStat(p->state));
        if (p->pid == cfg.shellPid) stat = "Ss";
        if (!p->system && !p->background && p->state != PState::Zombie) stat += "+";
        std::string cmdl = p->state == PState::Zombie ? "[" + p->name + "] <defunct>" : p->cmd;
        if (aux) std::snprintf(b, sizeof b, "%-8s %7d %7d %-4s  0:00 %s", p->system && p->pid != cfg.shellPid ? "root" : "student", p->pid, p->ppid, stat.c_str(), cmdl.c_str());
        else std::snprintf(b, sizeof b, "%7d %7d %-4s %6s %s", p->pid, p->ppid, stat.c_str(), "0:00", cmdl.c_str());
        lines.push_back(b);
    }
    std::string out;
    for (const std::string& l : lines)
        if (pattern.empty() || l.find(pattern) != std::string::npos) out += l + "\n";
    return out;
}

} // namespace syslab
