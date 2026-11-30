# Phase 3 screenshots

Generated offscreen with `OSSIM_SHOTS=<dir> QT_QPA_PLATFORM=offscreen ./gui/ossim --selftest` (state after the
self-test step named in the file) and `--layout-report 1366x768` (`layout_1366x768_*`, default state of each page).

| File | Shows |
|---|---|
| `heap_basic.png`, `heap_best_fit.png`, `heap_realloc.png`, `heap_buddy.png`, `heap_dark.png` | Heap Allocation: basic sample, Best Fit choosing the exact hole (candidates in yellow), realloc move, buddy tree, dark theme |
| `sysmon.png` | System Monitor (live), filtered to OS-Sim's own processes (no other host process names are stored) |
| `job_control_pipeline.png` | Job Control: stopped pipeline, pipe buffer, job list, process tree |
| `realtime_rm.png` | Real-Time Scheduling: RM trace of A(2,5) B(4,7) at t = 8 (miss at 7) |
| `mlfq.png` | Multilevel Queues: MLFQ demotions and queue levels |
| `sync_readers_writers.png`, `sync_philosophers_deadlock.png` | the two classical problems in the Synchronization tab |
| `layout_1366x768_*.png` | every new page at 1366 x 768 (System Monitor omitted: it would show host process names) |

The Storage & Files screenshots of the simplified pages are in `../storage/` (see `../README.md`).
