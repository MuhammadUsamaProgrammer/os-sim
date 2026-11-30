// heapanim.cpp - graphical heap operations, sessions and animation phases (see heapanim.h).
#include "heapanim.h"
#include <algorithm>
#include <climits>

namespace {
std::string B(int n) { return std::to_string(n) + " B"; }
std::string at(int off) { return "@" + std::to_string(off); }
}

// ---------------------------------------------------------------- operations

HeapAction heapMalloc(int bytes) { HeapAction a; a.kind = HeapOpKind::Malloc; a.size = bytes; return a; }
HeapAction heapCalloc(int count, int elementSize) { HeapAction a; a.kind = HeapOpKind::Calloc; a.count = count; a.size = elementSize; return a; }
HeapAction heapRealloc(int block, int bytes) { HeapAction a; a.kind = HeapOpKind::Realloc; a.block = block; a.size = bytes; return a; }
HeapAction heapFree(int block) { HeapAction a; a.kind = HeapOpKind::Free; a.block = block; return a; }

std::string heapBlockName(int block) { return block > 0 ? "A" + std::to_string(block) : std::string("-"); }

std::string heapActionText(const HeapAction& a) {
    switch (a.kind) {
    case HeapOpKind::Malloc: return "malloc(" + std::to_string(a.size) + ")";
    case HeapOpKind::Calloc: return "calloc(" + std::to_string(a.count) + ", " + std::to_string(a.size) + ")";
    case HeapOpKind::Realloc: return "realloc(" + heapBlockName(a.block) + ", " + std::to_string(a.size) + ")";
    case HeapOpKind::Free: return "free(" + heapBlockName(a.block) + ")";
    }
    return "?";
}

// ---------------------------------------------------------------- session

// Runs the actions one by one on a new Heap (the real allocator) and records a full snapshot after
// each one. Shows: the heap as a sequence of operations whose every state can be revisited.
HeapSimSession runHeapActions(const HeapConfig& cfg, const std::vector<HeapAction>& actions) {
    HeapSimSession ses;
    ses.cfg = cfg;
    ses.actions = actions;
    Heap h(cfg);
    ses.header = h.headerSize();
    ses.minBlock = h.minBlock();
    std::map<int, std::string> contents;
    auto snap = [&](HeapSimStep& s) {
        s.blocks = h.blocks();
        s.metrics = h.metrics();
        s.arena = h.arena();
        s.integrity = h.check();
        s.contents = contents;
    };
    HeapSimStep s0;
    s0.result.ok = true;
    s0.result.message = "empty heap: one free block of " + B(cfg.capacity);
    s0.outcome = "empty heap";
    snap(s0);
    ses.steps.push_back(s0);
    for (const HeapAction& a : actions) {
        HeapSimStep st;
        st.hasAction = true;
        st.action = a;
        HeapResult& r = st.result;
        switch (a.kind) {
        case HeapOpKind::Malloc:
            r = h.malloc(a.size);
            if (r.ok) {
                st.block = r.handle;
                contents[r.handle] = "not initialised: malloc leaves whatever bytes were in the block";
                st.outcome = "allocated";
            } else { st.outcome = "failed"; st.warning = "Allocation failed: no free block is large enough"; }
            break;
        case HeapOpKind::Calloc:
            r = h.calloc(a.count, a.size);
            if (r.ok) {
                st.block = r.handle;
                contents[r.handle] = "zero-filled: calloc set all " + B((int)a.bytes()) + " to 0";
                st.outcome = "allocated, zeroed";
            } else { st.outcome = "failed"; st.warning = "Allocation failed: no free block is large enough"; }
            break;
        case HeapOpKind::Realloc: {
            st.block = a.block;
            int oldOff = h.handleOffset(a.block), oldSize = h.handleSize(a.block);
            r = h.realloc(a.block, a.size);
            if (oldOff < 0) { st.outcome = "failed"; st.warning = "Invalid resize: " + heapBlockName(a.block) + " is not allocated"; break; }
            if (!r.ok) { st.outcome = "failed, " + heapBlockName(a.block) + " kept"; st.warning = "Resize failed: " + heapBlockName(a.block) + " is unchanged"; break; }
            if (a.size == 0) { contents.erase(a.block); st.outcome = "freed (size 0)"; break; }
            int keep = std::min(oldSize, a.size);
            bool moved = r.offset != oldOff;
            std::string grown = a.size > oldSize ? "; the " + B(a.size - oldSize) + " added are not initialised" : std::string();
            if (moved) {
                contents[a.block] = "the first " + B(keep) + " were copied from the old block" + grown;
                st.outcome = "moved";
            } else {
                if (a.size > oldSize) contents[a.block] += " (" + B(a.size - oldSize) + " added in place, not initialised)";
                st.outcome = a.size < oldSize ? "shrunk in place" : a.size > oldSize ? "grown in place" : "unchanged";
            }
            break;
        }
        case HeapOpKind::Free:
            st.block = a.block;
            r = h.free(a.block);
            if (r.ok) { contents.erase(a.block); st.outcome = "freed"; }
            else {
                st.outcome = "refused";
                st.warning = r.message.find("DOUBLE") != std::string::npos ? "Invalid free: " + heapBlockName(a.block) + " was already freed"
                                                                            : "Invalid free: " + heapBlockName(a.block) + " was never allocated";
            }
            break;
        }
        snap(st);
        ses.steps.push_back(st);
    }
    return ses;
}

// Essential statistics, from the decoded blocks of one snapshot.
HeapStats heapStats(const HeapSimStep& s, int capacity) {
    HeapStats t;
    t.total = capacity;
    for (const HeapBlock& b : s.blocks) {
        if (b.free) { t.freeBytes += b.size; ++t.freeBlocks; t.largestFree = std::max(t.largestFree, b.size); }
        else { t.occupied += b.size; t.payload += b.requested; t.headers += b.header; t.padding += b.padding; ++t.active; }
    }
    t.largestRequest = s.metrics.largestRequest;
    t.extDefined = t.freeBytes > 0;
    t.extFrag = t.extDefined ? 1.0 - double(t.largestFree) / t.freeBytes : 0.0;
    return t;
}

// ---------------------------------------------------------------- animation

std::vector<HeapVisBlock> heapVisBlocks(const std::vector<HeapBlock>& blocks) {
    std::vector<HeapVisBlock> v;
    for (const HeapBlock& b : blocks) {
        HeapVisBlock x;
        x.offset = b.offset;
        x.size = b.size;
        x.header = b.header;
        x.requested = b.free ? 0 : b.requested;
        x.free = b.free;
        x.id = b.free ? 0 : b.handle;
        v.push_back(x);
    }
    return v;
}

bool heapVisEqual(const std::vector<HeapVisBlock>& vis, const std::vector<HeapBlock>& blocks) {
    if (vis.size() != blocks.size()) return false;
    for (size_t i = 0; i < vis.size(); ++i) {
        const HeapVisBlock& a = vis[i];
        const HeapBlock& b = blocks[i];
        if (a.offset != b.offset || a.size != b.size || a.free != b.free) return false;
        if (!b.free && (a.requested != b.requested || a.id != b.handle)) return false;
    }
    return true;
}

namespace {
// The visible heap while one operation is replayed from its trace.
struct Replay {
    std::vector<HeapVisBlock> vis;
    int header = 16;
    int find(int off) const {
        for (size_t i = 0; i < vis.size(); ++i) if (vis[i].offset == off) return (int)i;
        return -1;
    }
    HeapVisBlock* get(int off) { int i = find(off); return i < 0 ? nullptr : &vis[i]; }
    void clear(std::initializer_list<HeapMark> marks) {
        for (HeapVisBlock& b : vis) for (HeapMark m : marks) if (b.mark == m) b.mark = HeapMark::None;
    }
    void clearAll() { for (HeapVisBlock& b : vis) b.mark = HeapMark::None; }
    // Block `off` is cut in two: [off, off + keep) keeps its state, the rest becomes a free block.
    void split(int off, int keep, int remOff, int remSize) {
        int i = find(off);
        if (i < 0) return;
        vis[i].size = keep;
        HeapVisBlock r;
        r.offset = remOff;
        r.size = remSize;
        r.header = header;
        vis.insert(vis.begin() + i + 1, r);
    }
    // Every block inside [off, off + size) becomes one free block.
    void merge(int off, int size, HeapMark mark) {
        std::vector<HeapVisBlock> v;
        bool placed = false;
        for (const HeapVisBlock& b : vis) {
            if (b.offset >= off && b.offset < off + size) {
                if (!placed) {
                    HeapVisBlock m;
                    m.offset = off;
                    m.size = size;
                    m.header = header;
                    m.mark = mark;
                    v.push_back(m);
                    placed = true;
                }
            } else v.push_back(b);
        }
        vis = v;
    }
};

std::string policyText(FitAlgo f) {
    switch (f) {
    case FitAlgo::First: return "First Fit stops at the first suitable block";
    case FitAlgo::Best: return "Best Fit takes the smallest suitable block";
    case FitAlgo::Worst: return "Worst Fit takes the largest suitable block";
    default: return "the fit policy chose";
    }
}
}

// Builds the animation of one operation by replaying the allocator's structured trace on the
// blocks before the operation. Shows: search, candidate selection, splitting, allocation,
// zeroing, freeing, coalescing, buddy split / merge and realloc moves exactly as they happened.
std::vector<HeapPhase> heapPhases(const HeapSimSession& s, int step) {
    std::vector<HeapPhase> ph;
    if (step < 1 || step >= (int)s.steps.size()) return ph;
    const HeapSimStep& before = s.steps[step - 1];
    const HeapSimStep& after = s.steps[step];
    const HeapAction& act = after.action;
    const bool buddy = s.cfg.family == HeapFamily::Buddy;
    const int id = after.block;
    const std::string name = heapBlockName(id);
    Replay R;
    R.vis = heapVisBlocks(before.blocks);
    R.header = s.header;
    int need = 0;
    auto push = [&](HeapPhaseKind k, const std::string& title, const std::string& text, double w = 1) {
        HeapPhase p;
        p.kind = k;
        p.blocks = R.vis;
        p.title = title;
        p.text = text;
        p.need = need;
        p.weight = w;
        ph.push_back(p);
        return &ph.back();
    };
    // the block of allocation `id` before the operation
    int oldBlock = -1, oldReq = 0, oldSize = 0;
    for (const HeapBlock& b : before.blocks)
        if (!b.free && b.handle == act.block) { oldBlock = b.offset; oldReq = b.requested; oldSize = b.size; }

    // opening phase
    const std::string op = heapActionText(act);
    if (act.kind == HeapOpKind::Free || act.kind == HeapOpKind::Realloc) {
        if (oldBlock >= 0) {
            R.get(oldBlock)->mark = HeapMark::Chosen;
            std::string t = act.kind == HeapOpKind::Free
                ? op + ": " + name + " (" + B(oldReq) + " in a " + B(oldSize) + " block " + at(oldBlock) + ") goes back to the heap."
                : op + ": " + name + " holds " + B(oldReq) + " in a " + B(oldSize) + " block; it should hold " + B(act.size) + ".";
            push(HeapPhaseKind::Request, act.kind == HeapOpKind::Free ? "Free" : "Resize", t)->focus = oldBlock;
        }
    }

    int requests = 0;
    bool moving = false;
    const std::vector<HeapEvent>& tr = after.result.trace;
    for (size_t i = 0; i < tr.size(); ++i) {
        const HeapEvent& e = tr[i];
        switch (e.kind) {
        case HeapEvKind::Request: {
            need = e.b;
            ++requests;
            if (act.kind == HeapOpKind::Realloc && requests == 2) {
                moving = true;
                R.clearAll();
                if (HeapVisBlock* o = R.get(oldBlock)) o->mark = HeapMark::CopySource;
                push(HeapPhaseKind::Request, "Find new space",
                     (buddy ? name + " needs a larger power-of-two block, and a buddy block never grows in place"
                            : name + " cannot grow in place (the next block is not free or too small)") + ": look for a new " + B(need) + " block.");
            } else if (act.kind != HeapOpKind::Realloc) {
                std::string t = op + " needs a " + B(need) + " block: " + B(s.header) + " header + " +
                                (buddy ? B(std::max(e.a, 1)) + " payload, rounded up to a power of two."
                                       : B(need - s.header) + " payload" + (need - s.header == e.a ? std::string(".")
                                       : " (" + B(e.a) + " rounded up to the " + std::to_string(s.cfg.alignment) + " B alignment)."));
                push(HeapPhaseKind::Request, "Request", t);
            } else if (!ph.empty()) ph.back().need = need;
            break;
        }
        case HeapEvKind::Scan: {
            HeapVisBlock* b = R.get(e.a);
            if (!b) break;
            b->mark = HeapMark::Scanning;
            HeapPhase* p = push(HeapPhaseKind::Scan, "Searching",
                                "Free block " + at(e.a) + " has " + B(e.b) + (e.c ? " >= " + B(need) + ": suitable (candidate)." : " < " + B(need) + ": too small."), 0.6);
            p->focus = e.a;
            b->mark = e.c ? HeapMark::Candidate : HeapMark::TooSmall;
            break;
        }
        case HeapEvKind::Pick: {
            R.clear({HeapMark::Scanning});
            if (HeapVisBlock* b = R.get(e.a)) b->mark = HeapMark::Chosen;
            push(HeapPhaseKind::Choose, "Select block", policyText(s.cfg.fit) + ": " + at(e.a) + " (" + B(e.b) + ").")->focus = e.a;
            break;
        }
        case HeapEvKind::BuddyLook: {
            R.clear({HeapMark::Scanning});
            for (HeapVisBlock& b : R.vis) if (b.free && b.size == e.a) b.mark = HeapMark::Scanning;
            push(HeapPhaseKind::BuddyLook, "Searching",
                 "Free list of " + B(e.a) + " blocks: " + (e.b ? std::to_string(e.b) + " free block(s)." : "empty, try the next larger size."), 0.6);
            break;
        }
        case HeapEvKind::BuddyPick: {
            R.clear({HeapMark::Scanning});
            if (HeapVisBlock* b = R.get(e.a)) b->mark = HeapMark::Chosen;
            push(HeapPhaseKind::Choose, "Select block",
                 "Take the free " + B(e.b) + " block " + at(e.a) + (e.b > need ? ": it is larger than " + B(need) + ", so it is split." : "."))->focus = e.a;
            break;
        }
        case HeapEvKind::Split: {
            R.split(e.a, e.b, e.c, e.d);
            bool shrinking = act.kind == HeapOpKind::Realloc && !moving;
            HeapPhase* p = push(HeapPhaseKind::Split, shrinking ? "Release tail" : "Split",
                                shrinking ? "The block keeps " + B(e.b) + "; the unused tail " + at(e.c) + " (" + B(e.d) + ") becomes a free block."
                                          : "Split: " + B(e.b) + " are used, the remaining " + B(e.d) + " at " + at(e.c) + " stay free.");
            p->splitAt = e.c;
            p->focus = e.a;
            break;
        }
        case HeapEvKind::NoSplit:
            push(HeapPhaseKind::Split, "No split",
                 "The remainder (" + B(e.c) + ") is smaller than the minimum block (" + B(s.minBlock) + "): the whole block is used, the extra bytes are padding.")->focus = e.a;
            break;
        case HeapEvKind::BuddySplit: {
            HeapVisBlock* b = R.get(e.a);
            bool used = b && !b->free;
            R.split(e.a, e.b, e.c, e.b);
            HeapPhase* p = push(HeapPhaseKind::Split, used ? "Release half" : "Split into buddies",
                                used ? "Shrink: the upper half " + at(e.c) + " (" + B(e.b) + ") is released as a free buddy."
                                     : "Split " + B(2 * e.b) + " block " + at(e.a) + " into two " + B(e.b) + " buddies: " + at(e.a) + " and " + at(e.c) + ".");
            p->splitAt = e.c;
            p->focus = e.a;
            break;
        }
        case HeapEvKind::Allocated: {
            R.clear({HeapMark::Candidate, HeapMark::TooSmall, HeapMark::Scanning});
            HeapVisBlock* b = R.get(e.a);
            if (!b) break;
            b->free = false;
            b->size = e.b;
            b->requested = e.c;
            b->id = id;
            b->mark = moving ? HeapMark::CopyTarget : HeapMark::NewBlock;
            int pad = e.b - s.header - e.c;
            std::string t = (moving ? "New block for " + name : name + " allocated") + ": block " + at(e.a) + ", " + B(e.b) + " = " + B(s.header) +
                            " header + " + B(e.c) + " payload" + (pad > 0 ? " + " + B(pad) + (buddy ? " internal fragmentation (rounding)." : " padding.") : ".");
            push(HeapPhaseKind::Allocate, moving ? "Allocate new block" : "Allocate", t)->focus = e.a;
            break;
        }
        case HeapEvKind::Zeroed: {
            HeapPhase* p = push(HeapPhaseKind::Zero, "Zero-fill",
                                "calloc sets the payload to 0 (" + B(e.b) + "): the program never sees old data. malloc does not do this.");
            p->zeroFrom = e.a;
            p->zeroBytes = e.b;
            p->focus = e.a - s.header;
            break;
        }
        case HeapEvKind::Copy: {
            HeapPhase* p = push(HeapPhaseKind::Copy, "Copy data", "Copy the first " + B(e.c) + " of " + name + " from " + at(e.a - s.header) + " to the new block " +
                                                                  at(e.b - s.header) + ".");
            p->copyFrom = e.a - s.header;
            p->copyTo = e.b - s.header;
            p->copyBytes = e.c;
            p->focus = e.b - s.header;
            break;
        }
        case HeapEvKind::Freed: {
            HeapVisBlock* b = R.get(e.a);
            if (!b) break;
            b->free = true;
            b->requested = 0;
            b->id = 0;
            b->mark = HeapMark::Released;
            push(HeapPhaseKind::Release, moving ? "Release old block" : "Mark free",
                 moving ? "The old block " + at(e.a) + " (" + B(e.b) + ") is released; " + name + " now lives at its new address."
                        : "Block " + at(e.a) + " (" + B(e.b) + ") is marked free.")->focus = e.a;
            if (!buddy) {
                // neighbours in address order (the allocator coalesces exactly the adjacent free ones)
                int i = R.find(e.a);
                auto describe = [&](int j) {
                    if (j < 0 || j >= (int)R.vis.size()) return std::string("none (heap edge)");
                    const HeapVisBlock& n = R.vis[j];
                    return n.free ? "free " + B(n.size) : heapBlockName(n.id) + " (in use)";
                };
                bool merge = false;
                for (int j : {i - 1, i + 1})
                    if (j >= 0 && j < (int)R.vis.size()) {
                        if (R.vis[j].mark != HeapMark::CopyTarget) R.vis[j].mark = HeapMark::Neighbour;
                        merge = merge || R.vis[j].free;
                    }
                push(HeapPhaseKind::Neighbours, "Check neighbours",
                     "Left: " + describe(i - 1) + ", right: " + describe(i + 1) + (merge ? " - adjacent free space will be merged." : " - nothing to merge."))->focus = e.a;
                R.clear({HeapMark::Neighbour});
            }
            break;
        }
        case HeapEvKind::Coalesce: {
            R.merge(e.a, e.b, HeapMark::Merged);
            push(HeapPhaseKind::Merge, "Coalesce", "Adjacent free blocks " + at(std::min(e.a, e.c)) + " and " + at(std::max(e.a, e.c)) +
                                                   " merge into one free block of " + B(e.b) + "; the boundary between them disappears.")->focus = e.a;
            break;
        }
        case HeapEvKind::BuddyMerge: {
            if (HeapVisBlock* b = R.get(e.b)) b->mark = HeapMark::Neighbour;
            push(HeapPhaseKind::Neighbours, "Check buddy", "The buddy of " + at(e.a) + " is " + at(e.b) + " (offset XOR size): it is free.")->focus = e.b;
            R.merge(std::min(e.a, e.b), e.c, HeapMark::Merged);
            push(HeapPhaseKind::Merge, "Merge buddies", "Both buddies are free: they merge into one " + B(e.c) + " block " + at(std::min(e.a, e.b)) + ".")->focus = std::min(e.a, e.b);
            break;
        }
        case HeapEvKind::BuddyNoMerge: {
            HeapVisBlock* b = R.get(e.b);
            HeapMark keep = b ? b->mark : HeapMark::None;
            if (b) b->mark = HeapMark::Neighbour;
            push(HeapPhaseKind::NoMerge, "Check buddy", "The buddy of " + at(e.a) + " is " + at(e.b) + " (" + B(e.c) + "): " +
                                                        (!b || b->size != e.c ? "split into smaller blocks" : "in use") + ", so merging stops.")->focus = e.b;
            if (b) b->mark = keep;
            break;
        }
        case HeapEvKind::GrowInPlace: {
            int i = R.find(e.b);
            if (i >= 0) R.vis.erase(R.vis.begin() + i);
            if (HeapVisBlock* b = R.get(e.a)) { b->size = e.c; b->mark = HeapMark::Chosen; }
            push(HeapPhaseKind::Resize, "Grow in place", "The next block " + at(e.b) + " is free and large enough: " + name + " absorbs it and keeps its address.")->focus = e.a;
            break;
        }
        case HeapEvKind::ShrinkInPlace:
            push(HeapPhaseKind::Resize, "Shrink in place", name + " needs only a " + B(e.b) + " block now: it stays at the same address.")->focus = e.a;
            break;
        case HeapEvKind::Resized: {
            if (HeapVisBlock* b = R.get(e.a)) { b->size = e.b; b->requested = e.c; b->mark = HeapMark::NewBlock; }
            push(HeapPhaseKind::Resize, "Resized", name + " now holds " + B(e.c) + " in a " + B(e.b) + " block; its data and address are unchanged.")->focus = e.a;
            break;
        }
        case HeapEvKind::Fail: {
            R.clear({HeapMark::Scanning, HeapMark::Candidate, HeapMark::Chosen, HeapMark::CopySource});
            for (HeapVisBlock& b : R.vis) if (b.free && need > 0) b.mark = HeapMark::Failed;
            std::string t;
            if (act.kind == HeapOpKind::Free) t = after.warning + ": the heap is unchanged.";
            else if (act.kind == HeapOpKind::Realloc && oldBlock < 0) t = after.warning + ": nothing changes.";
            else {
                std::string why = need > s.cfg.capacity ? "the request is larger than the whole heap"
                                                        : "no free block has " + B(need) + " (largest free block " + B(before.metrics.largestFree) + ", " +
                                                              B(before.metrics.freeBytes) + " free in total)";
                t = act.kind == HeapOpKind::Realloc ? "realloc fails: " + why + ". " + name + " keeps its old block and data."
                                                    : op + " fails: " + why + ". It returns NULL; the heap is unchanged.";
            }
            push(HeapPhaseKind::Fail, "Failed", t);
            break;
        }
        }
    }
    // final state
    R.clear({HeapMark::Scanning, HeapMark::Candidate, HeapMark::TooSmall, HeapMark::Chosen, HeapMark::Neighbour, HeapMark::CopySource, HeapMark::Released});
    for (HeapVisBlock& b : R.vis) if (b.mark == HeapMark::CopyTarget) b.mark = HeapMark::NewBlock;
    if (!after.result.ok) for (HeapVisBlock& b : R.vis) b.mark = HeapMark::None;
    std::string doneText;
    if (!after.result.ok) doneText = after.warning.empty() ? "The operation was refused." : after.warning + ".";
    else if (act.kind == HeapOpKind::Free) doneText = name + " is free again.";
    else if (act.kind == HeapOpKind::Realloc) doneText = name + " " + after.outcome + ".";
    else doneText = name + " is ready to use.";
    need = 0;
    push(HeapPhaseKind::Done, after.result.ok ? "Done" : "Failed", doneText, 0.8);
    return ph;
}

// ---------------------------------------------------------------- samples

std::vector<HeapSample> heapSamples() {
    auto cfg = [](HeapFamily f, FitAlgo a, int cap) { HeapConfig c; c.family = f; c.fit = a; c.capacity = cap; c.alignment = 16; return c; };
    return {
        {"basic", "Basic Allocation and Freeing",
         "Three allocations split the single free block. A2 is freed and its hole is reused by A4; freeing A3 merges it with the free space on both "
         "sides. A4 is still in use at the end (a potential leak if the program ended now).",
         cfg(HeapFamily::FreeList, FitAlgo::First, 1024),
         {heapMalloc(100), heapMalloc(200), heapMalloc(50), heapFree(2), heapMalloc(120), heapFree(1), heapFree(3)}},
        {"fragmentation", "Fragmentation",
         "Five allocations, then every second one is freed: 768 B are free in total, but in separate holes. A 400-byte request fails "
         "(external fragmentation), while a 150-byte request still fits into one hole.",
         cfg(HeapFamily::FreeList, FitAlgo::First, 1024),
         {heapMalloc(200), heapMalloc(100), heapMalloc(200), heapMalloc(100), heapMalloc(200), heapFree(1), heapFree(3), heapFree(5),
          heapMalloc(400), heapMalloc(150)}},
        {"split-coalesce", "Block Splitting and Coalescing",
         "Three holes of different sizes (304, 96 and 208 B) and a free tail. A 70-byte request needs a 96 B block: First Fit splits the first hole, "
         "Best Fit takes the exact 96 B hole and Worst Fit splits the tail (change the fit policy and run again). Freeing A2 and A4 then coalesces "
         "the holes with their neighbours.",
         cfg(HeapFamily::FreeList, FitAlgo::First, 1024),
         {heapMalloc(280), heapMalloc(16), heapMalloc(80), heapMalloc(16), heapMalloc(180), heapMalloc(16), heapFree(1), heapFree(3), heapFree(5),
          heapMalloc(70), heapFree(2), heapFree(4)}},
        {"realloc", "Memory Reallocation",
         "A1 shrinks in place (its tail is released), grows back in place into that free tail, then grows so much that it must move: a new block is "
         "allocated, the data is copied and the old block is freed. A calloc reuses the old space. Growing A2 to 800 B fails and A2 is kept unchanged.",
         cfg(HeapFamily::FreeList, FitAlgo::First, 1024),
         {heapMalloc(64), heapMalloc(64), heapRealloc(1, 32), heapRealloc(1, 48), heapRealloc(1, 300), heapCalloc(4, 16), heapRealloc(2, 800),
          heapFree(1), heapFree(2), heapFree(3)}},
        {"buddy", "Buddy Allocation",
         "Power-of-two blocks: the first request splits 1024 B down to 64 B. Requests are rounded up (internal fragmentation). Freed blocks merge "
         "only with their own buddy (offset XOR size), step by step back to one 1024 B block.",
         cfg(HeapFamily::Buddy, FitAlgo::First, 1024),
         {heapMalloc(40), heapMalloc(100), heapMalloc(40), heapMalloc(200), heapFree(1), heapFree(3), heapFree(2), heapFree(4)}},
    };
}
