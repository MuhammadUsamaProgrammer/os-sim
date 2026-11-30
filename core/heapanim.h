// heapanim.h - the simplified "Heap Allocation" page: graphical heap operations and their
// animation, derived from the real allocator in core/heap.h. Pure C++17, deterministic, no Qt.
//
// Three layers, kept apart:
//   1. HeapAction       one memory operation the user (or a sample) asks for: malloc, calloc,
//                       realloc or free. Allocations get readable ids A1, A2, ... (the heap handle).
//   2. HeapSimSession   runs the actions on a fresh Heap and keeps a complete snapshot after every
//                       operation (blocks, payload bytes, metrics, integrity check), so stepping
//                       backwards restores the exact allocator state.
//   3. HeapPhase        the animation of one operation. heapPhases() starts from the blocks before
//                       the operation and replays the allocator's own structured trace
//                       (HeapResult::trace: scan, pick, split, coalesce, buddy split / merge, copy,
//                       zero, fail). No fit policy or merge rule is re-implemented here, and the
//                       last phase is checked against the heap's real state (heapVisEqual).
// Animation speed only changes how long phases are shown, never a result.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "heap.h"

// ---------------------------------------------------------------- operations
enum class HeapOpKind { Malloc, Calloc, Realloc, Free };

struct HeapAction {
    HeapOpKind kind = HeapOpKind::Malloc;
    int block = 0;      // realloc / free: the allocation id (A<block>)
    int size = 0;       // malloc / realloc: bytes; calloc: size of one element
    int count = 0;      // calloc: number of elements
    long long bytes() const { return kind == HeapOpKind::Calloc ? (long long)count * size : size; }
};
HeapAction heapMalloc(int bytes);
HeapAction heapCalloc(int count, int elementSize);
HeapAction heapRealloc(int block, int bytes);
HeapAction heapFree(int block);
std::string heapBlockName(int block);              // 3 -> "A3"
std::string heapActionText(const HeapAction& a);   // "malloc(100)", "calloc(4, 25)", "realloc(A1, 300)", "free(A2)"

// ---------------------------------------------------------------- session (one snapshot per step)
struct HeapSimStep {
    bool hasAction = false;              // false for steps[0] (empty heap)
    HeapAction action;
    HeapResult result;                   // the allocator's answer, with its structured trace
    int block = 0;                       // allocation acted on or created (0 = none)
    std::vector<HeapBlock> blocks;       // address order
    HeapMetrics metrics;
    std::vector<uint8_t> arena;          // every byte of the simulated heap (payload preview, undo)
    std::vector<std::string> integrity;  // Heap::check() after the step (empty = consistent)
    std::map<int, std::string> contents; // live allocation -> how its payload was filled
    std::string outcome;                 // short result for the history ("allocated", "moved", "failed")
    std::string warning;                 // "" or a short warning ("Allocation failed", "Invalid free", ...)
};
struct HeapSimSession {
    HeapConfig cfg;
    int header = 16, minBlock = 32;      // from the allocator (fixed by its alignment)
    std::vector<HeapAction> actions;
    std::vector<HeapSimStep> steps;      // steps[0] = empty heap, steps[i] = after actions[i - 1]
};
// Runs every action on a new heap. Bad actions (unknown id, double free, too large) become failed
// steps with a warning; the function never throws for them. Throws std::invalid_argument for a
// bad configuration (validateHeapConfig).
HeapSimSession runHeapActions(const HeapConfig& cfg, const std::vector<HeapAction>& actions);

// Essential statistics of one step. Byte accounting (always true, checked in test_heapanim):
//   payload + headers + padding = occupied,   occupied + freeBytes = total.
// headers / padding count allocated blocks only; a free block's header is part of freeBytes.
struct HeapStats {
    int total = 0;          // heap size
    int payload = 0;        // bytes requested by the live allocations
    int occupied = 0;       // size of all allocated blocks
    int headers = 0;        // metadata inside allocated blocks
    int padding = 0;        // alignment / rounding / unsplit remainder inside allocated blocks
    int freeBytes = 0;      // size of all free blocks
    int freeBlocks = 0;
    int active = 0;         // live allocations
    int largestFree = 0;    // largest free block
    int largestRequest = 0; // largest malloc() that could succeed now
    bool extDefined = false;// false when nothing is free
    double extFrag = 0;     // external fragmentation indicator: 1 - largestFree / freeBytes
    int overhead() const { return headers + padding; }
};
HeapStats heapStats(const HeapSimStep& s, int capacity);

// ---------------------------------------------------------------- animation
enum class HeapMark {
    None, Scanning, Candidate, TooSmall, Chosen, NewBlock, Released, Neighbour, Merged, Failed,
    CopySource, CopyTarget
};
struct HeapVisBlock {
    int offset = 0, size = 0, header = 16, requested = 0;
    bool free = true;
    int id = 0;                 // allocation id (0 = free)
    HeapMark mark = HeapMark::None;
};
enum class HeapPhaseKind {
    Request, Scan, Choose, Split, Allocate, Zero, Release, Neighbours, Merge, NoMerge, BuddyLook,
    Copy, Resize, Fail, Done
};
struct HeapPhase {
    HeapPhaseKind kind = HeapPhaseKind::Done;
    std::vector<HeapVisBlock> blocks;   // the heap as shown in this phase
    std::string title;                  // a few words ("Searching", "Split", "Coalesce")
    std::string text;                   // one plain sentence
    int need = 0;                       // block size the request needs (badge), 0 = none
    int focus = -1;                     // offset of the block the phase talks about
    int splitAt = -1;                   // a new block boundary appears here
    int copyFrom = -1, copyTo = -1, copyBytes = 0;   // realloc move (block offsets)
    int zeroFrom = -1, zeroBytes = 0;   // calloc: payload offset and zeroed bytes
    double weight = 1;                  // relative duration
};
std::vector<HeapVisBlock> heapVisBlocks(const std::vector<HeapBlock>& blocks);
// Same layout and contents (offset, size, state, requested bytes, id)?
bool heapVisEqual(const std::vector<HeapVisBlock>& vis, const std::vector<HeapBlock>& blocks);
// The phases of step `step` (1..steps-1). The last phase is the state after the operation.
std::vector<HeapPhase> heapPhases(const HeapSimSession& s, int step);

// ---------------------------------------------------------------- samples
struct HeapSample {
    std::string id, name, description;
    HeapConfig cfg;
    std::vector<HeapAction> actions;
};
// The five samples of the page: Basic Allocation and Freeing, Fragmentation, Block Splitting and
// Coalescing, Memory Reallocation, Buddy Allocation.
std::vector<HeapSample> heapSamples();
