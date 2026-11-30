// test_heapanim.cpp - the simplified Heap Allocation page model (core/heapanim.h): every animation
// is replayed from the allocator's own trace and ends in the allocator's real state; fit choices,
// splitting, coalescing, calloc zeroing, realloc in place / move / failure, buddy split and merge
// (buddies only), statistics accounting, warnings, determinism and the five samples.
#include <cstdio>
#include <cstdlib>
#include "check.h"
#include "heapanim.h"

static HeapConfig cfgOf(HeapFamily f, FitAlgo a, int cap = 1024) {
    HeapConfig c;
    c.family = f; c.fit = a; c.capacity = cap; c.alignment = 16;
    return c;
}
static int countKind(const std::vector<HeapPhase>& ph, HeapPhaseKind k) {
    int n = 0;
    for (const HeapPhase& p : ph) n += p.kind == k;
    return n;
}
static const HeapPhase* firstKind(const std::vector<HeapPhase>& ph, HeapPhaseKind k) {
    for (const HeapPhase& p : ph) if (p.kind == k) return &p;
    return nullptr;
}
static void dump(const HeapSimSession& s) {
    if (!std::getenv("HEAPANIM_DUMP")) return;
    for (int i = 1; i < (int)s.steps.size(); ++i) {
        std::printf("step %d %s -> %s %s\n", i, heapActionText(s.steps[i].action).c_str(), s.steps[i].outcome.c_str(), s.steps[i].warning.c_str());
        for (const HeapPhase& p : heapPhases(s, i)) std::printf("   [%s] %s\n", p.title.c_str(), p.text.c_str());
        for (const HeapBlock& b : s.steps[i].blocks)
            std::printf("     @%d %d %s %d\n", b.offset, b.size, b.free ? "free" : heapBlockName(b.handle).c_str(), b.requested);
    }
}

// Every step of a session: the animation ends in the real heap state, the heap is consistent,
// and the statistics add up.
static void checkSession(const HeapSimSession& s) {
    for (int i = 1; i < (int)s.steps.size(); ++i) {
        std::vector<HeapPhase> ph = heapPhases(s, i);
        CHECK(!ph.empty() && ph.back().kind == HeapPhaseKind::Done);
        if (!heapVisEqual(ph.back().blocks, s.steps[i].blocks))
            std::printf("  mismatch at step %d (%s)\n", i, heapActionText(s.steps[i].action).c_str());
        CHECK(heapVisEqual(ph.back().blocks, s.steps[i].blocks));
        CHECK(s.steps[i].integrity.empty());
        HeapStats t = heapStats(s.steps[i], s.cfg.capacity);
        CHECK(t.payload + t.headers + t.padding == t.occupied);
        CHECK(t.occupied + t.freeBytes == t.total);
        CHECK(t.active == s.steps[i].metrics.liveAllocations && t.freeBytes == s.steps[i].metrics.freeBytes);
        if (!s.steps[i].result.ok) {        // a refused operation never changes the heap
            CHECK(s.steps[i].arena == s.steps[i - 1].arena);
            CHECK(!s.steps[i].warning.empty());
            CHECK(firstKind(ph, HeapPhaseKind::Fail) != nullptr);
            CHECK(countKind(ph, HeapPhaseKind::Allocate) == 0);     // a rejected allocation is not animated
        }
    }
}

static void testSamples() {
    std::vector<HeapSample> v = heapSamples();
    CHECK(v.size() == 5);
    const char* names[5] = {"Basic Allocation and Freeing", "Fragmentation", "Block Splitting and Coalescing", "Memory Reallocation", "Buddy Allocation"};
    for (int i = 0; i < 5 && i < (int)v.size(); ++i) CHECK(v[i].name == names[i]);
    for (const HeapSample& smp : v) {
        for (FitAlgo f : {FitAlgo::First, FitAlgo::Best, FitAlgo::Worst}) {
            HeapConfig c = smp.cfg;
            c.fit = f;
            HeapSimSession s = runHeapActions(c, smp.actions);
            CHECK(s.steps.size() == smp.actions.size() + 1);
            checkSession(s);
            HeapSimSession s2 = runHeapActions(c, smp.actions);            // deterministic replay
            CHECK(s2.steps.back().arena == s.steps.back().arena && heapPhases(s2, 1).size() == heapPhases(s, 1).size());
        }
        // the same sample also replays on the other family without inconsistencies
        HeapConfig o = smp.cfg;
        o.family = o.family == HeapFamily::Buddy ? HeapFamily::FreeList : HeapFamily::Buddy;
        checkSession(runHeapActions(o, smp.actions));
        dump(runHeapActions(smp.cfg, smp.actions));
    }
}

static void testFitPolicies() {
    HeapSample smp = heapSamples()[2];
    int expected[3] = {0, 336, 704};       // block chosen for malloc(70): first hole / exact 96 B hole / tail
    int scans[3] = {1, 4, 4};              // First Fit stops at the first candidate; Best / Worst look at all four
    FitAlgo f[3] = {FitAlgo::First, FitAlgo::Best, FitAlgo::Worst};
    for (int k = 0; k < 3; ++k) {
        HeapSimSession s = runHeapActions(cfgOf(HeapFamily::FreeList, f[k]), smp.actions);
        const HeapSimStep& st = s.steps[10];
        CHECK(st.action.kind == HeapOpKind::Malloc && st.result.ok && st.result.offset - s.header == expected[k]);
        std::vector<HeapPhase> ph = heapPhases(s, 10);
        const HeapPhase* choose = firstKind(ph, HeapPhaseKind::Choose);
        CHECK(choose && choose->focus == expected[k]);
        CHECK(countKind(ph, HeapPhaseKind::Scan) == scans[k]);
        int candidates = 0;                // candidates (yellow) at the moment of the choice
        for (const HeapVisBlock& b : choose->blocks) candidates += b.mark == HeapMark::Candidate;
        CHECK(candidates == (k == 0 ? 0 : 3));         // all four free blocks fit 96 B: the three not chosen stay yellow
        CHECK(countKind(ph, HeapPhaseKind::Split) == 1);
        const HeapPhase* sp = firstKind(ph, HeapPhaseKind::Split);
        CHECK(sp && (k == 1 ? sp->splitAt == -1 : sp->splitAt == expected[k] + 96));   // Best: exact hole, no split
        CHECK(firstKind(ph, HeapPhaseKind::Request)->need == 96);
    }
}

static void testSplitCoalesce() {
    HeapSimSession s = runHeapActions(cfgOf(HeapFamily::FreeList, FitAlgo::First), heapSamples()[0].actions);
    // malloc(100) on an empty heap: one split, allocated block 128 B
    std::vector<HeapPhase> p1 = heapPhases(s, 1);
    CHECK(countKind(p1, HeapPhaseKind::Split) == 1 && s.steps[1].blocks.size() == 2 && s.steps[1].blocks[0].size == 128);
    // free(A2): neighbours A1 and A3 are in use -> no merge
    std::vector<HeapPhase> p4 = heapPhases(s, 4);
    CHECK(countKind(p4, HeapPhaseKind::Neighbours) == 1 && countKind(p4, HeapPhaseKind::Merge) == 0);
    // malloc(120) reuses A2's hole (First Fit), split
    CHECK(s.steps[5].result.offset - s.header == 128 && s.steps[5].block == 4);
    // free(A3): merges with the free rest of A2's hole on the left and the free tail on the right
    std::vector<HeapPhase> p7 = heapPhases(s, 7);
    CHECK(countKind(p7, HeapPhaseKind::Merge) == 2);
    int frees = 0;
    for (const HeapBlock& b : s.steps[7].blocks) frees += b.free;
    CHECK(frees == 2 && s.steps[7].metrics.liveAllocations == 1);                 // A4 still in use (potential leak)
    // coalescing never merges non-adjacent blocks: holes separated by allocations stay apart
    HeapSimSession f = runHeapActions(cfgOf(HeapFamily::FreeList, FitAlgo::First), heapSamples()[1].actions);
    CHECK(countKind(heapPhases(f, 7), HeapPhaseKind::Merge) == 0 && countKind(heapPhases(f, 8), HeapPhaseKind::Merge) == 1);
    CHECK(f.steps[8].metrics.freeBytes == 768 && f.steps[8].metrics.largestFree == 320);
    CHECK(!f.steps[9].result.ok && f.steps[9].warning.find("Allocation failed") == 0);       // external fragmentation
    CHECK(f.steps[10].result.ok);                                                          // a smaller request still fits
    HeapStats t = heapStats(f.steps[8], 1024);
    CHECK(t.extDefined && t.freeBlocks == 3 && std::fabs(t.extFrag - (1 - 320.0 / 768)) < 1e-9);
}

static void testCallocRealloc() {
    HeapSimSession s = runHeapActions(cfgOf(HeapFamily::FreeList, FitAlgo::First), heapSamples()[3].actions);
    // step 3: realloc(A1, 32) shrinks in place and releases the tail
    CHECK(s.steps[3].outcome == "shrunk in place" && s.steps[3].result.offset == s.steps[1].result.offset);
    CHECK(firstKind(heapPhases(s, 3), HeapPhaseKind::Split) != nullptr);
    // step 4: realloc(A1, 48) grows into the adjacent free tail
    CHECK(s.steps[4].outcome == "grown in place" && firstKind(heapPhases(s, 4), HeapPhaseKind::Resize) != nullptr);
    // step 5: realloc(A1, 300) moves: new block, copy, old block released; data preserved
    const HeapSimStep& b5 = s.steps[4];
    const HeapSimStep& m5 = s.steps[5];
    CHECK(m5.outcome == "moved" && m5.block == 1);
    std::vector<HeapPhase> p5 = heapPhases(s, 5);
    const HeapPhase* cp = firstKind(p5, HeapPhaseKind::Copy);
    CHECK(cp && cp->copyBytes == 48 && firstKind(p5, HeapPhaseKind::Release) != nullptr);
    int oldPay = b5.result.offset, newPay = m5.result.offset;
    CHECK(oldPay != newPay);
    bool same = true;
    for (int k = 0; k < 48; ++k) same = same && m5.arena[newPay + k] == b5.arena[oldPay + k];
    CHECK(same);                                                                   // the first 48 bytes followed A1
    int a1 = 0;
    for (const HeapBlock& b : m5.blocks) a1 += !b.free && b.handle == 1;
    CHECK(a1 == 1);                                                                // A1 exists once, at its new place
    // step 6: calloc(4, 16) zero-fills the payload of the reused block
    const HeapSimStep& c6 = s.steps[6];
    CHECK(c6.result.ok && firstKind(heapPhases(s, 6), HeapPhaseKind::Zero) != nullptr);
    bool zero = true;
    for (int k = 0; k < 64; ++k) zero = zero && c6.arena[c6.result.offset + k] == 0;
    CHECK(zero && c6.contents.at(c6.block).find("zero-filled") == 0);
    CHECK(s.steps[2].contents.at(2).find("not initialised") == 0);                 // malloc does not promise zeros
    // step 7: realloc(A2, 800) fails and keeps A2
    const HeapSimStep& f7 = s.steps[7];
    CHECK(!f7.result.ok && f7.blocks.size() == s.steps[6].blocks.size() && f7.contents == s.steps[6].contents);
    CHECK(f7.warning == "Resize failed: A2 is unchanged");
    bool kept = false;
    for (const HeapBlock& b : f7.blocks) if (!b.free && b.handle == 2 && b.requested == 64) kept = true;
    CHECK(kept);
    // all freed at the end: one free block again
    CHECK(s.steps.back().blocks.size() == 1 && s.steps.back().blocks[0].free);
}

static void testBuddy() {
    HeapSimSession s = runHeapActions(cfgOf(HeapFamily::Buddy, FitAlgo::First), heapSamples()[4].actions);
    std::vector<HeapPhase> p1 = heapPhases(s, 1);
    CHECK(countKind(p1, HeapPhaseKind::Split) == 4);                  // 1024 -> 512 -> 256 -> 128 -> 64
    CHECK(countKind(p1, HeapPhaseKind::BuddyLook) == 5);              // 64, 128, 256, 512 lists empty, 1024 has one
    CHECK(s.steps[1].blocks[0].size == 64 && s.steps[1].blocks[0].padding == 64 - 16 - 40);   // internal fragmentation
    // free(A1): its buddy A3 is in use -> no merge
    std::vector<HeapPhase> p5 = heapPhases(s, 5);
    CHECK(countKind(p5, HeapPhaseKind::Merge) == 0 && countKind(p5, HeapPhaseKind::NoMerge) == 1);
    // free(A3): merges with A1's block, then stops at A2
    std::vector<HeapPhase> p6 = heapPhases(s, 6);
    CHECK(countKind(p6, HeapPhaseKind::Merge) == 1 && countKind(p6, HeapPhaseKind::NoMerge) == 1);
    // last free: recursive merging back to one block
    std::vector<HeapPhase> p8 = heapPhases(s, 8);
    CHECK(countKind(p8, HeapPhaseKind::Merge) == 2 &&   // 256+256 -> 512, 512+512 -> 1024
           s.steps[8].blocks.size() == 1 && s.steps[8].blocks[0].size == 1024);
    // adjacent equal-sized free blocks that are NOT buddies stay apart (@64 and @128, 64 B each)
    HeapSimSession n = runHeapActions(cfgOf(HeapFamily::Buddy, FitAlgo::First),
                                      {heapMalloc(40), heapMalloc(40), heapMalloc(40), heapMalloc(40), heapFree(2), heapFree(3)});
    checkSession(n);
    bool f64 = false, f128 = false;
    for (const HeapBlock& b : n.steps.back().blocks) {
        if (b.offset == 64 && b.free && b.size == 64) f64 = true;
        if (b.offset == 128 && b.free && b.size == 64) f128 = true;
    }
    CHECK(f64 && f128 && countKind(heapPhases(n, 6), HeapPhaseKind::Merge) == 0);
    // buddy realloc: shrink releases halves in place, grow moves
    HeapSimSession r = runHeapActions(cfgOf(HeapFamily::Buddy, FitAlgo::First), {heapMalloc(200), heapRealloc(1, 10), heapRealloc(1, 300)});
    checkSession(r);
    CHECK(r.steps[2].outcome == "shrunk in place" && countKind(heapPhases(r, 2), HeapPhaseKind::Split) == 3);
    CHECK(r.steps[3].outcome == "moved" && firstKind(heapPhases(r, 3), HeapPhaseKind::Copy) != nullptr);
}

static void testWarnings() {
    HeapSimSession s = runHeapActions(cfgOf(HeapFamily::FreeList, FitAlgo::First),
                                      {heapMalloc(32), heapFree(1), heapFree(1), heapFree(9), heapRealloc(1, 10), heapMalloc(5000), heapCalloc(2, 8)});
    checkSession(s);
    CHECK(s.steps[3].warning == "Invalid free: A1 was already freed");
    CHECK(s.steps[4].warning == "Invalid free: A9 was never allocated");
    CHECK(s.steps[5].warning == "Invalid resize: A1 is not allocated");
    CHECK(!s.steps[6].result.ok && s.steps[6].warning.find("Allocation failed") == 0);
    CHECK(s.steps[7].result.ok && s.steps[7].block == 2);             // ids continue after failures
    CHECK(heapActionText(heapCalloc(4, 25)) == "calloc(4, 25)" && heapActionText(heapRealloc(3, 9)) == "realloc(A3, 9)");
    CHECK_THROWS(runHeapActions(cfgOf(HeapFamily::Buddy, FitAlgo::First, 1000), {}), std::invalid_argument);
    // statistics: empty heap
    HeapStats e = heapStats(s.steps[0], 1024);
    CHECK(e.freeBytes == 1024 && e.occupied == 0 && e.freeBlocks == 1 && e.extFrag == 0 && e.largestRequest == 1008);
}

int main() {
    testSamples();
    testFitPolicies();
    testSplitCoalesce();
    testCallocRealloc();
    testBuddy();
    testWarnings();
    return report("test_heapanim");
}
