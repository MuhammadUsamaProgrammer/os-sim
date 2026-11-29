// test_fsanim.cpp - Storage & Files animations: every step derived from the VirtualFs engine.
#include <set>
#include "check.h"
#include "fsanim.h"

static const AllocStrategy kAll[] = {AllocStrategy::Contiguous, AllocStrategy::Linked, AllocStrategy::Indexed};

// Free / used pattern of the data area (blocks 4..31): 'f' = free, 'u' = used.
static std::string pattern(const VirtualFs& fs) {
    std::string p;
    for (int b = 4; b < fs.blockCount(); ++b) p += fs.blocks()[b].kind == BlockKind::Free ? 'f' : 'u';
    return p;
}

int main() {
    // ---------------------------------------------------------------- demonstration disk
    const std::string expect = "uuuffuuuufffuu" "ffffuuuuffuuuu";   // runs 7-8, 13-15, 18-21, 26-27
    for (AllocStrategy s : kAll) {
        VirtualFs fs = allocationDemoDisk(s);
        CHECK(fs.blockCount() == 32 && fs.strategy() == s);
        CHECK(pattern(fs) == expect);
        CHECK(fs.stats().free == 11 && fs.stats().largestFreeRun == 4);
        CHECK(fs.checkInvariants().empty());
    }
    // ---------------------------------------------------------------- contiguous: first fit, failure
    {
        AllocAnimation a = animateAllocation(AllocStrategy::Contiguous, 3);
        CHECK(a.ok && a.blocks == std::vector<int>({13, 14, 15}) && a.indexBlock == -1);   // run 7-8 is too small
        CHECK(a.allocatedBlocks == 3 && a.freeBefore == 11 && a.freeAfter == 8);
        bool sawTooSmall = false;
        for (const FsAnimStep& s : a.steps) if (s.text.find("too small") != std::string::npos) sawTooSmall = true;
        CHECK(sawTooSmall);
        for (const FsAnimStep& s : a.steps) CHECK(s.cells.size() == 32 && s.labels.size() == 32);
        AllocAnimation b = animateAllocation(AllocStrategy::Contiguous, 4);
        CHECK(b.ok && b.blocks == std::vector<int>({18, 19, 20, 21}));
        AllocAnimation c = animateAllocation(AllocStrategy::Contiguous, 5);
        CHECK(!c.ok && c.blocks.empty() && c.freeAfter == 11);
        CHECK(c.result.find("largest run is 4") != std::string::npos && c.result.find("11 blocks are free") != std::string::npos);
        CHECK(c.steps.back().cells[7] == Cell::Failed);
    }
    // ---------------------------------------------------------------- linked: lowest free blocks + engine pointers
    {
        AllocAnimation a = animateAllocation(AllocStrategy::Linked, 5);
        CHECK(a.ok && a.blocks == std::vector<int>({7, 8, 13, 14, 15}));
        const FsAnimStep& last = a.steps.back();
        { std::vector<std::pair<int, int>> want = {{7, 8}, {8, 13}, {13, 14}, {14, 15}}; CHECK(last.arrows == want); }
        CHECK(last.cells[13] == Cell::Allocated && last.labels[13] == "2");
        AllocAnimation full = animateAllocation(AllocStrategy::Linked, 11);
        CHECK(full.ok && full.freeAfter == 0);
        AllocAnimation over = animateAllocation(AllocStrategy::Linked, 12);
        CHECK(!over.ok && over.result.find("only 11") != std::string::npos);
    }
    // ---------------------------------------------------------------- indexed: index block first, mapping
    {
        AllocAnimation a = animateAllocation(AllocStrategy::Indexed, 4);
        CHECK(a.ok && a.indexBlock == 7 && a.blocks == std::vector<int>({8, 13, 14, 15}));
        CHECK(a.allocatedBlocks == 5 && a.freeAfter == 6);
        const FsAnimStep& last = a.steps.back();
        CHECK(last.cells[7] == Cell::Index && last.arrows.size() == 4);
        for (size_t i = 0; i < a.blocks.size(); ++i) CHECK(last.arrows[i] == std::make_pair(7, a.blocks[i]));
        CHECK(!animateAllocation(AllocStrategy::Indexed, 11).ok);           // 11 data + 1 index > 11 free
        CHECK(animateAllocation(AllocStrategy::Indexed, 10).ok);
    }
    // ---------------------------------------------------------------- determinism, validation
    {
        AllocAnimation a = animateAllocation(AllocStrategy::Linked, 6), b = animateAllocation(AllocStrategy::Linked, 6);
        CHECK(a.steps.size() == b.steps.size() && a.result == b.result);
        for (size_t i = 0; i < a.steps.size(); ++i) CHECK(a.steps[i].text == b.steps[i].text && a.steps[i].cells == b.steps[i].cells);
        CHECK_THROWS(animateAllocation(AllocStrategy::Linked, 0), std::invalid_argument);
        CHECK_THROWS(animateAllocation(AllocStrategy::Linked, 17), std::invalid_argument);
        for (AllocStrategy s : kAll)
            for (int n = 1; n <= 16; ++n) {
                AllocAnimation x = animateAllocation(s, n);   // the trace is checked against the engine inside
                CHECK(x.ok == (s == AllocStrategy::Contiguous ? n <= 4 : n + (s == AllocStrategy::Indexed) <= 11));
            }
    }
    // ---------------------------------------------------------------- recovery scenarios
    {
        RecoveryAnimation f = animateRecovery(RecoveryScenario::FullyRecoverable);
        RecoveryAnimation p = animateRecovery(RecoveryScenario::PartiallyRecoverable);
        RecoveryAnimation u = animateRecovery(RecoveryScenario::Unrecoverable);
        for (RecoveryAnimation* a : {&f, &p, &u}) {
            CHECK(a->fileName == "/home/alice/notes.txt" && a->fileSize > 0);
            CHECK(a->report.totalBytes == a->fileSize);
            CHECK(a->percent == a->report.recoverableBytes * 100 / a->report.totalBytes);
            CHECK(a->steps.size() >= 5 && a->steps.front().text.find("occupies") != std::string::npos);
            CHECK(a->fs.checkInvariants().empty());
            const DeletedRecord& d = a->fs.deleted()[a->recordId];
            for (int b : d.blocks) CHECK(a->steps[0].cells[b] == Cell::Original && a->steps[1].cells[b] == Cell::Deleted);
        }
        CHECK(f.report.cls == RecoveryClass::Full && f.percent == 100 && f.report.verified);
        CHECK(p.report.cls == RecoveryClass::Partial && p.percent > 0 && p.percent < 100);
        CHECK(u.report.cls == RecoveryClass::Unrecoverable && u.percent == 0 && u.report.recoverableBytes == 0);
        // byte-exact: the last block is only partly used, so the percentage is not "intact blocks / blocks"
        const DeletedRecord& d = p.fs.deleted()[p.recordId];
        int payload = p.fs.payloadPerBlock();
        CHECK(d.size % payload != 0);
        int intactBlocks = 0;
        for (const BlockEvidence& e : p.report.blocks) intactBlocks += e.intact;
        int expected = 0;
        for (const BlockEvidence& e : p.report.blocks) if (e.intact) expected += std::min(payload, d.size - e.logical * payload);
        CHECK(p.report.recoverableBytes == expected && intactBlocks == (int)d.blocks.size() - 1);
        // final step colours: green = intact, red = overwritten
        for (const BlockEvidence& e : p.report.blocks)
            CHECK(p.steps.back().cells[e.block] == (e.intact ? Cell::Recovered : Cell::Overwritten));
        for (const BlockEvidence& e : u.report.blocks) CHECK(u.steps.back().cells[e.block] == Cell::Overwritten);
        // restore: a new file in /recovered with a unique name, never overwriting
        FsResult r1 = restoreRecovered(f);
        FsResult r2 = restoreRecovered(f);
        CHECK(r1.ok() && r2.ok() && r1.data == "/recovered/notes.txt" && r2.data != r1.data);
        CHECK(f.fs.readFile(r1.data).data.size() == (size_t)f.fileSize);
        CHECK(f.fs.checkInvariants().empty());
        RecoveryAnimation f2 = animateRecovery(RecoveryScenario::FullyRecoverable);
        CHECK(f2.steps.size() == f.steps.size() && f2.percent == f.percent);
    }
    return report("test_fsanim");
}
