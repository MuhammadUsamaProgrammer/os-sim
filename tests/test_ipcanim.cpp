// test_ipcanim.cpp - automatic IPC scenarios and their animation script (core/ipcanim.*):
// every mechanism / subtype / blocking variant delivers exactly what was sent, packets follow the
// mechanism's path, queue / pipe / segment contents match the engine, blocking and waking appear,
// pipe EOF, both processes use the same shared bytes at different addresses, comparison values
// come from the engine, validation and determinism.
#include <string>
#include "check.h"
#include "ipcanim.h"

static int countKind(const std::vector<IpcFrame>& f, IpcStepKind k) {
    int n = 0;
    for (const IpcFrame& x : f) n += x.kind == k;
    return n;
}

// Structural rules for one scenario; returns the number of broken rules.
static int checkRun(const IpcScenario& sc) {
    int bad = 0;
    auto rule = [&](bool ok, const char* what) {
        if (!ok) { ++bad; std::printf("  rule broken (%s, %s, \"%s\")\n", what, ipcScenarioName(sc).c_str(), sc.message.c_str()); }
    };
    IpcSim sim = ipcRun(sc);
    std::vector<IpcFrame> fr = ipcFrames(sc, sim);
    rule(fr.size() == sim.trace().size(), "one frame per engine snapshot");
    rule(fr.front().kind == IpcStepKind::Start && !fr.front().explanation.empty(), "start frame");
    rule(fr.back().complete && fr.back().status == "Completed successfully", "completes");
    rule(fr.back().received == fr.back().sent && !fr.back().sent.empty(), "received == sent");
    std::string expect = sc.message;
    if (sc.mode == IpcMode::MessagePassing) {
        expect.clear();
        for (const std::string& m : sc.messages) expect += (expect.empty() ? "" : " ") + m;
    }
    rule(fr.back().sent == expect, "sent == the message");
    int queueMax = 0;
    for (size_t i = 0; i < fr.size(); ++i) {
        const IpcFrame& f = fr[i];
        const IpcSnapshot& s = sim.trace()[i];
        rule(!f.failed && !s.failed, "no failed operation");
        rule(!f.explanation.empty() && !f.status.empty() && !f.state[0].empty() && !f.state[1].empty(), "texts");
        for (int p = 0; p < 2; ++p) rule(s.procs[p].blocked == (f.state[p].rfind("Blocked", 0) == 0), "blocked state label = engine");
        queueMax = std::max(queueMax, (int)s.queue.size());
        for (const IpcPacket& pk : f.packets) {
            rule(0 <= pk.t0 && pk.t0 < pk.t1 && pk.t1 <= 1, "timing window");
            switch (pk.kind) {
                case IpcPacketKind::Message:
                    rule(sc.mode == IpcMode::MessagePassing, "messages only in message passing");
                    rule((pk.from == 0 && pk.to == -1) || (pk.from == -1 && pk.to == 1), "A -> kernel queue -> B");
                    if (pk.from == 0) rule(pk.slot == (int)s.queue.size() - 1 && s.queue.back().text == pk.label, "send lands at the queue tail");
                    if (pk.to == 1) rule(s.procs[1].lastData == pk.label, "B holds the received message");
                    break;
                case IpcPacketKind::Bytes:
                    rule(sc.mode == IpcMode::Pipe, "byte groups only in pipes");
                    rule((pk.from == 0 && pk.to == -1) || (pk.from == -1 && pk.to == 1), "write end -> buffer -> read end");
                    if (pk.from == 0) rule(s.pipeBuf.substr(pk.slot, pk.count) == pk.label, "written bytes at the buffer tail");
                    if (pk.to == 1) rule((int)pk.label.size() <= kIpcPipeChunk && s.procs[1].lastData == pk.label, "read piece <= 4 bytes");
                    break;
                case IpcPacketKind::Store:
                case IpcPacketKind::Load:
                    rule(sc.mode == IpcMode::SharedMemory, "stores / loads only in shared memory");
                    rule(s.shmBytes.substr(pk.slot, pk.count) == pk.label, "cells hold the bytes");
                    break;
                case IpcPacketKind::Attach:
                case IpcPacketKind::Detach:
                    rule(sc.mode == IpcMode::SharedMemory && pk.to == -1, "attach / detach links to the segment");
                    break;
            }
        }
    }
    if (sc.mode == IpcMode::MessagePassing) rule(queueMax <= sim.config().queueCapacity, "queue never exceeds capacity");
    if (sc.mode == IpcMode::Pipe) {
        rule(countKind(fr, IpcStepKind::Eof) == 1 && fr.back().kind == IpcStepKind::Eof, "pipe ends with one EOF");
        for (const IpcSnapshot& s : sim.trace()) rule((int)s.pipeBuf.size() <= sim.config().pipeCapacity, "pipe never exceeds capacity");
    }
    if (sc.blocking) rule(countKind(fr, IpcStepKind::Block) >= 1, "blocking variant blocks at least once");
    else rule(countKind(fr, IpcStepKind::Block) == 0, "basic variant never blocks");
    return bad;
}

int main() {
    // every mechanism, subtype and variant, several messages
    int broken = 0;
    for (const char* msg : {"HELLO", "HI", "HELLO FROM A", "a b c d e f", "X", "twenty-four bytes long!!"})
        for (IpcMode m : {IpcMode::SharedMemory, IpcMode::MessagePassing, IpcMode::Pipe})
            for (bool alt : {false, true})
                for (bool blk : {false, true}) broken += checkRun(ipcScenario(m, alt, msg, blk));
    CHECK(broken == 0);

    // shared memory: same bytes, different addresses, segment sized from the message, removed at the end
    IpcScenario shm = ipcScenario(IpcMode::SharedMemory, false, "HELLO", false);
    CHECK(shm.cfg.shmSize == 8 && !shm.blocking);
    IpcSim ss = ipcRun(shm);
    std::vector<IpcFrame> sf = ipcFrames(shm, ss);
    CHECK(countKind(sf, IpcStepKind::Create) == 1 && countKind(sf, IpcStepKind::Attach) == 2 && countKind(sf, IpcStepKind::Detach) == 2 &&
          countKind(sf, IpcStepKind::Remove) == 1 && countKind(sf, IpcStepKind::Write) == 1 && countKind(sf, IpcStepKind::Read) == 1);
    unsigned long long a0 = 0, a1 = 0;
    for (const IpcSnapshot& s : ss.trace()) {
        if (s.procs[0].attached) a0 = s.procs[0].attachAddr;
        if (s.procs[1].attached) a1 = s.procs[1].attachAddr;
    }
    CHECK(a0 && a1 && a0 != a1);
    CHECK(!ss.trace().back().shmExists);
    for (const IpcFrame& f : sf)
        if (f.kind == IpcStepKind::Read) CHECK(f.explanation.find("semaphore") != std::string::npos && f.packets[0].slot == 0 && f.packets[0].count == 5);
    CHECK(ipcScenario(IpcMode::SharedMemory, false, "HELLO WORLD", false).cfg.shmSize == 16);
    CHECK(ipcScenario(IpcMode::SharedMemory, false, "HELLO", true).blocking == false);   // no blocking in shared memory

    // message passing: one message per word, FIFO order, direct names the peer
    IpcScenario ind = ipcScenario(IpcMode::MessagePassing, false, "HELLO FROM A", false);
    CHECK(ind.messages.size() == 3 && ind.cfg.queueCapacity == 3 && !ind.cfg.direct);
    std::vector<IpcFrame> mf = ipcFrames(ind, ipcRun(ind));
    std::string order;
    for (const IpcFrame& f : mf) if (f.kind == IpcStepKind::Receive) order += f.packets[0].label + ",";
    CHECK(order == "HELLO,FROM,A,");
    IpcScenario dir = ipcScenario(IpcMode::MessagePassing, true, "HELLO", false);
    CHECK(dir.cfg.direct && dir.ops[0].peer == 1 && dir.ops.back().peer == 0);
    CHECK(ipcFrames(dir, ipcRun(dir))[1].explanation.find("to Process B") != std::string::npos);
    // blocking: B blocks on the empty queue, wakes on the first send; A blocks on the full queue
    IpcScenario mb = ipcScenario(IpcMode::MessagePassing, false, "HELLO FROM A", true);
    CHECK(mb.cfg.queueCapacity == 1);
    std::vector<IpcFrame> bf = ipcFrames(mb, ipcRun(mb));
    CHECK(bf[1].kind == IpcStepKind::Block && bf[1].actor == 1 && bf[1].state[1] == "Blocked: queue empty");
    bool aFull = false, wokeB = false, wokeA = false;
    for (const IpcFrame& f : bf) {
        aFull = aFull || f.state[0] == "Blocked: queue full";
        if (f.wake && f.kind == IpcStepKind::Receive) wokeB = true;
        if (f.wake && f.kind == IpcStepKind::Send) wokeA = true;
    }
    CHECK(aFull && wokeB && wokeA);

    // pipes: byte stream in 4-byte pieces, EOF after the write end closes
    IpcScenario pp = ipcScenario(IpcMode::Pipe, false, "HELLO", false);
    CHECK(pp.cfg.pipeCapacity == 16 && !pp.cfg.namedPipe);
    std::vector<IpcFrame> pf = ipcFrames(pp, ipcRun(pp));
    std::string pieces;
    for (const IpcFrame& f : pf) if (f.kind == IpcStepKind::Read) pieces += f.packets[0].label + "|";
    CHECK(pieces == "HELL|O|");
    CHECK(countKind(pf, IpcStepKind::Close) == 3);
    IpcScenario fifo = ipcScenario(IpcMode::Pipe, true, "HELLO", false);
    std::vector<IpcFrame> ff = ipcFrames(fifo, ipcRun(fifo));
    CHECK(fifo.cfg.namedPipe && ff[0].explanation.find("mkfifo") != std::string::npos && ff[1].explanation.find("FIFO") != std::string::npos);
    CHECK(pf[0].explanation.find("pipe()") != std::string::npos);
    // blocking pipe: reader blocks on empty (not EOF), writer blocks on full, both resume
    IpcScenario pb = ipcScenario(IpcMode::Pipe, false, "HELLO FROM A", true);
    CHECK(pb.cfg.pipeCapacity == 4);
    std::vector<IpcFrame> pbf = ipcFrames(pb, ipcRun(pb));
    bool readerEmpty = false, writerFull = false, readerWoke = false, writerWoke = false;
    for (const IpcFrame& f : pbf) {
        if (f.kind == IpcStepKind::Block && f.actor == 1) readerEmpty = f.explanation.find("not end of file") != std::string::npos;
        writerFull = writerFull || f.state[0] == "Blocked: pipe full";
        readerWoke = readerWoke || (f.wake && f.kind == IpcStepKind::Read);
        writerWoke = writerWoke || (f.wake && f.kind == IpcStepKind::Write);
    }
    CHECK(readerEmpty && writerFull && readerWoke && writerWoke);

    // comparison: from the engine, nothing hard-coded
    std::vector<IpcCompareRow> c = ipcCompare("HELLO");
    CHECK(c.size() == 3);
    CHECK(c[0].kernelCopyBytes == 0 && c[0].memoryBytes == 10 && c[0].delivered);       // 5 stored + 5 loaded
    CHECK(c[1].kernelCopyBytes == 10 && c[1].memoryBytes == 0 && c[1].delivered);       // copied in + out
    CHECK(c[2].kernelCopyBytes == 10 && c[2].delivered);
    CHECK(c[0].setupOps == 6 && c[1].setupOps == 0 && c[2].setupOps == 4);              // pipe: 3 closes + EOF
    CHECK(c[0].sync.find("semaphore") != std::string::npos);

    // validation and determinism
    CHECK_THROWS(ipcScenario(IpcMode::Pipe, false, "", false), std::invalid_argument);
    CHECK_THROWS(ipcScenario(IpcMode::Pipe, false, std::string(25, 'x'), false), std::invalid_argument);
    CHECK_THROWS(ipcScenario(IpcMode::MessagePassing, false, "   ", false), std::invalid_argument);
    CHECK(ipcScenario(IpcMode::Pipe, false, "\xC3\xA9t\xC3\xA9", false).message.size() == 5);   // UTF-8 bytes
    std::vector<IpcFrame> d1 = ipcFrames(pb, ipcRun(pb)), d2 = ipcFrames(pb, ipcRun(pb));
    bool same = d1.size() == d2.size();
    for (size_t i = 0; same && i < d1.size(); ++i) same = d1[i].explanation == d2[i].explanation && d1[i].received == d2[i].received;
    CHECK(same);
    return report("test_ipcanim");
}
