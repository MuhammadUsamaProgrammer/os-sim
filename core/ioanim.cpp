// ioanim.cpp - animation script derived from the I/O engine's tick trace (see ioanim.h).
#include "ioanim.h"

const char* ioNodeName(IoNode n) {
    switch (n) {
        case IoNode::Device: return "I/O Device";
        case IoNode::Controller: return "Device Controller";
        case IoNode::CPU: return "CPU";
        case IoNode::IntCtrl: return "Interrupt Controller";
        case IoNode::DMA: return "DMA Controller";
        case IoNode::RAM: return "RAM";
    }
    return "?";
}

// Polling uses neither interrupts nor DMA; interrupt-driven I/O does not use DMA.
bool ioNodeUsed(IoMode mode, IoNode node) {
    if (node == IoNode::DMA) return mode == IoMode::DMA;
    if (node == IoNode::IntCtrl) return mode != IoMode::Polling;
    return true;
}

bool IoPacket::holds() const {
    if (path.size() == 1 || p1 < 1.0) return true;
    return kind == PacketKind::Data && path.back() == IoNode::CPU;
}

std::string ioModeSummary(IoMode mode) {
    switch (mode) {
        case IoMode::Polling:
            return "Polling: the CPU keeps checking the device and copies every unit itself.";
        case IoMode::Interrupt:
            return "Interrupt-driven I/O: the CPU works until the device interrupts, then copies the unit.";
        case IoMode::DMA:
            return "DMA: the CPU programs the DMA controller, which moves the data directly into RAM.";
    }
    return "";
}

static std::string D(int unit) { return "D" + std::to_string(unit); }

static IoPacket packet(PacketKind kind, const std::string& label, std::vector<IoNode> path, double t0, double t1,
                       double p0 = 0, double p1 = 1, int unit = -1) {
    IoPacket p;
    p.kind = kind;
    p.label = label;
    p.path = std::move(path);
    p.t0 = t0;
    p.t1 = t1;
    p.p0 = p0;
    p.p1 = p1;
    p.unit = unit;
    return p;
}

// Buffer contents: units leave the controller in FIFO order and reach RAM in order
// (test_io checks this), so the buffer holds the newest `buffer` produced units.
static std::vector<int> bufferIds(int produced, int buffer) {
    std::vector<int> v;
    for (int u = produced - buffer + 1; u <= produced; ++u) v.push_back(u);
    return v;
}

static std::string deviceText(const IoTick& k, bool producedNow, int units) {
    if (k.dev == DevState::Stalled) return "Buffer full - device waiting";
    if (k.dev == DevState::Done && k.buffer == 0) return "Finished - all data sent";
    if (producedNow) return "Sent " + D(k.produced) + " to the controller";
    if (k.buffer > 0) return "Data ready - " + std::to_string(k.buffer) + " unit(s) buffered";
    if (k.produced < units) return "Busy - preparing " + D(k.produced + 1);
    return "Finished - all data sent";
}

IoFrame ioInitialFrame(const IoResult& r) {
    IoFrame f;
    f.tick = -1;
    f.cpuState = "Ready";
    f.deviceStatus = "Busy - preparing D1";
    f.busActivity = "Bus free";
    f.explanation = "Press Run or Next. " + ioModeSummary(r.mode);
    f.remaining = r.params.units;
    return f;
}

// Walks the engine trace once and describes every tick. Multi-tick activities are tracked with
// run counters that follow the engine's own rules (an ISR lasts isrCost ticks, a copy copyCost
// ticks, a DMA unit dmaRate ticks, the DMA setup dmaSetup ticks).
std::vector<IoFrame> ioFrames(const IoResult& r) {
    const IoParams& p = r.params;
    const IoMode mode = r.mode;
    std::vector<IoFrame> frames;
    IoTick prev;                                   // the state before tick 0
    prev.t = -1;
    int copyUnit = -1, copyIdx = 0;                // CPU copy in progress
    int dmaUnit = -1, dmaIdx = 0;                  // DMA unit in progress
    int isrRun = 0, setupRun = 0, doneRun = 0;     // ticks already spent in the current run
    bool cpuTookIrq = true;                        // DMA completion: raised but not yet taken
    for (const IoTick& k : r.ticks) {
        IoFrame f;
        f.tick = k.t;
        f.cpu = k.cpu;
        f.bus = k.bus;
        const bool producedNow = k.produced > prev.produced;
        const std::string unitNow = D(k.produced);
        std::string explain, cpuState = cpuActName(k.cpu);

        // (1) device production: the new unit goes into the controller buffer
        if (producedNow)
            f.packets.push_back(packet(PacketKind::Data, unitNow, {IoNode::Device, IoNode::Controller}, 0, 0.4, 0, 1, k.produced));
        // interrupt request raised by the device controller in this tick
        if (mode == IoMode::Interrupt && k.irqRaised)
            f.packets.push_back(packet(PacketKind::Irq, "IRQ", {IoNode::Controller, IoNode::IntCtrl}, 0.3, 0.6));

        // (2) the CPU action of this tick
        if (k.cpu != CpuAct::ISR) isrRun = 0;
        if (k.cpu != CpuAct::DMASetup) setupRun = 0;
        if (k.cpu != CpuAct::DMAComplete) doneRun = 0;
        if (k.cpu != CpuAct::Copy) copyUnit = -1;
        switch (k.cpu) {
            case CpuAct::Useful:
                cpuState = "Working";
                explain = mode == IoMode::Polling ? "CPU does useful work until its next device check."
                        : mode == IoMode::Interrupt ? "CPU runs the user program; it does not check the device - the device will interrupt."
                        : "CPU runs the user program while the DMA controller handles the transfer.";
                break;
            case CpuAct::Poll: {
                const bool ready = k.buffer > 0;
                cpuState = "Checking device";
                f.packets.push_back(packet(PacketKind::PollRequest, "Status?", {IoNode::CPU, IoNode::Controller}, 0, 0.5));
                IoPacket reply = packet(PacketKind::PollReply, ready ? "READY" : "BUSY", {IoNode::Controller, IoNode::CPU}, 0.5, 1);
                reply.positive = ready;
                f.packets.push_back(reply);
                explain = ready ? "CPU checks the device: data is ready, so it will read it."
                                : "CPU checks whether the device has data: device busy, this check was wasted.";
                break;
            }
            case CpuAct::Copy: {
                const int u = k.unitMoving;
                if (u != copyUnit) { copyUnit = u; copyIdx = 0; } else ++copyIdx;
                const bool first = copyIdx == 0, last = copyIdx == p.copyCost - 1;
                const std::string who = mode == IoMode::Interrupt ? "Inside the interrupt handler, the CPU " : "CPU ";
                if (first && last) {
                    f.packets.push_back(packet(PacketKind::Data, D(u), {IoNode::Controller, IoNode::CPU, IoNode::RAM}, 0, 1, 0, 1, u));
                    cpuState = "Reading data";
                    explain = who + "reads " + D(u) + " from the controller and writes it into RAM.";
                } else if (first) {
                    f.packets.push_back(packet(PacketKind::Data, D(u), {IoNode::Controller, IoNode::CPU}, 0, 1, 0, 1, u));
                    cpuState = "Reading data";
                    explain = who + "reads " + D(u) + " from the controller buffer.";
                } else if (last) {
                    f.packets.push_back(packet(PacketKind::Data, D(u), {IoNode::CPU, IoNode::RAM}, 0, 1, 0, 1, u));
                    cpuState = "Writing to RAM";
                    explain = who + "writes " + D(u) + " into RAM.";
                } else {
                    f.packets.push_back(packet(PacketKind::Data, D(u), {IoNode::CPU}, 0, 1, 0, 1, u));
                    cpuState = "Copying data";
                    explain = who + "is still copying " + D(u) + " (the copy takes " + std::to_string(p.copyCost) + " ticks).";
                }
                if (mode == IoMode::Interrupt) cpuState = "Data transfer";
                if (!last) f.heldByCpu = u;
                break;
            }
            case CpuAct::ISR:
                cpuState = "Interrupt service";
                if (isrRun++ % p.isrCost == 0) {
                    // the pending interrupt is delivered to the CPU
                    f.packets.push_back(packet(PacketKind::Irq, "IRQ", {IoNode::IntCtrl, IoNode::CPU},
                                               k.irqRaised ? 0.55 : 0, k.irqRaised ? 0.95 : 0.5));
                    explain = "Device has raised an interrupt: the CPU saves its work and enters the interrupt handler.";
                } else {
                    explain = "CPU is still in the interrupt handler.";
                }
                break;
            case CpuAct::DMASetup: {
                cpuState = "Programming DMA";
                const int j = setupRun++;
                f.packets.push_back(packet(PacketKind::DmaCommand, "Setup", {IoNode::CPU, IoNode::DMA}, 0, 1,
                                           double(j) / p.dmaSetup, double(j + 1) / p.dmaSetup));
                explain = "CPU programs the DMA controller: source = device, destination = RAM buffer, count = " +
                          std::to_string(p.units) + ".";
                break;
            }
            case CpuAct::DMAComplete:
                cpuState = "Completion interrupt";
                if (doneRun++ == 0) {
                    f.packets.push_back(packet(PacketKind::Irq, "DONE", {IoNode::IntCtrl, IoNode::CPU}, 0, 0.5));
                    cpuTookIrq = true;
                }
                explain = "DMA has finished: the CPU handles its single completion interrupt.";
                break;
            case CpuAct::Idle:
                cpuState = "Idle";
                explain = "CPU is idle: it has no useful work left.";
                break;
            case CpuAct::BusStall:
                cpuState = "Waiting for bus";
                explain = "The DMA controller is using the bus, so the CPU waits one cycle (cycle stealing).";
                break;
        }

        // (3) the DMA controller moves a unit (never through the CPU)
        if (mode == IoMode::DMA && k.dmaBusy) {
            const int u = k.unitMoving;
            if (u != dmaUnit) { dmaUnit = u; dmaIdx = 0; } else ++dmaIdx;
            const double start = producedNow && u == k.produced ? 0.4 : 0;
            f.packets.push_back(packet(PacketKind::Data, D(u), {IoNode::Controller, IoNode::RAM}, start, 1,
                                       double(dmaIdx) / p.dmaRate, double(dmaIdx + 1) / p.dmaRate, u));
            if (k.cpu == CpuAct::Useful)
                explain = "DMA is transferring " + D(u) + " directly to memory while the CPU keeps working.";
            else if (k.cpu == CpuAct::Idle)
                explain = "DMA is transferring " + D(u) + " directly to memory; the CPU has nothing else to do.";
        } else {
            dmaUnit = -1;
        }
        // (4) DMA completion interrupt after the last unit
        if (mode == IoMode::DMA && k.irqRaised) {
            f.packets.push_back(packet(PacketKind::Irq, "DONE", {IoNode::DMA, IoNode::IntCtrl}, 0.5, 0.85));
            cpuTookIrq = false;
            explain = "DMA has moved all " + std::to_string(p.units) + " units and raises one completion interrupt.";
        }
        if (mode == IoMode::Interrupt && k.irqRaised && k.cpu != CpuAct::ISR)
            explain = "Device has raised an interrupt; it waits until the CPU finishes its current step.";

        // bus activity
        if (k.bus == BusUse::CPU) f.busActivity = "CPU copies " + D(k.unitMoving) + " over the bus";
        else if (k.bus == BusUse::DMA) f.busActivity = "DMA controller owns the bus (writes " + D(k.unitMoving) + ")";
        else if (k.dmaBusy) f.busActivity = "DMA controller reads " + D(k.unitMoving) + " from the device";
        else if (k.cpu == CpuAct::Poll) f.busActivity = "CPU reads the status register";
        else if (k.cpu == CpuAct::DMASetup) f.busActivity = "CPU writes the DMA registers";
        else f.busActivity = "Bus free";

        f.dmaActive = mode == IoMode::DMA && (k.dmaBusy || k.cpu == CpuAct::DMASetup || k.irqRaised);
        f.cpuState = cpuState;
        f.deviceStatus = deviceText(k, producedNow, p.units);
        f.bufferUnits = bufferIds(k.produced, k.buffer);
        f.ramUnits.assign(r.ramData.begin(), r.ramData.begin() + k.ram);
        f.transferred = k.ram;
        f.remaining = p.units - k.ram;
        f.irqWaiting = mode == IoMode::DMA ? !cpuTookIrq : k.pending > 0;
        f.complete = r.m.completion == k.t + 1;
        if (f.complete) explain = "Transfer complete: all " + std::to_string(p.units) + " data units are in RAM.";
        else if (explain.empty()) explain = std::string("CPU: ") + cpuState + ".";
        f.explanation = explain;
        frames.push_back(f);
        prev = k;
    }
    return frames;
}

std::vector<IoPreset> ioSamples() {
    IoParams basic;                 // iomodel.h defaults, with a 2-tick CPU copy per unit
    basic.units = 4;
    basic.deviceInterval = 3;
    basic.bufferCap = 8;
    basic.pollInterval = 2;
    basic.cpuWork = 1000;
    basic.copyCost = 2;             // reading the unit and writing it to RAM are two visible steps
    basic.isrCost = 1;
    basic.dmaSetup = 2;
    basic.dmaComplete = 1;
    basic.dmaRate = 1;
    basic.cycleStealing = false;
    IoParams slow = basic;
    slow.deviceInterval = 8;
    IoParams bulk = basic;
    bulk.units = 12;
    bulk.deviceInterval = 1;
    bulk.bufferCap = 4;
    bulk.dmaRate = 2;
    bulk.cycleStealing = true;
    return {
        {"Basic Data Transfer", "Four data units, a new one every 3 ticks: compare how much CPU time each mode needs.", basic},
        {"Slow Device", "The device needs 8 ticks per unit: polling wastes many checks, interrupts and DMA do not.", slow},
        {"Bulk Data Transfer", "Twelve units arriving every tick: copying dominates polling and interrupts; DMA shares the "
                               "bus with the CPU (cycle stealing).", bulk},
    };
}
