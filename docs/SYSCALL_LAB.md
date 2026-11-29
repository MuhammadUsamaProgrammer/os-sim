# System Call Laboratory (Processes > System Call Laboratory)

The System Call Laboratory turns the ten exercises of **Lab Journal 06 (CSL-320, Operating System Lab)**
into interactive simulations. The journal's C programs run in a deterministic educational interpreter with
**virtual processes**: you can step through `fork()`, `getpid()`, `getppid()`, `wait()`, `sleep()`, `exit()`,
orphans, zombies and the `exec()` family one instruction at a time, see the process tree change, inspect
every process, and go backwards.

* **Simulation**: everything in the editor, the tree, the inspector, the terminal and the tables. PIDs are
  *simulated* numbers, never host PIDs. Nothing typed in the editor is compiled or executed natively.
* **Live Linux Demo** (bottom tab of the same page): predefined, bounded helper programs
  (`apps/ossim_helper.cpp`, the same demos as Processes > Process Lifecycle) that use real `fork/exec/wait`
  on application-owned children, all of which are reaped. The editor's code is never used there.

Files: `core/syslab.h`, `core/syslab.cpp` (lexer, compiler, interpreter), `core/syslab_samples.cpp` (virtual
directory, virtual programs, sample library), `gui/SyscallLabTab.*` (page), `gui/SyscallViews.*` (editor,
process tree, timeline), `tests/test_syslab.cpp`, the self-test section "syscall lab" in `gui/MainWindow.cpp`,
console command `ossim_console syscall [sample-id | file.c] [--events] [--policy=parent|child|rr|seed=N]`.

---

## 1. Quick start

1. Open **Processes > System Call Laboratory**.
2. Press **Load Sample** (or use the *Scenario* box) and pick e.g. *Lab Journal 06 > Task 4*.
3. Press **Run** (animated playback), or **Next** / **Prev** to step one instruction forwards / backwards,
   **Run to End** to jump to the end, **Stop** to return to step 0, **Reset** to rebuild from the inputs.
   The speed slider changes only the animation rate, never the results.
4. Click a process in the tree (or in the *Process table*) to inspect it on the right.
5. Change the **Execution policy** to *Manual*, then use **Execute one instruction** with a Ready process to
   decide yourself whether the parent or the child runs next.

## 2. Lab-task-to-simulation coverage matrix

| Journal task | Built-in sample(s) | What the simulation shows | Automated checks (`test_syslab`, self-test) |
|---|---|---|---|
| 1 `fork()` | `task1` | 1 x "Before fork()", 2 x "After fork()"; the child node grows out of the parent; both continue after `fork()` | 2 processes, 1 child, 1 successful fork, all reaped |
| 2 `getpid()` | `task2`, `task2-runs` | the terminal script runs `./pid` twice (three times): each run is a new process with the next simulated PID (20790, 20791, 20792) | PIDs of every run, `echo $$` = 3152 |
| 3 `getppid()` + `echo $$` | `task3` | tree init > bash (3152) > ./ppid; `getppid()` = 3152 = `echo $$` | both lines and the shell output |
| 4 `fork()` + if / else-if / else | `task4`, `task4-forkfail`, `task4-seeded` | return value -1 / 0 / child PID, independent `pid` variables and program counters, `wait(NULL)`; simulated fork failure; seeded interleavings | fork returns, branch outputs, failed fork creates no child, 30 seeds give the same lines in different (legal) orders |
| 5 `sleep()` + `wait()` | `task5` | child Sleeping 2 simulated s, parent Waiting, wake-up, reap, parent continues; state timeline | parent never prints "Child has finished." before the child is reaped; Waiting parent cannot be selected; t = 2.0xx s |
| 6 multiple children (A: loop) | `task6a` | 3 loop iterations, 1 child per iteration, each child returns at once; parent waits 3 times | exactly 3 direct children, 4 processes, final message last |
| 6 two forks (B) | `task6b` | first fork: 2 processes, both execute the second fork: 4 processes, 4 lines; a grandchild appears | 4 processes, depth 3 (one grandchild) |
| 7 `exit(5)`, `WIFEXITED`, `WEXITSTATUS` | `task7` | zombie keeps encoded status 1280 (0x0500); `wait(&status)` stores the encoded value; the decoded value 5 is printed | encoded 1280 vs decoded 5 |
| 7 `exit(7)` + `echo $?` | `task7b` | the shell reaps the program and `$?` = 7 | `echo $?` prints 7 |
| 8 orphan | `task8`, `task8-race`, `task8-sync`, `orphan-init` | parent exits, child re-parented to the reaper; the dashed "created by" arc stays, the solid parent edge moves; reaper PID 1410 (subreaper, as in the journal screenshot) or 1 | current PPID changes 21799 -> 1410, original PPID kept, race order, synchronized variant under 15 seeds |
| 9 zombie + `ps` | `task9` | child Zombie (state Z, `[zombie] <defunct>`) while the parent sleeps 30 simulated s; `./zombie &`, `sleep 1`, `ps aux \| grep Z`; parent's `wait()` reaps it | zombie cannot execute, ps shows Z, reaped by the parent at t >= 30 s in < 100 steps |
| 10 `execl()` / `execvp()` | `task10`, `exec-vp`, `exec-fail` | image replaced by the virtual `/bin/ls -l` (same PID 22011, same parent); code after a successful exec never runs; failure path keeps the old image | PID / parent preserved, image replaced, no new process, failed exec keeps the program |

Additional educational examples (labelled "additional example", not journal tasks): `three-forks` (8
processes), `loop-fork` (8 processes, children keep looping), `short-circuit` (`fork() && fork() || fork()`,
5 processes), `nested` (conditional / nested forks), `variables` (independent variables and copy-on-write),
`waitpid-order`, `exit-256` (exit status is 8 bits), `sigfpe` (abnormal termination).

### Why Task 6 A and Task 6 B both have 4 processes but different trees

In A only the original parent keeps looping (each child `return`s immediately), so all three children are
**direct children** of the parent: a tree of depth 2. In B **every** process executes the second `fork()`,
so the first child forks a grandchild: depth 3. Same count (2^2 = 1 + 3 = 4), different hierarchy - switch on
*Arrange by creator* to see the creation tree.

### Orphan vs zombie

* **Zombie**: the *child* has terminated but its *parent is still alive and has not called `wait()`*. The
  child no longer executes; only its process-table entry (PID, exit status) remains, state `Z`.
* **Orphan**: the *parent* terminated while the *child is still running*. The child is re-parented to a reaper
  (init or a subreaper) and keeps running. When it later exits, the reaper reaps it at once.

## 3. Journal screenshot discrepancies (validated against the system-call semantics)

The journal's terminal screenshots do not always come from the printed source code. The simulator follows the
**source code and the real semantics**, and does not copy these differences:

| Task | Difference in the screenshot | What the simulator shows |
|---|---|---|
| 3 | only "Process ID = 21055" is visible; the second `printf` ("Parent Process ID = ...") is missing | both lines; the parent is the shell (3152 = `echo $$`) |
| 5 | "Parent is waiting for child..." twice and "Child PID = started" | each line once, as the code prints it |
| 6 | multi-line format ("Child 2 created / Child PID / Parent PID") and order 2, 1, 3; program B has no screenshot | the single-line `printf` of the code; other orders are available with Seeded / Manual (all legal) |
| 7 | "Child process started / ... has terminated (twice) / Parent process continues" - not in the code; the `perl ... ; echo $?` part is not shown | "Child terminating with exit(5)..." and "Child exited with status: 5"; `task7b` shows `echo $?` = 7 |
| 8 | messages of a different program version; New PPID = 1410 although the code comment says PID 1 | both outcomes: a subreaper (1410) or init (1); the race is explained and shown |
| 9 | different message texts; `ps` also lists a kernel thread (`[kworker/0:1H]`, state `Zs`) and the `grep` process | the code's messages; the simulated `ps` lists only the session's processes (no kernel threads, no `ps`/`grep` processes) |
| 10 | "Process execution started." / "Now executing the 'ls' command..." are not in the code; the listing contains duplicated entries | the code's messages and a controlled virtual listing of `/home/student` |

## 4. Supported C syntax (documented subset)

```
#include lines (ignored); int main() / int main(void) / void main()
types: int, pid_t, long, short, unsigned (all integers); char *s = "text"; char *args[] = {"ls", "-l", NULL};
statements: declarations, = += -= *= /= %=, ++ / --, if / else if / else, bounded for and while,
            break, continue, return, blocks { }
expressions: + - * / % ! unary -, == != < <= > >=, && || (short-circuit), ?:, casts (int) / (pid_t)
output: printf (%d %i %u %ld %x %c %s %% with width), puts, perror, fflush(stdout)
process calls: fork, getpid, getppid, sleep, wait(NULL) / wait(&status), waitpid(pid, &status, 0 | WNOHANG),
               exit, _exit, WIFEXITED, WEXITSTATUS, WIFSIGNALED, WTERMSIG, errno,
               execl, execlp (argument list ending in NULL), execv, execvp (char *args[] array)
constants: NULL, WNOHANG, EXIT_SUCCESS, EXIT_FAILURE, stdout, stderr
```

Not supported (rejected with a clear message and line / column): other functions (e.g. `system`, `malloc`),
helper functions, pointers other than `&status`, integer arrays, structs, `switch`, `do-while`, `goto`,
`#define`, floating point, signals and real file I/O. The editor validates while you type (0.7 s after the last
key) and marks the error line in red; the simulation runs again as soon as the program is valid. The
*Supported C syntax...* button shows this list.

## 5. Interpreter architecture

```
 editor text ──► Lexer ──► Compiler (recursive descent, scopes, type and argument checks)
                                 │   errors: CompileError(line, column, message)
                                 ▼
                    Program: stack bytecode (Op + source line), strings, argv arrays, variable slots
                                 │
                                 ▼
 SysLab ── State (copyable) ───────────────────────────────────────────────┐
   │       process table: Proc { pid, ppid, origPpid, state, image, pc,  │
   │         vars, init, cow, stack, loops, children, forked, wakeAt,    │
   │         waitFor, exitCode, waitStatus, lastForkRet, ... }           │
   │       ready queue, current CPU holder, simulated clock (ms), shell  │
   │       model (script, $?, foreground job), statistics, limits        │
   ├─ step(): system action (reap / wake / shell / prompt / clock jump)  │
   │          or ONE instruction of one Ready process (policy or manual) │
   ├─ events (system call log) and output chunks: append-only, per step  │
   └─ checkpoints every 16 steps + recorded decisions ─► stateAt(k): replay (step backward)
```

* **Instruction**: execution of one process runs bytecode until the next statement boundary, or until a system
  call that ends the instruction (`fork`, `wait`, `waitpid`, `sleep`, `exit`, `exec*`, `return` from main) or
  blocks the process. After such a call the process may finish the rest of the statement (e.g. the assignment
  in `pid = fork();`) but stops before the next call.
* **fork()** copies the whole `Proc` (program counter, operand stack, variables, loop counters) and pushes
  the child's PID on the parent's stack and 0 on the child's stack, so a `fork()` inside an expression
  (`fork() && fork()`) continues correctly in both processes.
* **wait()** with no terminated child blocks the caller (state Waiting, program counter left on the call);
  the call runs again when a child exits. A zombie child is reaped (state Reaped, removed from the table) and
  its encoded status written to `status`.
* **exit()** makes the process a zombie that keeps `waitStatus = (code & 0xff) << 8`, re-parents its
  children to the reaper and wakes a waiting parent.
* **exec()** resolves the path in a virtual file system (`/bin`, `/usr/bin`, PATH search only for `execlp` /
  `execvp`), generates the program image of the virtual program (in the same C subset), and replaces image,
  program counter, variables and stack; PID and parent are unchanged. A missing file returns -1 (ENOENT).
* **Determinism**: the model is pure C++17 (no threads, no Qt, no host calls). The same inputs and policy give
  byte-identical runs; step-back replays recorded decisions from the nearest checkpoint.

## 6. Execution policies (one virtual CPU)

| Policy | Rule |
|---|---|
| Parent first (default) | the running process continues until it blocks or exits; after `fork()` the parent keeps the CPU and the child joins the FIFO ready queue (Linux's usual behaviour) |
| Child first | after `fork()` the child gets the CPU, the parent goes to the front of the ready queue |
| Round robin | each process runs *quantum* instructions, then the next Ready process |
| Seeded interleaving | a reproducible pseudo-random choice among the Ready processes at every instruction (seed box) |
| Manual | you choose the process of every instruction (**Execute one instruction**) |

System actions always come first when they change state without output (a shell or init reaping a zombie,
a sleeper waking up). The shell (prompt, next terminal command) and the idle clock jump run only when no
program process is Ready - this is why, as on a real terminal, output of an orphan can appear after the prompt.
A different order of lines between policies is a **legal variation**; the *content* of each line never changes.
"Execute one instruction" at an earlier step starts a new branch; in an automatic policy the rest of the run is
then recomputed by the policy.

## 7. System call semantics and simplifications

* One instruction costs 1 ms of simulated time; `sleep(n)` blocks for n simulated seconds. When nothing can
  run, the clock **jumps** to the next wake-up (Task 9's 30 s cost one step, no real waiting).
* PIDs are allocated in increasing order from *First PID* (skipping used numbers); the shell is PID 3152,
  init is PID 1, the optional subreaper is PID 1410.
* Output is unbuffered (terminal model), so `fork()` never duplicates buffered `printf` text.
* The shell model: `./name` (foreground, the shell waits and sets `$?`), `./name &` (prints `[n] PID`),
  `echo text`, `echo $$`, `echo $?`, `ps`, `ps aux | grep X`, `sleep N`, `wait`. It reaps its jobs promptly.
* The wait status uses the Linux layout (exit code in bits 8-15, signal in bits 0-6). Signals are not
  modelled, except SIGFPE (division by zero) and SIGSEGV (array index out of range), which kill the process.
* `waitpid` with pid 0 or < -1 (process groups) behaves like -1; options: 0 or `WNOHANG`.
* Copy-on-write is conceptual: after `fork()` every variable is marked *shared*; the first write in either
  process makes it *private* (event "copy-on-write").
* Fork failure is simulated (`fork()` = -1, `errno` = EAGAIN, no child) - no real resources are exhausted.
* Virtual programs for `exec`: `ls` (options `-l`, `-a`; directories `.`, `/home/student`, `/bin`), `echo`,
  `pwd`, `date`, `whoami`, `sleep`, `true`, `false`, and the program itself (`./name`).
* The simulated `ps` shows the session's processes only (no kernel threads, no `ps`/`grep` processes).

## 8. Process and system statistics (Statistics tab)

| Counter | Definition |
|---|---|
| Total processes created | cumulative: every program process ever created, including the original program(s) started by the shell |
| Child processes created | processes created by a successful `fork()` |
| Successful / failed fork() calls | `fork()` returned a PID and 0 / returned -1 (no child) |
| Existing process entries | **now** in the process table (Ready, Running, Waiting, Sleeping or Zombie) |
| Ready / Running / Waiting / Sleeping / Zombie | current states (Running is at most 1: one virtual CPU) |
| Reaped | cumulative: zombies removed by `wait()` or by the shell / init |
| Orphan re-parenting events | children adopted by the reaper |
| Successful / failed exec() | image replaced / exec returned -1 |
| Executed instructions | instruction steps of program processes |
| Simulated elapsed time | 1 ms per instruction plus `sleep()` time |
| Output events / terminal output | `printf`/`puts`/`perror` calls / all bytes written, including the shell |
| System actions | shell commands, reaping by shell / init, wake-ups, clock jumps |

## 9. Limits and safety

Configurable in *Simulation limits* (defaults): 64 processes created, 10 000 executed instructions, 1 000
iterations per loop and process, 64 KB terminal output, 20 000 events. When a limit is reached the simulation
stops safely and the header / log explain which limit and where (e.g. a fork bomb stops at 64 processes).
All work is synchronous and bounded (a full run of 10 000 instructions takes milliseconds), so the GUI never
blocks; hiding the sub-tab (Modules menu) pauses playback and keeps the state.

## 10. GUI reference

* **Left**: Load Sample, Scenario, editor (line numbers, highlighting, one coloured marker per process at
  its next line - a square marks the process that just ran; hover the gutter for details), run settings
  (program name, terminal commands, execution policy, quantum, seed, fork failure, orphan reaper, first PID),
  *Choose the next instruction* (Ready processes, Execute one instruction, Run to End), limits.
* **Centre**: the step summary and the animated process tree. Colours *and* text labels for states; solid
  arrow = current parent, dashed arrow = creator after re-parenting; event badges (fork, exit, wait, reap,
  adopted, exec, failures). *Reaped processes* keeps reaped processes as faded ghosts; *Arrange by creator*
  switches to the creation tree; zoom with the wheel or +/-, drag to pan, double-click or *Fit* to fit.
* **Right (inspector)**: PID, current PPID, original parent, state, waiting reason, current line, program
  image, command line, fork() return value, last system call, errno, decoded exit status and encoded wait
  status, children (current and created), instructions, times; variables with their copy-on-write state;
  the generated program image after `exec`; the process's execution history.
* **Bottom**: Terminal (text coloured by the writing process), System calls (event log), Timeline (state of
  every process at every step), Process table, Statistics, Shell (read-only `ps` / `echo` on the shown step),
  Live Linux demo.

## 11. Screenshots

Saved in `docs/screenshots/syscall_lab/` (generated with
`QT_QPA_PLATFORM=offscreen OSSIM_SHOTS=<dir> ./build/gui/ossim --selftest`): `syscall_task1.png`,
`syscall_task2.png`, `syscall_task3.png`, `syscall_task4_parent_child.png`, `syscall_task5_wait.png`,
`syscall_task6a.png`, `syscall_task6b.png`, `syscall_task7.png`, `syscall_task7b.png`,
`syscall_task8_orphan.png`, `syscall_task9_zombie.png`, `syscall_task10_exec.png`, `syscall_exec_fail.png`,
`syscall_variables.png`, `syscall_short_circuit.png`, `syscall_task6b_dark.png` (dark theme).

## 12. Tests and results

* `tests/test_syslab.cpp` - **716 checks, 0 failures**: every sample runs to completion; every journal task
  (fork counts, PIDs across runs, PPID = shell, fork return values in both processes, failed fork without a
  child, sleep/wait ordering, blocked parent cannot be selected, 3 direct children vs a grandchild, encoded
  1280 vs decoded 5, `echo $?` = 7, re-parenting 21799 -> 1410 / 1, race order, zombie cannot run, `ps` shows
  Z, reaping after 30 simulated s, exec keeps the PID and replaces the image, no code after exec, failed exec);
  alternative orders (30 seeds, child first, round robin); manual vs automatic consistency; process,
  instruction, loop, output limits and a fork bomb; 15 invalid programs rejected with a line number;
  step-backward state / output / relationships equal to a fresh run for every step of 8 samples; branch after
  stepping back; virtual programs.
* GUI self-test section "syscall lab" (`--selftest`): all 28 samples, playback (Next / Prev / Run / Pause /
  Stop), inspector content, manual mode and branching, invalid source without a crash or modal dialog, fork
  bomb limit, zombie in `ps`, orphan, exec image, hiding the sub-tab pauses and keeps the state, Live Linux
  fork demo; plus the shared "samples", "modules" and layout sections.
* Console: `./build/apps/ossim_console syscall` prints the terminal of every sample.

## 13. Remaining limitations

* Only the documented C subset; no general C or C++ (by design: arbitrary code is never compiled or run).
* One virtual CPU; no real-time or priority scheduling of virtual processes; no signals except SIGFPE / SIGSEGV
  on faults; no process groups, sessions or job-control messages (`[1]+ Done`).
* No stdio buffering, file descriptors, environment variables or `argc/argv` for the user program.
* The process limit stops the simulation (real Linux would make `fork()` fail with EAGAIN; that case is
  available separately as the *Fork failure* option).
* `ps` output is simplified and contains only the session's processes.
