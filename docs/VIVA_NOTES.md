# OS-Sim viva notes

Short, plain-language notes: what each OS concept is and **exactly where our code uses it**.

---

## Part A: Concepts and where they are in the code

### 1. Process and PCB
A process is a program in execution. The OS keeps a **Process Control Block (PCB)** for each
one. In our code it is `struct PCB` in `core/pcb.h` (pid, arrival, burst, remaining, priority,
pages, state, firstRun, finish, maxRes/allocRes). The states are `enum class ProcState { New, Ready,
Running, Waiting, Terminated }`, and `stateName()` prints them in the logs.
- New → Ready: `makeReady()` in `core/scheduler.cpp` when the arrival time is reached (the engine
  logs `P2 READY arrived`).
- Ready → Running: `schedulerPick()` dispatches it.
- Running → Ready: preemption (RR quantum expiry, or a better SRTF/priority job). The engine logs `READY preempted`.
- Running → Waiting: in `core/integrated.cpp`, when a resource request is denied (`P2 WAITING for 0 1 0`).
- Waiting → Ready: when the retried request is granted (`READY resources granted`).
- Running → Terminated: remaining reaches 0 (`TERMINATED finish=30`), or the process is killed by deadlock recovery.

### 2. fork / exec / wait
`realProcessDemo()` in `engine/engine.cpp` calls `fork()` n times. Each child replaces its image
with `execlp("sleep","sleep","1",nullptr)`, and the parent reaps each child with `waitpid()` and
logs its exit code. Run it with `./build/apps/ossim_console engine samples/processes_fcfs.csv fcfs 4 --real`.

### 3. Threads
`SimulationEngine::start()` in `engine/engine.cpp` calls `pthread_create` once per process
(`procMain` → `procLoop`) and once for the clock (`clockMain` → `clockLoop`). `join()` calls
`pthread_join` on all of them. All threads share the PCB vector, which is why we need a mutex.

### 4. Mutex
`pthread_mutex_t mtx_` in `SimulationEngine` protects the PCBs, the ready queue, `currentTick_`
and the paused/stop flags. Every access is between `pthread_mutex_lock(&mtx_)` and
`pthread_mutex_unlock(&mtx_)` (clock loop, process loop, pause/resume/step/stop, snapshot).
`PipeLogger` has its own mutex for the collected log lines.

### 5. Semaphores
`sem_t runSem_[N]` (one per process) and `sem_t doneSem_`, both initialised to 0 with `sem_init`.
For every tick the clock does `sem_post(&runSem_[i])`. Process i was blocked in `sem_wait(&runSem_[i])`;
it wakes, runs exactly one tick and calls `sem_post(&doneSem_)`, while the clock waits in
`sem_wait(&doneSem_)`. This handshake means only one thread works at a time, so the log order is
always the same. `sem_destroy` runs in the destructor.

### 6. Condition variables
`pthread_cond_t cond_` is used for **pause/resume/step**. The clock thread loops
`while (paused_ && stepBudget_ == 0 && !stopRequested_) pthread_cond_wait(&cond_, &mtx_);`.
`resume()` and `step()` change the flag and call `pthread_cond_broadcast`. The delay between ticks
uses `pthread_cond_timedwait`, so Stop or Step wake it immediately instead of waiting out a sleep.

### 7. IPC with a pipe
`PipeLogger` in `engine/logger.cpp` creates a `pipe()`. Threads call `logWrite()`, which does one
`write()` per line. A line is shorter than `PIPE_BUF`, so the write is atomic and lines never mix.
The read end is set to `O_NONBLOCK` with `fcntl`. The clock thread (the single dispatcher) calls
`drainLog()` after every tick, splits the bytes into lines and passes them to the observer. In the
GUI, `EngineBridge` turns them into Qt signals.

### 8. CPU scheduling
`core/scheduler.cpp`. One tick-based simulator, `runScheduler()`, handles all eight algorithms. Each
tick it admits arrivals, asks `schedulerPick()` who runs, runs one tick and appends it to the Gantt
timeline. `better()` holds the selection key: arrival for FCFS, remaining time for SJF/SRTF, the
priority number for Priority. Ties go to earlier arrival, then lower pid.
- Non-preemptive (FCFS, SJF, Priority NP): the running process keeps the CPU until it finishes.
- Preemptive (SRTF, Priority P): every tick the running process competes again.
- RR: after `quantum` ticks the process goes to the back of the queue, behind processes that arrive at that tick.
- **LJF** (Longest Job First, non-preemptive): the longest burst among the ready processes runs to the
  end. In `better()` the key is `-burst`, so the same "smaller key wins" code picks the longest.
- **LRTF** (Longest Remaining Time First, preemptive): every tick `schedulerPick()` checks whether a ready
  process has **strictly** more remaining time than the running one; only then it preempts. On a tie
  the running process continues (avoids a needless context switch); with a free CPU ties go to the
  earlier arrival, then the lower pid. LJF / LRTF are the mirror images of SJF / SRTF: they favour long
  jobs, give poor average waiting times and can starve short jobs (sample "Starvation of a short job
  under LJF": P2 waits 26 ticks). LRTF switches very often (16 switches on processes_srtf.csv).

### 9. Paging and page tables
`FrameAllocator::allocateEqual()` (`core/memory.cpp`) divides the physical frames equally between
processes. `buildPageTable()` gives each page a frame number and a valid bit: valid means the page
is in memory, invalid means it is on disk and touching it causes a page fault. The Memory tab's
"Page table" panel shows this.

### 10. Page replacement
`FramePool` in `core/memory.cpp`: `access()` returns hit or fault. On a fault with no empty frame,
`chooseVictim()` picks:
- **FIFO**: the page loaded earliest (`loaded_`);
- **LRU**: the page whose last use is oldest (`lastUse_`);
- **Optimal**: the page whose next use is furthest away, or never.

Ties go to the earliest-loaded page.

### 11. Deadlock avoidance: Banker's algorithm
`bankersSafety()` in `core/deadlock.cpp` computes Need = Max − Allocation and Work = Available,
then repeatedly finds a process with Need ≤ Work, "runs" it and adds its Allocation to Work. If
every process can finish, the state is safe and the order is the safe sequence (`P1, P3, P4, P0, P2`).
`bankersRequest()` checks request ≤ Need and request ≤ Available, pretends to allocate, runs the
safety check and rolls back if the state would be unsafe.

### 12. Deadlock detection
`detectDeadlock()` is the same idea, but it uses the **current Request** matrix instead of Need.
Whoever cannot finish is deadlocked. `buildRag()` builds the resource-allocation graph and finds a
cycle with DFS (`RagView` draws it).

### 13. Deadlock recovery
`recoverByTermination()` kills the deadlocked process holding the fewest resources (tie → lowest
pid), gives its resources back to Available, and runs detection again until no deadlock remains.

### 14. Integrated run
`runIntegrated()` in `core/integrated.cpp` reuses `schedulerPick()`, `FramePool`, `bankersRequest()`,
`detectDeadlock()` and `recoverByTermination()` in one tick loop. With Banker's ON our sample never
deadlocks. With it OFF, P1 holds A and wants B while P2 holds B and wants A. The deadlock is
detected at t=9 and P1 is killed.

### 15. Why `core/` has no threads, and why the GUI never touches threads
`core/` is pure, deterministic C++: the same input always gives the same numbers, so we can test it
against the textbook values. The engine only *replays* the result with real threads to demonstrate
the primitives. Qt widgets may only be used from the GUI thread, so the engine's callback just emits
a signal. Qt delivers it through a **queued connection** to the GUI thread (`gui/EngineBridge.cpp`).

### 16. Process synchronization tab (race, Peterson, mutex, semaphores, producer-consumer, monitor)
- **Step model** (`core/sync.cpp`, `SyncSim::step()`): every process runs a program of pseudocode lines,
  and one step executes exactly one line of one process. You can pick the process yourself (the
  **Step** button on its card, `SyncTab::stepProcess()`), so you can build any interleaving.
- **Race condition**: `counter++` is three lines: `reg = counter` (READ), `reg = reg + 1` (MODIFY),
  `counter = reg` (WRITE). P0 READ, P1 READ, P0 MODIFY, P0 WRITE, P1 MODIFY, P1 WRITE gives counter 1
  instead of 2: one **lost update**. Two processes between READ and WRITE at once = a critical-section
  violation (`enterCS()` counts it). We never use an unsynchronized C++ variable for this: the race is
  in the interleaving. The real demo (`raceBody()` in `engine/sync_demo.cpp`) uses an atomic load and a
  separate atomic store, so it is well-defined C++ and still loses updates.
- **Peterson** (exact lecture variant, 2 processes): `other = 1 - process; interested[process] = true;
  turn = process; while (interested[other] && turn == process);` ... `interested[process] = false;`.
  Whoever writes `turn` last waits. The busy-wait lane and the orange cards show spinning. The real
  version (`petersonBody()`) needs `std::atomic` with sequentially consistent order, because a
  normal compiler/CPU may reorder the stores and loads.
- **Mutex** (`Op::Lock/Unlock`): owner + waiting queue; the waiter sleeps (blocked, no CPU). The
  simulation hands the lock to the first waiter (FIFO); a real `pthread_mutex` gives no such promise.
- **Semaphores** (`Op::SemWait/SemSignal`): `wait` decrements or sleeps, `signal` wakes one sleeper or
  increments. Binary S = 1 works like a lock; counting S = k lets k processes use k instances.
  Real: `sem_init`, `sem_wait`, `sem_post`, `sem_destroy` (`semBody()`).
- **Producer-consumer**: `empty = N`, `full = 0`, `mutex = 1`. The producer blocks on `wait(empty)`
  when no slot is free; the consumer blocks on `wait(full)` when there is no item. The buffer can never
  overflow or underflow (checked in every test).
- **Monitor**: the buffer lives inside the monitor; `insert` / `remove` hold the monitor lock. If the
  condition is false the process calls `notFull.wait()` / `notEmpty.wait()`, which releases the lock and
  sleeps. `signal` moves one sleeper to the entry queue (Mesa / pthreads), so it must re-check with
  `while`. Real: `pthread_mutex` + `pthread_cond_wait/signal` (`monitorInsert()`, `monitorRemove()`).
- **GUI rule**: the animation is a `QTimer` that calls `stepAuto()` once per tick (no blocking).
  The real demo runs on a `std::thread` (`SyncBridge`), its lines arrive through queued signals,
  and **Stop** calls `cancel()`, which posts the semaphores / broadcasts the condition variables so
  every blocked thread wakes up and can be joined.

---

## Part B: 25 likely viva questions

1. **What is the difference between a process and a thread?**
   A process has its own address space and resources. Threads are units of execution inside one
   process that share its memory. Our simulated processes are threads, so they share the PCB
   vector, which is why a mutex is needed.

2. **Why did you use `pthread_join`?**
   To wait until every thread has really finished before we destroy the semaphores, the mutex and
   the condition variable. Destroying them while a thread still uses them is undefined behaviour,
   and not joining would leak thread resources.

3. **Semaphore vs mutex?**
   A mutex is a lock with an owner: the thread that locks it must unlock it, and it gives mutual
   exclusion. A semaphore is a counter that any thread can post or wait on, so it is used for
   *signalling and ordering*. We use the mutex to protect shared data and the semaphores for the
   clock → process → clock handshake.

4. **Why do you need a condition variable if you already have semaphores?**
   To wait for a *condition* (not paused, or a step is allowed, or a stop is requested) while
   holding the mutex. `pthread_cond_wait` releases the mutex and sleeps atomically, so no wake-up
   is lost. Pause/resume is a condition, not a counter.

5. **Why is `pthread_cond_wait` inside a `while` loop and not an `if`?**
   Because of spurious wake-ups, and because the condition may have changed again before the thread
   runs. The loop re-checks the condition.

6. **How do you make the engine deterministic if threads run concurrently?**
   The handshake `sem_post(runSem[i])` → process runs one tick → `sem_post(doneSem)` → clock continues
   lets only one thread do work at any moment, and the order comes from the timeline computed by
   `core/`. We ran it 20 times and the logs were byte-identical.

7. **What is a race condition, and how did you check for them?**
   Two threads access shared data without synchronisation and at least one of them writes, so the
   result depends on timing. We protect all shared state with the mutex and built the tests with
   ThreadSanitizer (`-DSANITIZE=thread`), which reported nothing.

8. **How does the pipe IPC work? Why are the lines never mixed?**
   `pipe()` gives a read fd and a write fd. Each thread writes a whole line with a single `write()`.
   POSIX guarantees writes of at most `PIPE_BUF` bytes are atomic. The dispatcher reads with
   `O_NONBLOCK`, so it never blocks when the pipe is empty.

9. **What do `fork`, `exec` and `wait` do in your demo?**
   `fork()` duplicates the process. In the child, `execlp("sleep",...)` replaces the program image.
   The parent calls `waitpid()` to collect each child's exit status, which prevents zombies.

10. **Preemptive vs non-preemptive scheduling?**
    Non-preemptive: a process keeps the CPU until it finishes or blocks (FCFS, SJF, Priority NP).
    Preemptive: the OS can take the CPU away (SRTF when a shorter job arrives, Priority P, RR when
    the quantum expires).

11. **Why is SJF/SRTF optimal for average waiting time, and why isn't it used directly?**
    Running short jobs first minimises the total waiting time (SRTF gave 6.5 versus 8.75 for FCFS).
    But the burst length is not known in advance; real systems predict it, for example with an
    exponential average.

12. **What is the convoy effect?**
    In FCFS, short processes wait behind a long one: P1 = 24 makes P2 and P3 wait, so the average WT is 17.

13. **How does the time quantum affect Round Robin?**
    A very large quantum makes RR behave like FCFS. A very small one causes many context switches
    (overhead). RR gives good response time; in our comparison RR had the most context switches (7).

14. **What is starvation, and which of your algorithms can starve?**
    A ready process waits indefinitely. Priority scheduling (low-priority processes), SJF/SRTF
    (long jobs) and LJF/LRTF (short jobs) can starve. The fix is **aging**: increase the priority of a process the longer it waits.

15. **Define waiting, turnaround and response time.**
    Turnaround = completion − arrival. Waiting = turnaround − burst. Response = first time on the
    CPU − arrival. See `runScheduler()`.

16. **What is a page fault?**
    A reference to a page that is not in a frame (valid bit = 0). The OS must load it from disk,
    evicting a victim if memory is full. In the Memory tab these cells are red.

17. **What is Belady's anomaly?**
    With FIFO, adding frames can *increase* the number of faults: 1,2,3,4,1,2,5,1,2,3,4,5 gives 9
    faults with 3 frames and 10 with 4. LRU and Optimal are stack algorithms and never show it.

18. **Why can't Optimal be implemented in a real OS?**
    It needs to know the future reference string. It is used as a benchmark (a lower bound): 9
    faults versus LRU 12 and FIFO 15.

19. **How is LRU implemented in your code, and how do real systems approximate it?**
    We store a logical "last used" time for each frame and evict the smallest. Real hardware uses
    reference bits and approximations such as the clock / second-chance algorithm.

20. **What are the four necessary conditions for deadlock?**
    Mutual exclusion, hold and wait, no preemption, and circular wait. All four must hold at once.

21. **Safe state vs unsafe state vs deadlock?**
    Safe: there is an order in which all processes can finish. Unsafe: no such order is guaranteed,
    so a deadlock *may* happen. Deadlock: processes are actually blocked forever. Every deadlocked
    state is unsafe, but not every unsafe state is a deadlock.

22. **Avoidance vs detection: what is the trade-off?**
    Avoidance (Banker's) checks every request and refuses unsafe ones. It needs the maximum claims
    in advance and makes processes wait: P2 waited from t=3 to t=19 in our integrated run. Detection
    lets requests through and periodically looks for deadlocks, then has to recover, which costs
    killed work (P1 was killed).

23. **Does a cycle in the resource-allocation graph always mean deadlock?**
    Only for single-instance resources. With several instances a cycle is necessary but not
    sufficient, so our detection algorithm, not the cycle, decides who is deadlocked. After recovery
    a cycle P2 → C → P2 is still drawn, but there is no deadlock.

24. **How do you choose the victim during recovery? What are the alternatives?**
    The deadlocked process with the lowest total allocation (cheapest to kill), tie → lowest pid,
    and we repeat detection after each kill. Alternatives: kill all deadlocked processes, preempt
    resources and roll back, or use priority or the amount of work done as the cost.

25. **Why did you keep algorithms out of the GUI and out of the threads?**
    Separation of concerns. `core/` is pure and unit-tested against textbook numbers, the engine
    only demonstrates synchronisation, and the GUI only displays. Worker threads never touch Qt
    widgets (that is not allowed); `EngineBridge` sends events with queued signals.

---

## Part C: Process synchronization questions

26. **What is a race condition? Show one with the simulator.**
    The result depends on the order in which processes run. Race condition > *Lost update*: both
    processes read 0 before either writes, so the counter ends at 1 instead of 2.

27. **What is a critical section, and what three properties must a solution have?**
    The code that touches shared data. A solution needs mutual exclusion (one process inside), progress
    (if nobody is inside, a process that wants to enter is not blocked forever by processes that are
    not interested) and bounded waiting (a limit on how often others enter before a waiting process).

28. **Why does Peterson's solution guarantee mutual exclusion?**
    Both inside would need each to see `turn` set to the other process, but `turn` has one value. The
    process that wrote `turn` last waits. `test_sync` checks this in all 1211 reachable states.

29. **Why does Peterson need `std::atomic` / sequential consistency on real hardware?**
    Compilers and CPUs may reorder an ordinary store (`interested[i] = true`) after a later load
    (`interested[other]`). Then both processes can see the other as not interested and both enter.
    seq_cst atomics forbid that reordering.

30. **Busy waiting vs blocking?**
    Peterson spins in its while loop and uses the CPU (busy-wait steps). A mutex or a semaphore puts
    the waiter to sleep in a queue (blocked steps) and wakes it later: no CPU is wasted, but sleeping
    and waking cost a context switch. Spinning is fine only for very short waits on multiple CPUs.

31. **Is the FIFO order you show guaranteed by POSIX?**
    No. The simulation uses FIFO so that it is deterministic. POSIX mutexes and semaphores give mutual
    exclusion but do not specify which waiter wakes first, so bounded waiting is not guaranteed.

32. **Binary semaphore vs counting semaphore?**
    A binary semaphore has values 0 and 1 (mutual exclusion or signalling). A counting semaphore starts
    at the number of identical resources; with S = 2, at most 2 processes use a printer at once.

33. **In producer-consumer, why `wait(empty)` before `wait(mutex)`?**
    If a producer took the mutex first and then slept on `empty` (buffer full), no consumer could get
    the mutex to remove an item: a deadlock.

34. **Why `while` and not `if` around `cond.wait()`?**
    With Mesa / pthread semantics the signaller keeps the lock, and the woken process re-enters later.
    By then another process may have changed the state (and spurious wake-ups are allowed), so the
    condition must be checked again.

35. **What does a monitor add compared with semaphores?**
    Encapsulation: the shared data can only be reached through the monitor's procedures, which always
    run with the lock held, so a forgotten `signal(mutex)` cannot happen. Condition variables handle
    waiting for a state.

36. **One run of the unsynchronized program gave the right answer. Is it correct?**
    No. A test run can only show the presence of a bug. The Comparison page lists the theoretical
    guarantee separately from what one run observed.

37. **How do you stop a real demo whose threads are blocked?**
    `SyncDemoRunner::cancel()` sets a flag and posts the semaphores / broadcasts the condition
    variables. A woken thread sees the flag, passes the wake-up on and exits, and `run()` joins them all.

---

## Part D: Phase 2 modules (see `docs/PHASE2_MODULES.md` for the demonstration order)

**How the code is organised.** Each module has a pure model in `core/` (`disk`, `procmgmt`, `ipc`, `memadv`,
`iomodel`, `threads`) that returns a whole trace; the GUI tab plays the trace with `PlaybackBar` and animates the
difference between two snapshots. Real system calls only happen in `apps/ossim_helper.cpp`, started by `NativeRunner`
with `QProcess`, because calling `fork()` in a multithreaded Qt program is unsafe.

38. **Why is C-SCAN's wrap distance counted?** The head physically travels back across the disk; our convention
    counts it (382 for the reference queue). Some books do not - then C-SCAN would be 183.

39. **SCAN vs LOOK?** SCAN goes to the end of the disk before reversing (199 here, nothing serviced there); LOOK
    reverses at the last request in that direction, so it never travels further (299 vs 331).

40. **Why can SSTF starve a request?** It always takes the nearest one; requests far away can wait as long as new
    near requests keep arriving.

41. **Why must Waiting -> Running be impossible?** I/O completion only makes the process eligible; the dispatcher
    decides who gets the CPU, so it goes Waiting -> Ready -> (dispatch) Running. `completeIO()` enforces it.

42. **What does a context switch save?** The CPU state (program counter, registers) into the old process's PCB and
    loads the new one from its PCB. Our register values are modelled, not real.

43. **Zombie vs orphan?** A zombie has exited but its parent has not called wait() (state Z in /proc). An orphan is
    still running but its parent has exited; it is re-parented (to a subreaper such as our helper, or to init).

44. **What does exec change?** The program image (code, data, stack); the PID stays the same - the live demo shows
    the same PID before and after `execl`.

45. **Shared memory vs message passing?** Shared memory maps the same pages into both processes (fast, no copy,
    but needs synchronization); message passing copies each message through the kernel and synchronizes by itself.

46. **When does read() on a pipe return 0?** Only when the pipe is empty AND every write end is closed. An empty pipe
    with an open writer blocks instead - so every process must close the ends it does not use.

47. **Internal vs external fragmentation?** Internal: unused space inside an allocated partition (fixed partitions).
    External: enough free memory in total but no single hole is large enough (426 with First / Worst Fit).

48. **Translate 2500 with 1 KiB pages and page 2 in frame 5.** page = 2500 / 1024 = 2, offset = 452,
    physical = 5 x 1024 + 452 = 5572.

49. **Page fault vs invalid page?** A page fault is a VALID page that is not in memory (the OS loads it and restarts
    the instruction); an invalid page is not part of the process (illegal access, the process is stopped).

50. **What is thrashing and how is it seen here?** Fewer frames than the working set: almost every reference
    faults (cyclic 0-3 with 3 frames: 20 of 20). In the multiprogramming model utilisation collapses once the
    frames per process drop below the working set.

51. **Is DMA always faster?** No. It costs setup and a completion interrupt; for one unit those are more than one
    ISR + copy (5 vs 2 ticks). Its benefit is for bulk transfers, where the CPU stays free (94 vs 1 useful ticks).

52. **Polling vs interrupts?** Polling wastes CPU on status checks when the device is slow; interrupts let the CPU
    work until the device signals, at the cost of an ISR per event.

53. **Why does Many-to-One not use several cores?** All user threads share one kernel context, which the kernel
    can schedule on only one core at a time; a blocking call blocks that context and so the whole process.

54. **Concurrency vs parallelism?** Concurrency = threads make progress in overlapping time (interleaved on one
    core, 12 ticks); parallelism = they really run at the same time on several cores (4 ticks).

55. **How does Linux map pthreads?** One-to-one: each pthread is a kernel task with its own TID. Our Many-to-One and
    Many-to-Many views are teaching models only.


## Part E: Phase 3 modules (see `docs/PHASE3_MODULES.md` for the demonstration path)

**How the code is organised.** Pure models in `core/` (`vfs`, `heap`, `sysmon`, `jobctl`, `rtsched`, `mlq`, extended
`sync`); the GUI only displays them. Live parts are separated: `engine/sysmon_native.cpp` reads `/proc` (read-only) on
a worker thread, and `apps/ossim_helper.cpp` performs real system calls on its own files and children only.

56. **Inode vs directory entry?** The inode holds metadata and the block list; a directory entry is just a name that
    points to an inode. Hard links are two names for one inode, so the link count is 2 (`/pub/readme.txt`).

57. **Why can a file survive `unlink`?** The data is freed only when the link count AND the open references are 0. In
    the Recovery Lab preset 5 both names are removed but a process still has it open; `close` releases it.

58. **Why can bob not read a public 644 file in `/home/alice`?** Path resolution needs x (search) on every directory;
    `/home/alice` is 700, so the lookup fails before the file's bits are even checked.

59. **Owner `---`, group `rwx`: can the owner read?** No. Exactly one class applies - the owner class - classes are
    not OR-ed.

60. **Who may delete a read-only file?** Anyone with w and x on the PARENT directory; the file's own mode is
    irrelevant for removing a name (no sticky bit in this model).

61. **Contiguous vs linked vs indexed?** Contiguous: direct access, external fragmentation (fails with 27 free
    blocks). Linked: no fragmentation, but k+1 reads to reach block k and pointer bytes in every block. Indexed: direct
    access with one extra index read; one index block limits the file size (16 pointers with 64-byte blocks).

62. **When is a deleted file recoverable?** While its blocks have not been reallocated. We prove it with the block
    generation; a reused block is overwritten even if it is free again. A signature alone does not prove integrity.

63. **Heap vs OS memory allocation?** The heap allocator manages bytes inside memory the process already owns (our
    arena); the OS-level pages show how the kernel gives memory to processes (partitions, pages, segments).

64. **Why headers and padding?** Every block needs metadata (size, state, free-list link) and alignment; both are
    overhead, not usable payload. A remainder smaller than the minimum block is not split off (becomes padding).

65. **First vs Best vs Worst Fit?** First takes the first hole that fits (fast), Best the smallest (leaves tiny holes),
    Worst the largest (keeps big remainders). Preset 2 shows the three choices for the same request.

66. **Buddy allocator?** Sizes are powers of two; a block is split in halves until it fits; the buddy of a block at
    offset o with size s is at o XOR s; free buddies merge. Fast merging, but internal fragmentation.

67. **Why does process CPU % exceed 100 %?** It is measured against ONE core; a process with three busy threads
    can use 300 % of one core. Divide by the number of CPUs for the machine share.

68. **Why can RSS values not be summed?** Shared pages (libraries, shared memory) are counted in every process that
    maps them.

69. **Why does the first sample say "warming up"?** CPU % and rates are deltas between two timestamped samples.

70. **Job id vs PID vs PGID?** The job id is the shell's number (%1); the PID is the kernel's id; the PGID groups all
    processes of one job so one signal (Ctrl-Z) reaches the whole pipeline.

71. **Stopped vs sleeping vs background?** Stopped = paused by a signal (SIGTSTP / SIGSTOP); sleeping = waiting for an
    event; a background job runs normally unless it reads the terminal (SIGTTIN stops it).

72. **RM vs EDF?** RM: fixed priority by period (shorter = higher); EDF: dynamic priority by absolute deadline. In
    A(2,5) B(4,7) RM misses at t = 7, EDF does not (U = 34/35 <= 1).

73. **Is RM's bound necessary?** No, only sufficient: U <= n(2^(1/n)-1) guarantees RM; above it RM may still
    succeed. EDF's U <= 1 is exact for implicit deadlines under the stated assumptions.

74. **MLQ vs MLFQ?** MLQ keeps each process in a fixed queue; MLFQ moves processes: a full quantum means CPU-bound,
    so it is demoted; the priority boost prevents starvation.

75. **Why can the naive dining philosophers deadlock?** All four conditions hold, including the circular wait when
    everyone holds the left chopstick. Taking chopsticks in a different order for odd philosophers breaks the cycle.

76. **Why can a writer starve in readers-writers?** With readers' preference new readers enter while others read;
    read_count never reaches 0, so rw_mutex is never released for the writer.

77. **How do LJF and LRTF differ from SJF and SRTF?** Same structure, opposite key: SJF / SRTF choose the
    SHORTEST (remaining) time, LJF / LRTF the LONGEST. LJF is non-preemptive like SJF; LRTF is preemptive
    like SRTF. SJF / SRTF minimise average waiting time; LJF / LRTF maximise it, and starve short jobs.
    In the code only `better()` (key `-burst` / `-remaining`) and one preemption rule in `schedulerPick()` differ.

78. **Why does LRTF keep the running process on a tie?** Switching to another process with the SAME remaining
    time gains nothing and costs a context switch. So LRTF preempts only for a strictly longer remaining
    time; ties among waiting processes (CPU free) go to the earlier arrival, then the lower pid.

79. **Why does LRTF cause so many context switches?** When the running process has run one tick, another
    process often has one tick more remaining, so it takes over; the processes leapfrog each other tick by
    tick until all remaining times are equal, and then all finish close together at the end.

80. **Why did you append LJF and LRTF at the end of the enum?** So the old values (FCFS = 0 ... PRIORITY_P = 5)
    do not change; the display order comes from `allAlgos()`, and combo boxes store the enum value, never the index.

81. **How does the Load Sample button work?** Every sample is one `SampleDef` in `gui/SampleRegistry` (id, name,
    description, module, category, mode, parameters, loader). The loaders call the module's existing code
    (`loadPreset`, `loadCsv`, `loadFile`, core preset lists), so no workload is duplicated. Loading only fills
    the inputs; a guard first stops / pauses a running simulation. The sample files are also compiled into the
    program as Qt resources, so they work from any directory.

## Part F: System Call Laboratory (Lab Journal 06; guide: `docs/SYSCALL_LAB.md`)

**How the code is organised.** `core/syslab.cpp` is a small compiler and interpreter: the lexer and the
recursive-descent `Compiler` turn the journal's C program into stack bytecode with source lines (`Program`);
`SysLab` runs it with virtual processes (`Proc`) in a process table (`State`). One step is one instruction of one
process (`doUser`) or one system action (`doSystem`: shell command, reaping by the shell / init, wake-up, idle clock
jump). Everything is deterministic and replayable (`stateAt()` = checkpoint + replay), so Prev really restores the
model. The GUI (`gui/SyscallLabTab.cpp`, `gui/SyscallViews.cpp`) only displays snapshots. Real system calls happen
only in the Live Linux demo tab (`apps/ossim_helper.cpp`), never with the editor's code.

**How each concept is used in this code.**
- *fork()*: `Builtin::Fork` copies the whole `Proc` (program counter, operand stack, variables, loop counters), gives
  the child a new PID and pushes 0 on the child's stack and the child's PID on the parent's stack.
- *getpid() / getppid()*: read `pid` / the **current** `ppid` from the simulated process table.
- *wait()*: `Builtin::Wait` reaps a zombie child (`Exec::reap`) or blocks the caller (state Waiting, PC stays on
  the call); `Exec::terminate` of a child makes the waiting parent Ready again.
- *sleep()*: state Sleeping with `wakeAt`; when nobody can run, `Sys::Clock` jumps the clock (no real waiting).
- *exit()*: `Exec::terminate` keeps `(code & 0xff) << 8` (zombie), re-parents the children, wakes the parent.
- *orphan*: `terminate` sets each child's `ppid` to the reaper (1 or subreaper 1410); `origPpid` keeps the creator.
- *zombie*: a terminated process whose parent has not waited; it never executes (`runnable()` is false).
- *exec()*: `Builtin::Exec*` resolves a virtual path, compiles the virtual program (e.g. `/bin/ls -l`) and replaces
  image, PC, variables and stack; PID and parent stay; on failure it returns -1 (ENOENT) and the old code continues.

82. **What does fork() return, and to whom?** -1 to the caller on failure (no child), 0 in the child, the child's
    PID in the parent. In the simulator both values are pushed on the two copies of the operand stack, so
    `pid = fork()` stores different values in the two processes.

83. **Why does Task 1 print "After fork()" twice but "Before fork()" once?** The child is a copy that starts at the
    instruction after `fork()`; the first `printf` ran before the copy existed.

84. **Task 6 A and B both have 4 processes. What is different?** In A the children `return` at once, so only the
    parent loops: 3 direct children. In B both processes run the second `fork()`: 2 children and 1 grandchild.

85. **How many processes does `fork(); fork(); fork();` create?** 2^3 = 8 in total (7 children). And
    `fork() && fork() || fork()`? 5, because `&&` / `||` evaluate the right side only when needed.

86. **What is a zombie and how is it removed?** A child that has terminated but whose parent has not called
    `wait()`. Only its process-table entry (PID, exit status) remains, state `Z` in `ps`. The parent's `wait()` (or,
    after the parent dies, init) reaps it.

87. **What is an orphan?** A child whose parent terminated first. Linux re-parents it to init (PID 1) or to the
    nearest subreaper - that is why the journal screenshot shows 1410 (systemd --user), not 1.

88. **Why can the orphan program print the reaper's PID even in its "Original PPID" line?** Race condition: if the
    parent runs first and exits before the child's first `getppid()`, the child is already adopted. Sample
    `task8-race` shows it; `task8-sync` (parent sleeps 1 s) removes the race.

89. **status vs WEXITSTATUS(status)?** `wait(&status)` stores an encoded value: exit code in bits 8-15, signal in bits
    0-6. `exit(5)` gives status 1280 (0x0500); `WIFEXITED` checks the low 7 bits are 0, `WEXITSTATUS` = (1280 >> 8) &
    0xff = 5. Only 8 bits survive: `exit(256)` is seen as 0.

90. **What does exec() change and what stays?** It replaces code, data, stack and the program counter (the program
    image). PID, parent, and (in Linux) open files stay. No new process is created; the call returns only on failure,
    so code after a successful exec never runs.

91. **Why does the parent's message come last in Task 5?** `wait(NULL)` blocks the parent (Waiting) until the child
    terminates; the parent cannot execute the next statement before that.

92. **Why can the shell prompt appear before an orphan's output?** The shell waits only for its own child (the
    original program). When that exits, the shell reaps it and prints the prompt; the adopted child writes later.

93. **Is the order of parent and child output fixed?** No. After fork both are Ready and the scheduler decides. Try
    Child first, Round robin, Seeded and Manual: the lines change order, their content never does.

94. **Why does sleep(30) not take 30 seconds?** Simulated time: when no process can run, the clock jumps to the next
    wake-up time. The GUI never blocks.

95. **Is the user's C code really executed?** No. It is compiled into the simulator's own bytecode and interpreted
    with virtual processes; only a documented subset is accepted. The Live Linux tab runs predefined helper programs.
