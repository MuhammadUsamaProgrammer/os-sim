// test_syslab.cpp - System Call Laboratory: interpreter, process model and every Lab Journal 06 task.
#include <algorithm>
#include <functional>
#include <set>
#include <sstream>
#include "check.h"
#include "syslab.h"

using namespace syslab;

static Config cfgOf(const std::string& id, const std::function<void(Config&)>& f = {}) {
    const LabSample* s = findLabSample(id);
    Config c = s ? sampleConfig(*s) : Config{};
    if (f) f(c);
    return c;
}

static std::string runText(const Config& c, State* out = nullptr) {
    SysLab lab(c);
    lab.runToEnd();
    if (out) *out = lab.state();
    return lab.terminalText(lab.length());
}

static int countOf(const std::string& text, const std::string& what) {
    int n = 0;
    for (size_t p = text.find(what); p != std::string::npos; p = text.find(what, p + 1)) ++n;
    return n;
}

static std::vector<std::string> programLines(const std::string& t) {
    std::vector<std::string> v;
    std::istringstream in(t);
    std::string l;
    while (std::getline(in, l)) {
        if (l.rfind("$ ", 0) == 0) l = l.substr(2);    // output that follows the final prompt
        if (!l.empty() && l.rfind("./", 0) != 0 && l != "$") v.push_back(l);
    }
    std::sort(v.begin(), v.end());
    return v;
}

static int var(const Proc& p, const std::string& name) {
    for (size_t i = 0; i < p.image->varNames.size(); ++i)
        if (p.image->varNames[i] == name) return (int)p.vars[i].i;
    return -12345;
}

int main() {
    // ---------------------------------------------------------------- sample library
    {
        int journal = 0;
        std::set<std::string> tasks;
        for (const LabSample& s : labSamples()) {
            if (s.journal) { ++journal; tasks.insert(s.task); }
            bool ok = true;
            try { SysLab lab(sampleConfig(s)); lab.runToEnd(); ok = lab.finished() && !lab.state().halted; }
            catch (const std::exception& e) { ok = false; std::printf("sample %s: %s\n", s.id.c_str(), e.what()); }
            CHECK(ok);
        }
        CHECK(journal >= 12);                       // tasks 1-10, Task 6 A + B, Task 7 exit(7)
        CHECK(tasks.size() == 10);
        CHECK(labSamples().size() >= 24);
    }

    // ---------------------------------------------------------------- Task 1: one fork, one child
    {
        State st;
        std::string t = runText(cfgOf("task1"), &st);
        CHECK(countOf(t, "Before fork()") == 1);
        CHECK(countOf(t, "After fork()") == 2);
        CHECK(st.stats.created == 2);
        CHECK(st.stats.childrenCreated == 1);
        CHECK(st.stats.forkOk == 1 && st.stats.forkFail == 0);
        CHECK(st.counts().existing == 0 && st.stats.reaped == 2);
    }
    // ---------------------------------------------------------------- Task 2: PIDs across runs
    {
        std::string t = runText(cfgOf("task2"));
        CHECK(countOf(t, "Process ID = 20790") == 1);
        CHECK(countOf(t, "Process ID = 20791") == 1);
        std::string t3 = runText(cfgOf("task2-runs"));
        CHECK(countOf(t3, "Process ID = 20792") == 1 && countOf(t3, "\n3152\n") == 1);
    }
    // ---------------------------------------------------------------- Task 3: PPID is the shell
    {
        std::string t = runText(cfgOf("task3"));
        CHECK(countOf(t, "Process ID = 21055") == 1);
        CHECK(countOf(t, "Parent Process ID = 3152") == 1);
        CHECK(countOf(t, "$ echo $$\n3152\n") == 1);
    }
    // ---------------------------------------------------------------- Task 4: return values, branches, wait
    {
        SysLab lab(cfgOf("task4"));
        bool sawFork = false;
        while (lab.step()) {
            const State& s = lab.state();
            const Proc* parent = s.find(21140);
            const Proc* child = s.find(21141);
            if (child && !sawFork) {
                sawFork = true;
                CHECK(parent->lastForkRet == 21141);
                CHECK(child->lastForkRet == 0);
                CHECK(child->ppid == 21140 && child->origPpid == 21140);
                CHECK(child->pc == parent->pc - 2 || child->pc <= parent->pc);   // child resumes right after fork()
                CHECK(var(*parent, "pid") == 21141);                         // parent assigned in the same instruction
            }
            if (child && child->instructions == 1) CHECK(var(*child, "pid") == 0);   // child: return value 0 stored
        }
        CHECK(sawFork);
        std::string t = lab.terminalText(lab.length());
        CHECK(countOf(t, "This is the Parent Process") == 1 && countOf(t, "This is the Child Process") == 1);
        CHECK(countOf(t, "Child Process ID = 21141") == 2);
        CHECK(countOf(t, "Parent Process ID = 21140") == 2);
        CHECK(lab.state().find(21141)->reapedBy == 21140);   // the parent's wait(NULL) reaped the child
        CHECK(countOf(t, "Process creation failed") == 0);
    }
    // ---------------------------------------------------------------- fork failure (no child)
    {
        State st;
        std::string t = runText(cfgOf("task4-forkfail"), &st);
        CHECK(countOf(t, "Process creation failed") == 1);
        CHECK(st.stats.created == 1 && st.stats.childrenCreated == 0 && st.stats.forkFail == 1);
        CHECK(st.lastStatus == 1);
        CHECK(st.find(21141) == nullptr);
        // failing only the 2nd fork() call of Task 6 B: 3 processes instead of 4
        State s2;
        std::string t2 = runText(cfgOf("task6b", [](Config& c) { c.forkFail = ForkFail::Nth; c.failNth = 2; }), &s2);
        CHECK(s2.stats.created == 3 && s2.stats.forkFail == 1 && countOf(t2, "Hello from PID") == 3);
    }
    // ---------------------------------------------------------------- Task 5: blocked parent, sleep
    {
        SysLab lab(cfgOf("task5"));
        bool sawWaiting = false, sawSleeping = false;
        while (lab.step()) {
            const State& s = lab.state();
            const Proc* parent = s.find(21323);
            const Proc* child = s.find(21324);
            std::string t = lab.terminalText(lab.length());
            if (parent->state == PState::Waiting) sawWaiting = true;
            if (child && child->state == PState::Sleeping) {
                sawSleeping = true;
                CHECK(child->wakeAt >= 2000 && child->wakeAt < 2100);   // sleep(2) = 2 simulated seconds
            }
            // the parent never prints its last lines before the child has terminated and been collected
            if (countOf(t, "Child has finished.") > 0) CHECK(child && child->state == PState::Reaped && countOf(t, "Child process finished") == 1);
        }
        CHECK(sawWaiting && sawSleeping);
        std::string t = lab.terminalText(lab.length());
        CHECK(t.find("Child process finished") < t.find("Child has finished."));
        CHECK(lab.state().timeMs >= 2000 && lab.state().timeMs < 2100);   // simulated, no real waiting
        // manual mode: a Waiting parent cannot be selected
        SysLab m(cfgOf("task5", [](Config& c) { c.policy = Policy::Manual; }));
        m.drainSystem();
        std::string why;
        CHECK(m.step(21323));                  // parent: fork
        m.drainSystem();
        for (int i = 0; i < 4; ++i) { CHECK(m.step(21323)); m.drainSystem(); }   // if, else-if, printf, printf
        CHECK(m.step(21323));                  // wait(NULL) -> blocks
        CHECK(m.state().find(21323)->state == PState::Waiting);
        CHECK(!m.step(21323, &why) && why.find("Waiting") != std::string::npos);
        CHECK(!m.step(-1, &why));              // manual mode never decides by itself
    }
    // ---------------------------------------------------------------- Task 6 A and B
    {
        State a, b;
        std::string ta = runText(cfgOf("task6a"), &a);
        CHECK(a.stats.created == 4 && a.stats.childrenCreated == 3);
        const Proc* root = a.find(21473);
        CHECK(root->forked.size() == 3);
        for (int c : root->forked) CHECK(a.find(c)->origPpid == 21473);
        CHECK(countOf(ta, "Parent PID = 21473") == 3);
        CHECK(ta.find("Parent process finished.") > ta.find("Child 3 created"));
        std::string tb = runText(cfgOf("task6b"), &b);
        CHECK(b.stats.created == 4 && countOf(tb, "Hello from PID") == 4);
        int depth2 = 0;       // B has a grandchild, A does not
        for (const Proc& p : b.procs)
            if (!p.system && p.origPpid != 3152 && b.find(p.origPpid) && b.find(p.origPpid)->origPpid != 3152) ++depth2;
        CHECK(depth2 == 1);
        CHECK(b.find(21480)->forked.size() == 2);
    }
    // ---------------------------------------------------------------- Task 7: exit status 5 and 7
    {
        SysLab lab(cfgOf("task7"));
        int encoded = -1;
        while (lab.step()) {
            const Proc* p = lab.state().find(21639);
            if (p && p->image && var(*p, "status") > 0) encoded = var(*p, "status");
            const Proc* c = lab.state().find(21640);
            if (c && c->state == PState::Zombie) CHECK(c->exitCode == 5 && c->waitStatus == 1280);
        }
        CHECK(encoded == 1280);                       // the encoded status, not 5
        CHECK(SysLab::wifexited(encoded) && SysLab::wexitstatus(encoded) == 5);
        CHECK(countOf(lab.terminalText(lab.length()), "Child exited with status: 5") == 1);
        std::string t = runText(cfgOf("task7b"));
        CHECK(countOf(t, "$ echo $?\n7\n") == 1);
        State s;
        std::string t2 = runText(cfgOf("exit-256"), &s);
        CHECK(countOf(t2, "child: 0") == 1 && countOf(t2, "$ echo $?\n44\n") == 1);
        std::string t3 = runText(cfgOf("sigfpe"));
        CHECK(countOf(t3, "killed by signal 8") == 1 && countOf(t3, "exited normally") == 0);
    }
    // ---------------------------------------------------------------- Task 8: orphan re-parenting, orders
    {
        State st;
        std::string t = runText(cfgOf("task8"), &st);
        const Proc* c = st.find(21800);
        CHECK(c->origPpid == 21799 && c->ppid == 1410);
        CHECK(countOf(t, "Original PPID = 21799") == 1);
        CHECK(countOf(t, "New PPID = 1410") == 1);
        CHECK(st.stats.reparented == 1 && c->reapedBy == 1410);
        // the same program when the parent runs first: the race is visible (legal order)
        std::string r = runText(cfgOf("task8-race"));
        CHECK(countOf(r, "Original PPID = 1410") == 1);
        // the synchronized variant always shows the original parent, for every interleaving seed
        for (unsigned seed = 1; seed <= 15; ++seed) {
            std::string sy = runText(cfgOf("task8-sync", [seed](Config& c) { c.policy = Policy::Seeded; c.seed = seed; }));
            CHECK(countOf(sy, "Original PPID = 21799") == 1 && countOf(sy, "New PPID = 1410") == 1);
        }
        std::string i1 = runText(cfgOf("orphan-init"));
        CHECK(countOf(i1, "New PPID = 1\n") == 1);
        // the ppid changes during the run (not hard-coded)
        SysLab lab(cfgOf("task8"));
        int before = -1, after = -1;
        while (lab.step()) {
            const Proc* ch = lab.state().find(21800);
            if (!ch) continue;
            if (before < 0) before = ch->ppid;
            after = ch->ppid;
        }
        CHECK(before == 21799 && after == 1410);
    }
    // ---------------------------------------------------------------- alternative scheduling orders
    {
        std::vector<std::string> ref = programLines(runText(cfgOf("task4")));
        std::set<std::string> orders;
        for (unsigned seed = 1; seed <= 30; ++seed) {
            Config c = cfgOf("task4", [seed](Config& x) { x.policy = Policy::Seeded; x.seed = seed; });
            std::string t = runText(c);
            CHECK(programLines(t) == ref);              // same lines, possibly different order
            orders.insert(t);
            CHECK(runText(c) == t);                     // a seed is reproducible
        }
        CHECK(orders.size() > 3);                       // the order really varies
        for (Policy p : {Policy::ChildFirst, Policy::RoundRobin}) {
            CHECK(programLines(runText(cfgOf("task4", [p](Config& x) { x.policy = p; }))) == ref);
            std::string t5 = runText(cfgOf("task5", [p](Config& x) { x.policy = p; }));
            CHECK(t5.find("Child process finished") < t5.find("Child has finished."));
        }
    }
    // ---------------------------------------------------------------- Task 9: zombie
    {
        SysLab lab(cfgOf("task9"));
        bool sawZombie = false;
        while (lab.step()) {
            const State& s = lab.state();
            const Proc* c = s.find(21952);
            if (c && c->state == PState::Zombie) {
                sawZombie = true;
                CHECK(c->exitCode == 0 && c->ppid == 21951);
                if (!lab.systemPending()) {
                    std::string why;
                    CHECK(!lab.step(21952, &why));      // a zombie never executes instructions
                    std::string ps = SysLab::shellQuery(s, lab.config(), "ps");
                    CHECK(ps.find(" Z ") != std::string::npos && ps.find("[zombie] <defunct>") != std::string::npos);
                }
            }
        }
        CHECK(sawZombie);
        std::string t = lab.terminalText(lab.length());
        CHECK(countOf(t, "[zombie] <defunct>") == 1);   // the scripted ps aux | grep Z
        CHECK(countOf(t, "Parent collected child process.") == 1);
        const Proc* c = lab.state().find(21952);
        CHECK(c->state == PState::Reaped && c->reapedBy == 21951 && c->reapedAt >= 30000);
        CHECK(lab.state().timeMs >= 30000 && lab.state().timeMs < 30100);
        CHECK(lab.length() < 100);                      // 30 s cost a clock jump, not 30 000 steps
    }
    // ---------------------------------------------------------------- Task 10: exec
    {
        SysLab lab(cfgOf("task10"));
        bool sawLs = false;
        while (lab.step()) {
            const Proc* c = lab.state().find(22011);
            if (c && c->image && c->image->name == "/bin/ls") {
                sawLs = true;
                CHECK(c->ppid == 22010 && c->name == "ls" && c->cmd == "ls -l");
                CHECK(c->image->generated && c->image != lab.program());
            }
        }
        CHECK(sawLs);
        const State& s = lab.state();
        std::string t = lab.terminalText(lab.length());
        CHECK(countOf(t, "This line will not print") == 0);
        CHECK(countOf(t, "total ") == 1 && countOf(t, "execution.c") == 1);
        CHECK(t.find("Parent process finished") > t.find("execution.c"));
        CHECK(s.stats.created == 2 && s.stats.execOk == 1);   // exec created no new process
        State f;
        std::string tf = runText(cfgOf("exec-fail"), &f);
        CHECK(countOf(tf, "execl: No such file or directory") == 1);
        CHECK(countOf(tf, "still running the ORIGINAL program as PID 22011") == 1);
        CHECK(countOf(tf, "child exit status 1") == 1);
        CHECK(f.stats.execFail == 1 && f.stats.execOk == 0);
        CHECK(f.find(22011)->image == nullptr || f.find(22011)->image->name == "./execution");
        std::string tv = runText(cfgOf("exec-vp"));
        CHECK(countOf(tv, "notes.txt") == 1 && countOf(tv, " ..\n") == 1);
    }
    // ---------------------------------------------------------------- independent variables, advanced
    {
        SysLab lab(cfgOf("variables"));
        bool both = false;
        while (lab.step()) {
            const Proc* p = lab.state().find(24400);
            const Proc* c = lab.state().find(24401);
            if (p && c && c->alive() && p->alive() && var(*c, "x") == 15) { both = true; CHECK(var(*p, "x") == 5); }
        }
        CHECK(both);
        State a, b, c;
        runText(cfgOf("three-forks"), &a);
        CHECK(a.stats.created == 8 && a.stats.forkOk == 7);
        runText(cfgOf("short-circuit"), &b);
        CHECK(b.stats.created == 5);
        runText(cfgOf("loop-fork"), &c);
        CHECK(c.stats.created == 8 && c.find(24100)->forked.size() == 3);
        std::string w = runText(cfgOf("waitpid-order"));
        CHECK(countOf(w, "first child 23001 exited with 1") == 1 && countOf(w, "second child 23002 exited with 2") == 1);
    }
    // ---------------------------------------------------------------- manual vs automatic
    {
        // Manual mode that always picks what the parent-first policy would pick gives the same run.
        Config ca = cfgOf("task6a");
        Config cm = ca;
        cm.policy = Policy::Manual;
        SysLab autoLab(ca), man(cm);
        autoLab.runToEnd();
        man.drainSystem();
        std::vector<int> order;
        for (const StepInfo& i : autoLab.steps()) if (!i.system && i.actor) order.push_back(i.actor);
        for (int pid : order) { CHECK(man.step(pid)); man.drainSystem(); }
        CHECK(man.terminalText(man.length()) == autoLab.terminalText(autoLab.length()));
        CHECK(man.finished());
        // child first: the child's message comes before the parent's
        std::string cf = runText(cfgOf("task4", [](Config& c) { c.policy = Policy::ChildFirst; }));
        CHECK(cf.find("This is the Child Process") < cf.find("This is the Parent Process"));
        std::string pf = runText(cfgOf("task4"));
        CHECK(pf.find("This is the Parent Process") < pf.find("This is the Child Process"));
        // round robin with quantum 1 alternates processes on every instruction
        SysLab rr(cfgOf("task6b", [](Config& c) { c.policy = Policy::RoundRobin; c.quantum = 1; }));
        rr.runToEnd();
        int switches = 0, last = 0;
        for (const StepInfo& i : rr.steps()) if (!i.system && i.actor) { if (last && i.actor != last) ++switches; last = i.actor; }
        CHECK(switches >= 5);
    }
    // ---------------------------------------------------------------- limits
    {
        State s;
        runText(cfgOf("three-forks", [](Config& c) { c.maxProcs = 4; }), &s);
        CHECK(s.halted && s.haltReason.find("Process limit") != std::string::npos && s.stats.created == 4);
        runText(cfgOf("task6a", [](Config& c) { c.maxSteps = 5; }), &s);
        CHECK(s.halted && s.haltReason.find("Instruction limit") != std::string::npos && s.stats.instructions == 5);
        Config loop;
        loop.programName = "spin";
        loop.source = "int main() {\n    int n = 0;\n    while (1) {\n        n++;\n    }\n}\n";
        loop.maxLoopIter = 50;
        runText(loop, &s);
        CHECK(s.halted && s.haltReason.find("Loop iteration limit") != std::string::npos);
        Config out;
        out.programName = "chatty";
        out.source = "#include <stdio.h>\nint main() {\n    int i;\n    for (i = 0; i < 900; i++) printf(\"0123456789\\n\");\n}\n";
        out.maxOutput = 1000;
        runText(out, &s);
        CHECK(s.halted && s.haltReason.find("Output limit") != std::string::npos && s.stats.outputBytes <= 1000);
        Config bomb;          // a fork bomb is stopped by the process limit (default 64)
        bomb.programName = "bomb";
        bomb.source = "#include <unistd.h>\nint main() {\n    while (1) {\n        fork();\n    }\n}\n";
        runText(bomb, &s);
        CHECK(s.halted && s.stats.created == 64);
    }
    // ---------------------------------------------------------------- invalid source is rejected
    {
        const char* bad[] = {
            "int main() { printf(\"x\\n\") }",                                       // missing ;
            "int main() { y = 3; return 0; }",                                       // undeclared
            "int main() { system(\"rm -rf /\"); return 0; }",                        // unknown function
            "int helper() { return 1; }\nint main() { return 0; }",                  // helper function
            "#define N 3\nint main() { return 0; }",                                 // preprocessor
            "int main() { printf(\"%d %d\\n\", 1); return 0; }",                    // printf mismatch
            "int main() { execl(\"/bin/ls\", \"ls\"); return 0; }",                  // execl without NULL
            "int main() { int *p; return 0; }",                                      // pointer
            "int main() { do { } while (1); return 0; }",                           // do-while
            "int main() { wait(5); return 0; }",                                     // wrong wait argument
            "int main() { char *a[] = {\"ls\"}; execvp(\"ls\", a); return 0; }",      // argv without NULL
            "int main() { printf(\"unterminated); }",                                // string
            "",                                                                       // no main
            "int main() { int x; int x; return 0; }",                                // redeclared
            "int main() { float f = 1.5; return 0; }",                               // float
        };
        for (const char* src : bad) {
            Config c;
            c.programName = "bad";
            c.source = src;
            bool threw = false;
            try { SysLab lab(c); } catch (const CompileError& e) { threw = e.line >= 1 && std::string(e.what()).size() > 10; }
            CHECK(threw);
        }
        try {
            compileProgram("int main() {\n  int a = 1;\n  b = 2;\n}\n", "x");
            CHECK(false);
        } catch (const CompileError& e) {
            CHECK(e.line == 3 && std::string(e.what()).find("undeclared variable 'b'") != std::string::npos);
        }
        Config badPids = cfgOf("task1", [](Config& c) { c.shellPid = 1; });
        CHECK_THROWS(SysLab x(badPids), std::invalid_argument);
    }
    // ---------------------------------------------------------------- step backward / replay / branches
    {
        for (const char* id : {"task4", "task5", "task6a", "task8", "task9", "task10", "short-circuit", "task4-seeded"}) {
            SysLab lab(cfgOf(id));
            lab.runToEnd();
            SysLab fresh(cfgOf(id));
            for (int k = 0; k <= lab.length(); ++k) {
                if (k > 0) fresh.step();
                State a = lab.stateAt(k);
                const State& b = fresh.state();
                bool same = a.timeMs == b.timeMs && a.procs.size() == b.procs.size() && a.stats.outputBytes == b.stats.outputBytes &&
                            a.ready == b.ready && a.eventCount == b.eventCount;
                for (size_t i = 0; same && i < a.procs.size(); ++i) {
                    const Proc &x = a.procs[i], &y = b.procs[i];
                    same = x.pid == y.pid && x.ppid == y.ppid && x.state == y.state && x.pc == y.pc && x.stack.size() == y.stack.size() &&
                           x.children == y.children && (x.image ? x.image->name : "") == (y.image ? y.image->name : "");
                    for (size_t v = 0; same && v < x.vars.size() && v < y.vars.size(); ++v) same = x.vars[v].i == y.vars[v].i;
                }
                CHECK(same);
                CHECK(lab.terminalText(k) == fresh.terminalText(k));
            }
        }
        // truncate: a manual choice after stepping back starts a new branch
        SysLab lab(cfgOf("task4", [](Config& c) { c.policy = Policy::Manual; }));
        lab.drainSystem();
        lab.step(21140);                         // fork
        lab.drainSystem();
        int at = lab.length();
        lab.step(21140);
        lab.step(21140);
        lab.step(21140);                         // parent prints first
        std::string parentFirst = lab.terminalText(lab.length());
        lab.truncate(at);
        CHECK(lab.length() == at && lab.state().find(21141)->state == PState::Ready);
        CHECK(lab.terminalText(lab.length()) == lab.terminalText(at));
        for (int i = 0; i < 4; ++i) lab.step(21141);   // pid = 0, if, else if, printf: the child prints first
        std::string childFirst = lab.terminalText(lab.length());
        CHECK(childFirst.find("This is the Child Process") != std::string::npos);
        CHECK(parentFirst.find("This is the Parent Process") != std::string::npos);
        CHECK(childFirst.find("This is the Parent Process") == std::string::npos);
        CHECK((int)lab.steps().size() == lab.length() + 1);
    }
    // ---------------------------------------------------------------- virtual programs
    {
        CHECK(resolveVirtual("/bin/ls", false, "x") == "/bin/ls");
        CHECK(resolveVirtual("ls", true, "x") == "/usr/bin/ls");
        CHECK(resolveVirtual("ls", false, "x").empty());          // execl does not search PATH
        CHECK(resolveVirtual("/bin/nope", false, "x").empty());
        CHECK(virtualListing("x", true, false).front().rfind("total", 0) == 0);
        Config c;
        c.programName = "e";
        c.source = "#include <unistd.h>\nint main() {\n    execlp(\"echo\", \"echo\", \"hi\", \"there\", NULL);\n    return 1;\n}\n";
        State s;
        std::string t = runText(c, &s);
        CHECK(countOf(t, "hi there\n") == 1 && s.lastStatus == 0);
    }
    // ---------------------------------------------------------------- the six GUI simulation modes
    {
        CHECK(simModes().size() == 6);
        std::set<std::string> ids;
        for (SimMode m : simModes()) {
            ids.insert(simModeId(m));
            CHECK(!simModeTitle(m).empty() && !simModeExplanation(m).empty());
            SysLab lab(simModeConfig(m));
            lab.runToEnd();
            CHECK(lab.finished() && !lab.state().halted && lab.state().counts().existing == 0);
        }
        CHECK(ids.size() == 6);
        // Parent & Child: two return values, PPID = parent, independent (interleaved) execution
        {
            SysLab lab(simModeConfig(SimMode::ParentChild));
            lab.runToEnd();
            std::string t = lab.terminalText(lab.length());
            CHECK(countOf(t, "Child: fork() returned 0, PID 4101, PPID 4100") == 1);
            CHECK(countOf(t, "Parent: fork() returned 4101, PID 4100") == 1);
            int switches = 0, last = 0;
            for (const StepInfo& i : lab.steps()) if (!i.system && i.actor) { if (last && i.actor != last) ++switches; last = i.actor; }
            CHECK(switches >= 3);
        }
        // Synchronization: the parent is Waiting while the child runs, and resumes last
        {
            SysLab lab(simModeConfig(SimMode::Synchronization));
            bool waitingWhileChildRuns = false;
            while (lab.step()) {
                const Proc* p = lab.state().find(4100);
                const Proc* c = lab.state().find(4101);
                if (p && c && p->state == PState::Waiting && c->alive()) waitingWhileChildRuns = true;
            }
            std::string t = lab.terminalText(lab.length());
            CHECK(waitingWhileChildRuns && t.find("Child 4101 done") < t.find("Parent resumes"));
        }
        // Multiple children: N direct children with unique PIDs and the same parent, all collected
        for (int n : {1, 3, 5, 8}) {
            State s;
            std::string t = runText(simModeConfig(SimMode::MultipleChildren, n), &s);
            CHECK(s.stats.childrenCreated == n && (int)s.find(4100)->forked.size() == n);
            CHECK(countOf(t, "PPID 4100") == n && countOf(t, "Parent collected child") == n);
            for (int c : s.find(4100)->forked) CHECK(s.find(c)->origPpid == 4100 && s.find(c)->reapedBy == 4100);
        }
        CHECK(simModeConfig(SimMode::MultipleChildren, 50).source == simModeConfig(SimMode::MultipleChildren, 8).source);
        // Termination: exit(5) kept by the zombie, collected and decoded by the parent
        {
            State s;
            std::string t = runText(simModeConfig(SimMode::Termination), &s);
            CHECK(countOf(t, "child exit status 5") == 1);
            CHECK(s.find(4101)->exitCode == 5 && s.find(4101)->waitStatus == 1280 && s.find(4101)->reapedBy == 4100);
        }
        // Zombie: the child is a zombie while the parent sleeps, cannot run, then is reaped by the parent
        {
            SysLab lab(simModeConfig(SimMode::Zombie));
            bool zombie = false;
            while (lab.step()) {
                const Proc* c = lab.state().find(4101);
                const Proc* p = lab.state().find(4100);
                if (c && c->state == PState::Zombie && p->state == PState::Sleeping) {
                    zombie = true;
                    std::string why;
                    if (!lab.systemPending()) CHECK(!lab.step(4101, &why));
                }
            }
            CHECK(zombie && lab.state().find(4101)->reapedBy == 4100);
        }
        // Orphan: adopted by init, PPID changes, keeps running
        {
            State s;
            std::string t = runText(simModeConfig(SimMode::Orphan), &s);
            CHECK(countOf(t, "Child 4101: my parent is 4100") == 1);
            CHECK(countOf(t, "Child 4101: adopted, parent is now 1") == 1);
            CHECK(t.find("Parent 4100 exits") < t.find("adopted") && countOf(t, "still running") == 1);
            CHECK(s.find(4101)->ppid == 1 && s.find(4101)->origPpid == 4100 && s.stats.reparented == 1);
        }
    }
    return report("test_syslab");
}
