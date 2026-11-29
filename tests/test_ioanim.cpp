// test_ioanim.cpp - the I/O animation script (core/ioanim.*) is derived exactly from the engine:
// packet routes per mode (DMA data never passes through the CPU, polling never uses IRQs or DMA),
// one RAM arrival per unit in order, buffer / RAM contents equal the engine state, poll replies
// match the device status, one IRQ delivery per serviced interrupt, valid timing windows, the
// hand-traced 2-unit example, the three samples and determinism.
#include <string>
#include "check.h"
#include "ioanim.h"

static bool hasNode(const IoPacket& p, IoNode n) {
    for (IoNode x : p.path) if (x == n) return true;
    return false;
}
static bool samePath(const IoPacket& p, std::vector<IoNode> v) { return p.path == v; }

// Every structural rule for one run; returns the number of violated rules (0 = all fine).
static int checkRun(const IoResult& r) {
    int bad = 0;
    auto rule = [&](bool ok, const char* what) {
        if (!ok) { ++bad; std::printf("  rule broken (%s, %s, N=%d)\n", what, ioModeName(r.mode), r.params.units); }
    };
    std::vector<IoFrame> fr = ioFrames(r);
    rule(fr.size() == r.ticks.size(), "one frame per tick");
    std::vector<int> arrivals;
    int produced = 0, polls = 0, irqToCpu = 0, dmaCmds = 0;
    for (size_t i = 0; i < fr.size(); ++i) {
        const IoFrame& f = fr[i];
        const IoTick& k = r.ticks[i];
        rule(f.tick == k.t && f.cpu == k.cpu, "frame matches tick");
        rule((int)f.bufferUnits.size() == k.buffer, "buffer contents = engine buffer");
        rule((int)f.ramUnits.size() == k.ram && f.transferred == k.ram && f.remaining == r.params.units - k.ram, "RAM = engine RAM");
        for (int j = 0; j < k.ram; ++j) rule(f.ramUnits[j] == r.ramData[j], "RAM ids in order");
        rule(!f.cpuState.empty() && !f.explanation.empty() && !f.deviceStatus.empty() && !f.busActivity.empty(), "texts");
        for (const IoPacket& p : f.packets) {
            rule(!p.path.empty() && !p.label.empty(), "packet has a route and a label");
            rule(0 <= p.t0 && p.t0 < p.t1 && p.t1 <= 1 && 0 <= p.p0 && p.p0 <= p.p1 && p.p1 <= 1, "timing window");
            switch (p.kind) {
                case PacketKind::Data:
                    if (p.path.front() == IoNode::Device) {
                        rule(samePath(p, {IoNode::Device, IoNode::Controller}), "device -> controller");
                        rule(p.unit == ++produced, "units produced in order");
                    } else if (p.path.back() == IoNode::RAM && p.p1 == 1.0) {
                        arrivals.push_back(p.unit);
                    }
                    if (r.mode == IoMode::DMA) rule(!hasNode(p, IoNode::CPU), "DMA data never passes through the CPU");
                    else rule(!hasNode(p, IoNode::DMA), "CPU-copied data never uses the DMA controller");
                    rule(p.label == "D" + std::to_string(p.unit), "data label Dn");
                    break;
                case PacketKind::PollRequest:
                    ++polls;
                    rule(r.mode == IoMode::Polling && samePath(p, {IoNode::CPU, IoNode::Controller}), "poll request route");
                    break;
                case PacketKind::PollReply:
                    rule(r.mode == IoMode::Polling && samePath(p, {IoNode::Controller, IoNode::CPU}), "poll reply route");
                    rule(p.positive == (k.buffer > 0) && p.label == (p.positive ? "READY" : "BUSY"), "reply = device status");
                    break;
                case PacketKind::Irq:
                    rule(r.mode != IoMode::Polling, "no interrupts while polling");
                    rule(!hasNode(p, IoNode::DMA) || r.mode == IoMode::DMA, "IRQ from DMA only in DMA mode");
                    if (p.path.back() == IoNode::CPU) ++irqToCpu;
                    break;
                case PacketKind::DmaCommand:
                    ++dmaCmds;
                    rule(r.mode == IoMode::DMA && samePath(p, {IoNode::CPU, IoNode::DMA}), "DMA command route");
                    break;
            }
        }
        if (r.mode == IoMode::Polling) rule(!f.dmaActive && !f.irqWaiting, "polling: DMA and IRQ inactive");
    }
    rule(produced == r.params.units, "every unit produced once");
    rule((int)arrivals.size() == r.params.units, "every unit reaches RAM once");
    for (int j = 0; j < (int)arrivals.size(); ++j) rule(arrivals[j] == j + 1, "RAM arrivals in order");
    rule(polls == r.m.polls, "one poll request per engine poll");
    rule(irqToCpu == r.m.interrupts, "one IRQ delivery per interrupt");
    rule(r.mode != IoMode::DMA || dmaCmds == r.params.dmaSetup, "DMA setup spread over its ticks");
    rule(!fr.empty() && fr.back().complete && fr.back().remaining == 0, "last frame complete");
    return bad;
}

int main() {
    // Hand-traced example (test_io): N=2, R=3, P=2, C=1, I=1, S=2, E=1, D=1.
    IoParams p;
    p.units = 2;
    p.cpuWork = 100;
    IoResult poll = runIo(IoMode::Polling, p), intr = runIo(IoMode::Interrupt, p), dma = runIo(IoMode::DMA, p);
    std::vector<IoFrame> fp = ioFrames(poll), fi = ioFrames(intr), fd = ioFrames(dma);
    // Polling PUPUPCPC: t0 poll BUSY, t3 D1 produced, t4 poll READY, t5 copy D1 controller -> CPU -> RAM.
    CHECK(fp[0].packets.size() == 2 && fp[0].packets[1].label == "BUSY" && fp[0].cpuState == "Checking device");
    CHECK(fp[3].packets.size() == 1 && fp[3].packets[0].label == "D1" && fp[3].bufferUnits == std::vector<int>{1});
    CHECK(fp[4].packets.size() == 2 && fp[4].packets[1].label == "READY" && fp[4].packets[1].positive);
    CHECK(fp[5].packets.size() == 1 && samePath(fp[5].packets[0], {IoNode::Controller, IoNode::CPU, IoNode::RAM}));
    CHECK(fp[5].ramUnits == std::vector<int>{1} && fp[5].bufferUnits.empty());
    CHECK(fp[0].explanation.find("wasted") != std::string::npos);
    // Interrupt UUUICUIC: t3 the device produces D1, raises an IRQ and the CPU takes it in the same tick.
    CHECK(fi[3].packets.size() == 3 && fi[3].packets[1].kind == PacketKind::Irq && fi[3].packets[2].kind == PacketKind::Irq);
    CHECK(samePath(fi[3].packets[1], {IoNode::Controller, IoNode::IntCtrl}) && samePath(fi[3].packets[2], {IoNode::IntCtrl, IoNode::CPU}));
    CHECK(fi[3].packets[1].t1 <= fi[3].packets[2].t0 + 0.05 && fi[3].cpuState == "Interrupt service");
    CHECK(fi[4].cpuState == "Data transfer" && fi[4].ramUnits == std::vector<int>{1});
    CHECK(fi[2].cpuState == "Working" && fi[2].explanation.find("does not check") != std::string::npos);
    // DMA SSUUUUUD: setup in two halves, D1 at t3 straight into RAM after it is produced, completion IRQ.
    CHECK(fd[0].packets.size() == 1 && fd[0].packets[0].kind == PacketKind::DmaCommand && fd[0].packets[0].p1 == 0.5);
    CHECK(fd[0].packets[0].holds() && fd[1].packets[0].p0 == 0.5 && !fd[1].packets[0].holds());
    CHECK(fd[3].packets.size() == 2 && samePath(fd[3].packets[1], {IoNode::Controller, IoNode::RAM}) && fd[3].packets[1].t0 >= 0.4);
    CHECK(fd[3].cpuState == "Working" && fd[3].explanation.find("directly to memory") != std::string::npos);
    CHECK(fd[6].irqWaiting && fd[6].packets.back().label == "DONE" && samePath(fd[6].packets.back(), {IoNode::DMA, IoNode::IntCtrl}));
    CHECK(fd[7].cpuState == "Completion interrupt" && !fd[7].irqWaiting && fd[7].complete);
    CHECK(fd[7].explanation.find("Transfer complete") != std::string::npos);
    for (const IoResult* r : {&poll, &intr, &dma}) CHECK(checkRun(*r) == 0);

    // Initial frame
    IoFrame f0 = ioInitialFrame(dma);
    CHECK(f0.packets.empty() && f0.remaining == 2 && f0.explanation.find("DMA") != std::string::npos);

    // Components per mode
    CHECK(!ioNodeUsed(IoMode::Polling, IoNode::DMA) && !ioNodeUsed(IoMode::Polling, IoNode::IntCtrl));
    CHECK(ioNodeUsed(IoMode::Interrupt, IoNode::IntCtrl) && !ioNodeUsed(IoMode::Interrupt, IoNode::DMA));
    CHECK(ioNodeUsed(IoMode::DMA, IoNode::DMA) && ioNodeUsed(IoMode::DMA, IoNode::IntCtrl) && ioNodeUsed(IoMode::DMA, IoNode::RAM));

    // The three samples, every mode, every unit count the GUI offers (1..16)
    std::vector<IoPreset> s = ioSamples();
    CHECK(s.size() == 3 && s[0].name == "Basic Data Transfer" && s[1].name == "Slow Device" && s[2].name == "Bulk Data Transfer");
    CHECK(s[0].params.units == 4);
    int broken = 0;
    for (const IoPreset& sp : s)
        for (int n = 1; n <= 16; ++n) {
            IoParams q = sp.params;
            q.units = n;
            for (IoMode m : {IoMode::Polling, IoMode::Interrupt, IoMode::DMA}) broken += checkRun(runIo(m, q));
        }
    CHECK(broken == 0);

    // Multi-tick copy (C = 2): read into the CPU, then write to RAM; the unit is held in between.
    IoResult b = runIo(IoMode::Polling, s[0].params);
    std::vector<IoFrame> fb = ioFrames(b);
    int reads = 0, writes = 0;
    for (const IoFrame& f : fb)
        for (const IoPacket& pk : f.packets) {
            if (pk.kind == PacketKind::Data && samePath(pk, {IoNode::Controller, IoNode::CPU})) { ++reads; CHECK(f.heldByCpu == pk.unit && pk.holds()); }
            if (samePath(pk, {IoNode::CPU, IoNode::RAM})) ++writes;
        }
    CHECK(reads == 4 && writes == 4);
    // Bulk sample: DMA with cycle stealing, 2 ticks per unit -> each unit covers its route in two halves,
    // and the CPU waits on exactly the DMA bus cycles.
    IoResult bd = runIo(IoMode::DMA, s[2].params);
    std::vector<IoFrame> fbd = ioFrames(bd);
    int halves = 0, waits = 0;
    for (const IoFrame& f : fbd) {
        for (const IoPacket& pk : f.packets)
            if (pk.kind == PacketKind::Data && samePath(pk, {IoNode::Controller, IoNode::RAM}) && pk.p1 == 0.5) ++halves;
        if (f.cpuState == "Waiting for bus") { ++waits; CHECK(f.bus == BusUse::DMA); }
    }
    CHECK(halves == 12 && waits == bd.m.stall && waits > 0);
    // Slow device: polling shows many wasted checks (BUSY replies)
    int busy = 0;
    for (const IoFrame& f : ioFrames(runIo(IoMode::Polling, s[1].params)))
        for (const IoPacket& pk : f.packets) busy += pk.kind == PacketKind::PollReply && !pk.positive;
    CHECK(busy >= 10);
    // Comparison on the samples is the engine's own (nothing hard-coded): DMA useful > interrupt useful
    // for Basic and Bulk, and polling makes the most status checks.
    for (int i : {0, 2}) {
        std::vector<IoResult> c = compareIo(s[i].params);
        CHECK(c.size() == 3 && c[2].m.useful > c[1].m.useful && c[0].m.polls > 0 && c[1].m.polls == 0 && c[2].m.copy == 0);
    }

    // Determinism: the script is a pure function of the trace
    std::vector<IoFrame> a1 = ioFrames(runIo(IoMode::Interrupt, s[2].params)), a2 = ioFrames(runIo(IoMode::Interrupt, s[2].params));
    bool same = a1.size() == a2.size();
    for (size_t i = 0; same && i < a1.size(); ++i)
        same = a1[i].explanation == a2[i].explanation && a1[i].packets.size() == a2[i].packets.size() && a1[i].ramUnits == a2[i].ramUnits;
    CHECK(same);
    return report("test_ioanim");
}
