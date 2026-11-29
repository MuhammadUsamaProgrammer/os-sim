// fsanim.h - step-by-step animations for Storage & Files > File Allocation and File Recovery
// (pure C++17, deterministic). Every step is DERIVED from the real VirtualFs engine (core/vfs.h):
//
//   animateAllocation(): a predefined demonstration disk (separate from the user's shared disk) is
//     built with the engine; the allocation of a new file is replayed with the engine's own search
//     rules (contiguous = first fit over free runs; linked / indexed = lowest free blocks, the index
//     block first), then the engine performs the real allocation and the trace is checked against
//     the blocks the engine actually chose (pointers come from the engine's next / index fields).
//   animateRecovery(): one of three recovery scenarios is built with loadRecoveryPreset() on an
//     isolated disk; the steps come from the deleted-inode record (original blocks and generations),
//     the blocks reused afterwards, and VirtualFs::analyse() (byte-exact recoverable amount).
//
// OS concepts: contiguous / linked / indexed allocation, free-space search, external fragmentation,
// logical-to-physical block mapping; deletion only frees blocks, reuse overwrites them, recovery limits.
#pragma once
#include <string>
#include <utility>
#include <vector>
#include "vfs.h"

// What one disk block looks like in one animation step.
enum class Cell {
    Meta,          // superblock / bitmap / inode table
    Free,          // free block
    Used,          // block of another (unrelated) file
    Scan,          // being checked by the search
    Candidate,     // part of a free run being considered
    Allocated,     // data block of the new file
    Index,         // index block of the new file
    Failed,        // the search failed here
    Original,      // data of the file before deletion          (recovery: blue)
    Deleted,       // deleted data still present in a free block (recovery: orange)
    Overwritten,   // reused by another file: old data lost      (recovery: red)
    Recovered,     // intact data found by the recovery scan     (recovery: green)
};

struct FsAnimStep {
    std::string text;                              // short explanation of the step
    std::vector<Cell> cells;                       // one per block
    std::vector<std::string> labels;               // one per block ("" = none): file letter, logical index...
    std::vector<std::pair<int, int>> arrows;       // block -> block (next pointer, index entry)
    int focus = -1;                                // block the step is about (-1 = none)
};

// ---- File Allocation
struct AllocAnimation {
    AllocStrategy strategy = AllocStrategy::Contiguous;
    int required = 0;                  // data blocks the file needs
    bool ok = false;
    std::string result;                // one-line result (success or the reason of the failure)
    std::vector<int> blocks;           // data blocks in logical order (engine result)
    int indexBlock = -1;
    int allocatedBlocks = 0;           // data + index blocks taken
    int freeBefore = 0, freeAfter = 0;
    int blockSize = 0, payloadPerBlock = 0;
    std::vector<FsAnimStep> steps;
};
// The demonstration disk: 32 blocks x 64 B, files A..H laid out by the engine, then B, D, F, H
// deleted, leaving free runs of 2, 3, 4 and 2 blocks (11 free, largest run 4). The same
// used / free pattern for all three strategies (an indexed file's index block is part of its run).
VirtualFs allocationDemoDisk(AllocStrategy s);
// Animates allocating a new file of dataBlocks data blocks (1..16) on allocationDemoDisk(s).
AllocAnimation animateAllocation(AllocStrategy s, int dataBlocks);

// ---- File Recovery
enum class RecoveryScenario { FullyRecoverable, PartiallyRecoverable, Unrecoverable };
const char* recoveryScenarioName(RecoveryScenario s);
struct RecoveryAnimation {
    RecoveryScenario scenario = RecoveryScenario::FullyRecoverable;
    std::string fileName;              // original path (from the deleted record)
    int fileSize = 0;                  // original size in bytes
    int recordId = -1;
    RecoveryReport report;             // VirtualFs::analyse() of the record
    int percent = 0;                   // recoverableBytes * 100 / totalBytes (rounded down)
    std::vector<FsAnimStep> steps;
    VirtualFs fs;                      // the isolated simulation disk (never the shared one)
};
RecoveryAnimation animateRecovery(RecoveryScenario s);
// Restores the recovered bytes of the animation into /recovered/<name> (a unique name; never over an
// existing file) on the animation's own disk. Returns the engine result (path in data on success).
FsResult restoreRecovered(RecoveryAnimation& a);
