// ioanim.h - turns a runIo() trace (core/iomodel.h) into an animation script. Pure C++17, no Qt.
//
// The I/O engine (runIo) decides WHAT happens in every logical tick; this module only describes
// HOW to show it: which packets move between which components, in which part of the tick, plus
// short state labels and one plain-language explanation per tick. Nothing here changes a result,
// so the animation speed or the frame rate can never change the simulation.
//
// Packet timing inside one tick follows the engine's order: device production first, then the
// CPU action, then the DMA controller (see iomodel.h). Each packet has a window [t0, t1] (fraction
// of the tick's animation) and covers the part [p0, p1] of its route during that window. A
// multi-tick transfer (copy cost C > 1, DMA ticks per unit D > 1, DMA setup S > 1) is split over
// its ticks, so stepping backwards and forwards always shows a consistent picture.
#pragma once
#include <string>
#include <vector>
#include "iomodel.h"

// Components of the system diagram.
enum class IoNode { Device, Controller, CPU, IntCtrl, DMA, RAM };
const char* ioNodeName(IoNode);
// True if the component takes part in the given mode (others are drawn muted).
bool ioNodeUsed(IoMode mode, IoNode node);

enum class PacketKind { Data, PollRequest, PollReply, Irq, DmaCommand };

struct IoPacket {
    PacketKind kind = PacketKind::Data;
    std::string label;             // "D3", "Status?", "READY", "BUSY", "IRQ", "DONE", "Setup"
    std::vector<IoNode> path;      // the route (one node = the packet is held there)
    double t0 = 0, t1 = 1;         // when it moves inside the tick (0 = start, 1 = end)
    double p0 = 0, p1 = 1;         // which part of the route it covers in that time
    int unit = -1;                 // data unit id for Data packets
    bool positive = true;          // PollReply: READY (true) or BUSY (false)
    // True if the packet stays visible at its end position after t1 (data held by the CPU /
    // part-way along a multi-tick route). Other packets disappear into their destination.
    bool holds() const;
};

struct IoFrame {
    int tick = 0;                  // logical tick (the frame shows the END of this tick)
    CpuAct cpu = CpuAct::Idle;
    BusUse bus = BusUse::None;
    bool dmaActive = false;        // DMA controller programmed / moving data
    std::string cpuState;          // "Working", "Checking device", "Interrupt service", ...
    std::string deviceStatus;      // "Busy - preparing D2", "Data ready - 1 unit buffered", ...
    std::string busActivity;       // "CPU copies D1 over the bus", "Bus free", ...
    std::string explanation;       // one short sentence for students
    std::vector<IoPacket> packets; // what moves during this tick
    std::vector<int> bufferUnits;  // unit ids in the controller buffer at the end of the tick
    std::vector<int> ramUnits;     // unit ids in RAM at the end of the tick (fill order)
    int heldByCpu = -1;            // unit inside the CPU at the end of the tick (copy in progress)
    int transferred = 0, remaining = 0;
    bool irqWaiting = false;       // an interrupt waits at the interrupt controller
    bool complete = false;         // the I/O operation is complete at the end of this tick
};

// frames[i] describes tick i; playback position p > 0 shows frames[p - 1].
std::vector<IoFrame> ioFrames(const IoResult& r);
// The state before the first tick (playback position 0).
IoFrame ioInitialFrame(const IoResult& r);
// One-line description of a mode.
std::string ioModeSummary(IoMode mode);

// The three generic samples of the simplified I/O page. Every timing parameter is documented
// in docs/PHASE2_MODULES.md; the student only chooses the mode and the number of data units.
//   0 Basic Data Transfer  4 units, device ready every 3 ticks, CPU copy 2 ticks per unit
//   1 Slow Device          the same, device ready every 8 ticks (polling wastes many checks)
//   2 Bulk Data Transfer   12 units, a unit every tick, small buffer, DMA with cycle stealing
std::vector<IoPreset> ioSamples();
