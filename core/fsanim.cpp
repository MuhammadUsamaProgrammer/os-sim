// fsanim.cpp - allocation and recovery animations derived from the VirtualFs engine (see fsanim.h).
#include "fsanim.h"
#include <algorithm>
#include <stdexcept>

namespace {
const int kMeta = 4;                                   // blocks 0..3 are metadata (vfs.cpp)

// Block cells of a disk as "before" state: metadata, free, or used by a file (labelled).
void baseCells(const VirtualFs& fs, const std::vector<std::string>& letter, FsAnimStep& st) {
    int n = fs.blockCount();
    st.cells.assign(n, Cell::Free);
    st.labels.assign(n, "");
    for (int b = 0; b < n; ++b) {
        const Block& bl = fs.blocks()[b];
        if (bl.kind == BlockKind::Meta) { st.cells[b] = Cell::Meta; st.labels[b] = b == 0 ? "SB" : b == 1 ? "map" : "ino"; }
        else if (bl.kind != BlockKind::Free) {
            st.cells[b] = Cell::Used;
            st.labels[b] = bl.owner >= 0 && bl.owner < (int)letter.size() ? letter[bl.owner] : "";
        }
    }
}

std::string range(int a, int b) { return a == b ? std::to_string(a) : std::to_string(a) + "-" + std::to_string(b); }
}

// Files A..I are created one after another (the engine fills the disk from block 4 upwards):
// A 4-6 | B 7-8 | C 9-12 | D 13-15 | E 16-17 | F 18-21 | G 22-25 | H 26-27 | I 28-31,
// then B, D, F and H are deleted, so the free runs are 7-8, 13-15, 18-21 and 26-27 (2, 3, 4, 2).
VirtualFs allocationDemoDisk(AllocStrategy s) {
    VirtualFs fs(32, 64, s);
    fs.setCurrentUser(0);
    const int runs[] = {3, 2, 4, 3, 2, 4, 4, 2, 4};       // A B C D E F G H I
    const char* names[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I"};
    int payload = fs.payloadPerBlock();
    for (int i = 0; i < 9; ++i) {
        int data = runs[i] - (s == AllocStrategy::Indexed ? 1 : 0);   // the index block is part of the run
        fs.create(std::string("/") + names[i], 0644, std::string((size_t)data * payload, names[i][0]));
    }
    for (const char* d : {"/B", "/D", "/F", "/H"}) fs.unlink(d);
    return fs;
}

AllocAnimation animateAllocation(AllocStrategy s, int dataBlocks) {
    if (dataBlocks < 1 || dataBlocks > 16) throw std::invalid_argument("the file needs 1 to 16 data blocks");
    AllocAnimation a;
    a.strategy = s;
    a.required = dataBlocks;
    VirtualFs fs = allocationDemoDisk(s);
    a.blockSize = fs.blockSize();
    a.payloadPerBlock = fs.payloadPerBlock();
    // file letters by inode
    std::vector<std::string> letter(fs.inodes().size());
    for (const Inode& n : fs.inodes())
        if (n.used && n.type == FileType::Regular) { std::string p = fs.pathOf(n.id); if (p.size() > 1) letter[n.id] = p.substr(1); }
    FsAnimStep base;
    baseCells(fs, letter, base);
    int n = fs.blockCount();
    auto isFree = [&](int b) { return fs.blocks()[b].kind == BlockKind::Free; };
    for (int b = kMeta; b < n; ++b) if (isFree(b)) ++a.freeBefore;
    int indexNeed = s == AllocStrategy::Indexed ? 1 : 0;
    std::vector<FsAnimStep>& st = a.steps;
    auto push = [&](const FsAnimStep& x) { st.push_back(x); };
    FsAnimStep cur = base;
    cur.text = std::string(allocStrategyName(s)) + " allocation: the new file needs " + std::to_string(dataBlocks) + " data block(s)" +
               (indexNeed ? " plus 1 index block" : "") + ". The disk has " + std::to_string(a.freeBefore) + " free blocks (white).";
    push(cur);

    std::vector<int> planned;                 // blocks the trace decides on (index first for indexed)
    std::string failReason;
    if (s == AllocStrategy::Contiguous) {
        // first fit: scan the free runs from block 4 (same loop as VirtualFs::findFree)
        bool found = false;
        int largest = 0;
        for (int b = kMeta; b + dataBlocks <= n && !found; ++b) {
            if (!isFree(b)) {
                FsAnimStep x = cur;
                x.cells[b] = Cell::Scan;
                x.focus = b;
                x.text = "Block " + std::to_string(b) + " is used by file " + x.labels[b] + ": no run can start here.";
                push(x);
                continue;
            }
            int k = 0;
            while (k < dataBlocks && b + k < n && isFree(b + k)) ++k;
            largest = std::max(largest, k);
            FsAnimStep x = cur;
            for (int j = 0; j < k; ++j) x.cells[b + j] = Cell::Candidate;
            x.focus = b;
            if (k == dataBlocks) {
                x.text = "Free run " + range(b, b + k - 1) + " has " + std::to_string(k) + " consecutive blocks: big enough (first fit).";
                for (int j = 0; j < k; ++j) planned.push_back(b + j);
                found = true;
            } else {
                x.text = "Free run starting at block " + std::to_string(b) + " has only " + std::to_string(k) + " consecutive block(s): too small.";
            }
            push(x);
            b += k;                            // continue after the run (as the engine does)
        }
        if (!found) {
            int run = 0;
            largest = 0;
            for (int b = kMeta; b < n; ++b) { run = isFree(b) ? run + 1 : 0; largest = std::max(largest, run); }
            failReason = "no run of " + std::to_string(dataBlocks) + " consecutive free blocks: " + std::to_string(a.freeBefore) +
                         " blocks are free in total, but the largest run is " + std::to_string(largest) + " (external fragmentation)";
        }
    } else {
        // linked / indexed: take the lowest free blocks one by one (index block first)
        int want = dataBlocks + indexNeed;
        FsAnimStep x = cur;
        for (int b = kMeta; b < n && (int)planned.size() < want; ++b) {
            if (!isFree(b)) {
                FsAnimStep y = x;
                y.cells[b] = Cell::Scan;
                y.focus = b;
                y.text = "Block " + std::to_string(b) + " is used by file " + y.labels[b] + ": skip it.";
                push(y);
                continue;
            }
            bool idx = indexNeed && planned.empty();
            planned.push_back(b);
            x.cells[b] = idx ? Cell::Index : Cell::Allocated;
            x.labels[b] = idx ? "idx" : std::to_string((int)planned.size() - 1 - indexNeed);
            x.focus = b;
            x.text = idx ? "Block " + std::to_string(b) + " is free: it becomes the INDEX block (it will hold the block numbers)."
                         : "Block " + std::to_string(b) + " is free: it becomes logical block " + x.labels[b] + " of the file" +
                               (s == AllocStrategy::Linked ? " (any free block will do - no need to be next to the others)." : ".");
            push(x);
        }
        if ((int)planned.size() < want)
            failReason = std::to_string(want) + " free blocks are needed but only " + std::to_string(a.freeBefore) + " are free";
    }

    // The engine performs the real allocation; the trace must agree with it.
    FsResult r = fs.create("/new", 0644, std::string((size_t)dataBlocks * a.payloadPerBlock, 'N'));
    a.ok = r.ok();
    if (a.ok) {
        const Inode* f = fs.inode(r.value);
        a.blocks = f->blocks;
        a.indexBlock = f->indexBlock;
        std::vector<int> engine;
        if (f->indexBlock >= 0) engine.push_back(f->indexBlock);
        engine.insert(engine.end(), f->blocks.begin(), f->blocks.end());
        if (engine != planned) throw std::logic_error("allocation trace disagrees with the engine");
        a.allocatedBlocks = (int)engine.size();
        FsAnimStep fin = cur;
        for (size_t i = 0; i < a.blocks.size(); ++i) { fin.cells[a.blocks[i]] = Cell::Allocated; fin.labels[a.blocks[i]] = std::to_string(i); }
        if (a.indexBlock >= 0) { fin.cells[a.indexBlock] = Cell::Index; fin.labels[a.indexBlock] = "idx"; }
        if (s == AllocStrategy::Linked) {
            // pointer steps from the engine's next pointers
            for (size_t i = 0; i < a.blocks.size(); ++i) {
                int b = a.blocks[i], nx = fs.blocks()[b].next;
                FsAnimStep y = fin;
                y.arrows = st.back().arrows;
                if (nx >= 0) y.arrows.push_back({b, nx});
                y.focus = b;
                y.text = nx >= 0 ? "Block " + std::to_string(b) + " stores a pointer to the next block " + std::to_string(nx) + "."
                                 : "Block " + std::to_string(b) + " is the last block: its next pointer is -1 (end of file).";
                push(y);
            }
            fin.arrows = st.back().arrows;
        } else if (s == AllocStrategy::Indexed) {
            for (size_t i = 0; i < a.blocks.size(); ++i) {
                FsAnimStep y = fin;
                y.arrows = st.back().arrows;
                y.arrows.push_back({a.indexBlock, a.blocks[i]});
                y.focus = a.blocks[i];
                y.text = "Index entry " + std::to_string(i) + ": logical block " + std::to_string(i) + " -> physical block " + std::to_string(a.blocks[i]) + ".";
                push(y);
            }
            fin.arrows = st.back().arrows;
        }
        for (int b = kMeta; b < n; ++b) if (fs.blocks()[b].kind == BlockKind::Free) ++a.freeAfter;
        std::string where;
        for (size_t i = 0; i < a.blocks.size(); ++i) where += (i ? ", " : "") + std::to_string(a.blocks[i]);
        a.result = "Allocated: data blocks " + where + (a.indexBlock >= 0 ? " + index block " + std::to_string(a.indexBlock) : "") +
                   "; " + std::to_string(a.freeAfter) + " blocks remain free.";
        fin.text = a.result;
        push(fin);
    } else {
        if (!planned.empty() && s == AllocStrategy::Contiguous) throw std::logic_error("allocation trace found space the engine refused");
        a.freeAfter = a.freeBefore;
        a.result = "Allocation failed: " + (failReason.empty() ? r.message : failReason) + ".";
        FsAnimStep fin = cur;
        for (int b = kMeta; b < n; ++b) if (fin.cells[b] == Cell::Free) fin.cells[b] = Cell::Failed;
        fin.text = a.result + " The disk is unchanged.";
        push(fin);
    }
    return a;
}

// =================================================================== recovery

const char* recoveryScenarioName(RecoveryScenario s) {
    switch (s) {
        case RecoveryScenario::FullyRecoverable: return "Fully Recoverable";
        case RecoveryScenario::PartiallyRecoverable: return "Partially Recoverable";
        case RecoveryScenario::Unrecoverable: return "Unrecoverable";
    }
    return "?";
}

RecoveryAnimation animateRecovery(RecoveryScenario sc) {
    RecoveryAnimation a;
    a.scenario = sc;
    loadRecoveryPreset(a.fs, (int)sc);               // presets 0, 1, 2 = intact, partially, fully overwritten
    const VirtualFs& fs = a.fs;
    const DeletedRecord* rec = nullptr;
    for (const DeletedRecord& d : fs.deleted()) if (d.path == "/home/alice/notes.txt") rec = &d;
    if (!rec) throw std::logic_error("recovery scenario without a deleted record");
    a.recordId = rec->id;
    a.fileName = rec->path;
    a.fileSize = rec->size;
    a.report = fs.analyse(rec->id);
    a.percent = a.report.totalBytes > 0 ? a.report.recoverableBytes * 100 / a.report.totalBytes : 100;
    int payload = rec->strategy == AllocStrategy::Linked ? fs.blockSize() - 4 : fs.blockSize();
    auto bytesIn = [&](size_t logical) { return std::min(payload, rec->size - (int)logical * payload); };

    // the disk around the file: metadata, other files (by first letter of their name), free
    std::vector<std::string> letter(fs.inodes().size());
    for (const Inode& n : fs.inodes())
        if (n.used && n.type == FileType::Regular) {
            std::string p = fs.pathOf(n.id);
            letter[n.id] = p.empty() ? "" : std::string(1, (char)std::toupper(p[p.find_last_of('/') + 1]));
        }
    FsAnimStep base;
    baseCells(fs, letter, base);
    std::vector<FsAnimStep>& st = a.steps;
    std::string name = rec->path.substr(rec->path.find_last_of('/') + 1);

    // 1. the original file (from the deleted record: its blocks in logical order)
    FsAnimStep s1 = base;
    for (size_t i = 0; i < rec->blocks.size(); ++i) { s1.cells[rec->blocks[i]] = Cell::Original; s1.labels[rec->blocks[i]] = std::to_string(i); }
    s1.text = "The file " + rec->path + " (" + std::to_string(rec->size) + " bytes) occupies " + std::to_string(rec->blocks.size()) +
              " blocks (blue). The last block holds only " + std::to_string(bytesIn(rec->blocks.size() - 1)) + " bytes of it.";
    st.push_back(s1);
    // 2. deleted: blocks free, bytes still there
    FsAnimStep s2 = s1;
    for (int b : rec->blocks) s2.cells[b] = Cell::Deleted;
    s2.text = "The file is deleted: its name is removed and its blocks are marked FREE (orange). The old bytes are still on the disk.";
    st.push_back(s2);
    // 3. reuse: blocks whose generation changed were reallocated to another file
    FsAnimStep s3 = s2;
    int reused = 0;
    for (size_t i = 0; i < rec->blocks.size(); ++i) {
        int b = rec->blocks[i];
        if (fs.blocks()[b].gen == rec->gens[i]) continue;
        ++reused;
        s3.cells[b] = Cell::Overwritten;
        const Block& bl = fs.blocks()[b];
        std::string by = bl.owner >= 0 ? fs.pathOf(bl.owner) : "another file";
        s3.labels[b] = std::to_string(i);
        s3.focus = b;
        s3.text = "A new file (" + by + ") is written and reuses free block " + std::to_string(b) + ": the old data in it is overwritten (red).";
        st.push_back(s3);
    }
    if (reused == 0) {
        FsAnimStep x = s2;
        x.text = "No new file has reused the freed blocks: all old data is still there.";
        st.push_back(x);
    }
    // 4. recovery scan block by block (VirtualFs::analyse evidence)
    FsAnimStep scan = st.back();
    for (const BlockEvidence& e : a.report.blocks) {
        scan.focus = e.block;
        int bytes = bytesIn(e.logical);
        if (e.intact) {
            scan.cells[e.block] = Cell::Recovered;
            scan.text = "Scan block " + std::to_string(e.block) + " (part " + std::to_string(e.logical) + "): unchanged since the deletion - " +
                        std::to_string(bytes) + " bytes recoverable (green).";
        } else {
            scan.cells[e.block] = Cell::Overwritten;
            scan.text = "Scan block " + std::to_string(e.block) + " (part " + std::to_string(e.logical) + "): reused by another file - " +
                        std::to_string(bytes) + " bytes lost (red).";
        }
        st.push_back(scan);
    }
    // 5. result
    FsAnimStep res = scan;
    res.focus = -1;
    std::string status = a.report.cls == RecoveryClass::Full ? "fully recoverable" :
                         a.report.cls == RecoveryClass::Partial ? "partially recoverable" : "unrecoverable";
    res.text = name + ": " + std::to_string(a.report.recoverableBytes) + " of " + std::to_string(a.report.totalBytes) + " bytes recovered (" +
               std::to_string(a.percent) + " %) - " + status + (a.report.verified ? "; the content matches the original checksum." : ".");
    st.push_back(res);
    return a;
}

FsResult restoreRecovered(RecoveryAnimation& a) {
    std::string base = a.fileName.substr(a.fileName.find_last_of('/') + 1);
    std::string path = "/recovered/" + base;
    a.fs.setCurrentUser(0);
    for (int k = 1; a.fs.resolveAs(0, path, false).ok() && k < 1000; ++k) path = "/recovered/" + std::to_string(k) + "-" + base;
    FsResult r = a.fs.restore(a.report, path);
    if (r.ok()) r.data = path;
    return r;
}
