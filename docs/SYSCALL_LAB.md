# System Call Laboratory (Processes > System Call Laboratory)

An animation-focused process simulator. Choose one of **six simulations** and press **Run**: the process tree in the
middle shows processes being created, waiting, terminating, becoming zombies, being reaped and being adopted.
Everything is **simulated** - processes and PIDs are virtual, nothing runs natively.

## 1. The six simulations

| Button | What you see | Key moment |
|---|---|---|
| **Parent & Child Process** | parent 4100 calls `fork()`; child 4101 grows out of it; both print with their own `fork()` return value (4101 in the parent, 0 in the child); they run alternately (one instruction each) | the child's PPID is 4100; each process takes its own `if` branch |
| **Process Synchronization** | the parent calls `wait(NULL)` and turns orange (**Waiting**); the child runs, sleeps 2 simulated seconds, exits; the parent becomes Ready and prints its last line | the parent cannot continue until the child has terminated and been collected |
| **Multiple Child Processes** | one `fork()` per loop iteration; every child has a unique PID and PPID 4100, prints and exits; the parent collects them one by one | **Direct children** box (1-8, default 3) |
| **Process Termination** | the child calls `exit(5)`, becomes a zombie holding exit status 5; the parent's `wait(&status)` collects it and prints `WEXITSTATUS(status)` = 5 | Exit status 5 in the details panel |
| **Zombie Process** | the child exits while the parent sleeps without calling `wait()`: the child turns purple (**Zombie**), keeps its entry but never runs; after 5 simulated seconds the parent's `wait()` reaps it | a zombie cannot execute; reaping removes it |
| **Orphan Process** | the parent exits first; the child is **adopted by init (PID 1)**: its arrow moves to init, a dashed arc still shows its creator, `getppid()` changes 4100 -> 1, and it keeps running | PPID change and the adoption badge |

Selecting a button prepares the simulation at step 0; nothing else has to be set.

## 2. Layout

* **Left:** the six simulation buttons, a short explanation of the selected concept, and the *Direct children* box
  (only for Multiple Child Processes).
* **Centre (main view):** the animated process tree - nodes coloured **and labelled** by state (Running, Ready,
  Waiting, Sleeping, Zombie, Reaped), solid arrow = current parent, dashed arc = original creator after adoption,
  badges for fork, wait, exit, reap and adoption; new children grow out of their parent and moves are animated.
  Zoom with the wheel or `+` / `-`, drag to pan, `Fit` or double-click to fit. Above it: the current step.
* **Right:** the selected process (click a node): process, PID, PPID, state, current operation, exit status.
* **Bottom:** *Event log* (one line per step), *Terminal* (the simulated output, coloured by process) and *C code
  (read-only)* - the short program of the simulation with one marker per live process.
* **Playback:** Run, Pause / Resume, Previous, Next, Reset and the speed slider (animation speed only).

## 3. How it works

Each simulation is a short generated C program (`syslab::simModeConfig()` in `core/syslab_samples.cpp`) run by the
deterministic interpreter in `core/syslab.cpp`:

```
 simModeConfig(mode) -> C source -> Compiler -> bytecode -> SysLab (virtual processes, process table,
                                                                    fork / wait / sleep / exit handlers,
                                                                    shell + init model, simulated clock)
 GUI: SysLab::stateAt(step) -> tree, details, log, terminal   (Previous = exact replay of an earlier state)
```

* `fork()` copies the whole process (program counter, variables, stack) and returns 0 in the child and the child's
  PID in the parent.
* `wait()` blocks the caller (Waiting) until a child terminates, then reaps the zombie (removed from the table).
* `exit(n)` turns the process into a zombie that keeps `n` until its parent waits; its children are adopted by init.
* `sleep(n)` uses simulated time; when nothing can run the clock jumps (no real waiting).
* The shell (bash, PID 3152) starts the program and reaps it; init is PID 1.
* Each simulation uses a fixed order: Parent & Child alternates one instruction per process (independent
  execution); the others run the parent first until it blocks.

The interpreter supports a documented C subset (see `syslab::supportedSyntaxText()`); it is not exposed as an editor
in the GUI. Its larger backend (the Lab Journal 06 programs, exec, waitpid, policies, limits) remains available and
tested through `ossim_console syscall all` and `tests/test_syslab.cpp`.

## 4. Integration

* Sub-tab of **Processes** (ModuleManager id `processes.syscalls`); hiding it pauses playback and keeps the state.
* The six simulations are registered in the central sample registry (category *Simulations*), so they also appear in
  `File > Load Built-in Sample`. The six buttons load through the registry; the page has no separate *Load Sample*
  button, so there is no duplicate selector.
* Export (`File > Export report...`) contains a "System call laboratory" section with the current simulation.

## 5. Console

```
./build/apps/ossim_console syscall                 # the six simulations (terminal + statistics)
./build/apps/ossim_console syscall orphan --events # one simulation with its event log
./build/apps/ossim_console syscall all             # backend: every Lab Journal 06 program
```

## 6. Tests

* `tests/test_syslab.cpp`: the six modes (each finishes, both fork values, the parent Waiting while the child exists
  and resuming last, 1 / 3 / 5 / 8 children with unique PIDs all reaped, exit status 5 = encoded 1280, the zombie
  cannot run and is reaped by its parent, the orphan's PPID 4100 -> 1 and it keeps running), plus the interpreter
  backend (fork / wait / exec semantics, policies, limits, invalid programs, step-back replay).
* GUI self-test section "syscall lab": exactly six buttons and six registered samples, every mode prepared at step 0
  and run to the end, one check per mode, Previous restores the state, Run / Pause, hiding pauses and keeps the state.

## 7. Screenshots

`docs/screenshots/syscall_lab/`: `syscall_parent_child.png`, `syscall_synchronization.png`,
`syscall_multiple_children.png`, `syscall_termination.png`, `syscall_zombie.png`, `syscall_orphan.png`,
`syscall_orphan_dark.png`.

## 8. Limitations

One virtual CPU; fixed programs per simulation; no signals; output is unbuffered; PIDs are simulated.
