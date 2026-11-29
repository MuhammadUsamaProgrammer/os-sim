// ipcanim.h - automatic IPC scenarios and their animation script. Pure C++17, no Qt.
//
// The IPC engine (core/ipc.*, IpcSim) is unchanged. This module
//   1. builds the complete operation sequence for a mechanism, its subtype and a message, so the
//      student never issues individual system calls (ipcScenario), and runs it on IpcSim;
//   2. turns every engine snapshot into an animation frame (ipcFrames): which packet moves where,
//      which shared-memory cells are written or read, process states, the data sent / received and
//      one plain-language explanation. Every frame is derived from the difference between two
//      consecutive engine snapshots, never from a hard-coded visual sequence.
//
// Scenario rules (documented in docs/PHASE2_MODULES.md, M3):
//   * Two processes, "Process A" (sender / writer) and "Process B" (receiver / reader).
//   * The message is 1..24 bytes (UTF-8 encoded length).
//   * Shared memory: segment size = bytes rounded up to a multiple of 8 (at least 8). A creates,
//     A attaches, B attaches, A writes at offset 0, B reads the same bytes (deterministic hand-off:
//     real programs use a semaphore), B and A detach, A removes the segment.
//   * Message passing: every word of the message is one message (message boundaries are kept).
//     Basic: queue capacity = max(2, words); A sends every word, then B receives every word.
//     Direct: each send names Process B, each receive names Process A. Indirect: mailbox 7.
//   * Pipes: the message is one byte stream; B reads in pieces of 4 bytes. Basic: capacity 16
//     (24 for longer messages); A writes, B reads, A closes its write end, B reads until EOF.
//   * Blocking and resuming (message passing and pipes only): capacity 1 message / 4 bytes and the
//     receiver starts with a receive / read on the empty queue / pipe, so it blocks; it resumes when
//     data arrives; the sender blocks on a full queue / pipe and resumes when space is freed.
#pragma once
#include <string>
#include <vector>
#include "ipc.h"

struct IpcScenario {
    IpcMode mode = IpcMode::SharedMemory;
    bool alt = false;                   // message passing: direct; pipes: named (FIFO)
    bool blocking = false;              // blocking-and-resuming variant (not for shared memory)
    std::string message;                // what Process A sends
    std::vector<std::string> messages;  // message passing: one message per word
    IpcConfig cfg;
    std::vector<IpcOp> ops;             // the full sequence, applied in order to IpcSim
};

const int kIpcMaxBytes = 24;            // longest message the page accepts
const int kIpcPipeChunk = 4;            // bytes per read() in the pipe scenarios

// Builds the scenario; throws std::invalid_argument for an empty or too long message.
IpcScenario ipcScenario(IpcMode mode, bool alt, const std::string& message, bool blocking);
// Runs the scenario's operations on a fresh IpcSim.
IpcSim ipcRun(const IpcScenario& sc);
// Short name: "Shared memory", "Direct message passing", "Named pipe (FIFO)", ...
std::string ipcScenarioName(const IpcScenario& sc);

enum class IpcStepKind { Start, Create, Attach, Write, Read, Detach, Remove, Send, Receive, Close, Eof, Block, Error, Info };
const char* ipcStepName(IpcStepKind);

enum class IpcPacketKind {
    Message,     // a labelled message copied by the kernel (message passing)
    Bytes,       // a group of bytes in the pipe byte stream
    Store,       // a process writes into shared memory cells (plain memory stores)
    Load,        // a process reads shared memory cells
    Attach,      // a process maps the segment (connection appears)
    Detach,      // a process unmaps the segment (connection disappears)
};

// Node ids: 0 = Process A, 1 = Process B, -1 = the communication object (segment / queue / pipe).
struct IpcPacket {
    IpcPacketKind kind = IpcPacketKind::Message;
    std::string label;
    int from = 0, to = -1;
    int slot = 0;          // queue index / byte position / first shared-memory cell
    int count = 1;         // number of bytes or cells covered
    double t0 = 0, t1 = 1; // part of the step's animation in which it moves
};

struct IpcFrame {
    int step = 0;                       // engine snapshot index
    IpcStepKind kind = IpcStepKind::Info;
    int actor = -1;                     // process that acted (0 = A, 1 = B, -1 = none)
    bool wake = false, failed = false, blockedNow = false;
    std::string operation;              // "Process A sends a message", ...
    std::string explanation;            // one short sentence
    std::string status;                 // "In progress", "Waiting: a process is blocked", "Completed successfully", "Failed"
    std::string state[2];               // Process A / Process B state labels
    std::vector<IpcPacket> packets;
    std::string sent, received;         // data sent by A / received by B so far
    bool complete = false;              // last step, everything delivered
};

// frames[i] describes snapshot i (frames[0] = the starting state).
std::vector<IpcFrame> ipcFrames(const IpcScenario& sc, const IpcSim& sim);

// Conceptual + model-derived comparison of the three mechanisms on the same message.
struct IpcCompareRow {
    IpcMode mode = IpcMode::SharedMemory;
    std::string method, copying, kernel, buffering, sync, blocking;   // conceptual (documented)
    int operations = 0;          // engine events of the basic scenario
    int setupOps = 0;            // events that move no data (create / attach / close / remove ...)
    int kernelCopyBytes = 0;     // bytes the kernel copies (into + out of the queue / pipe)
    int memoryBytes = 0;         // bytes accessed directly in shared memory (store + load)
    bool delivered = false;      // Process B received exactly what Process A sent
};
std::vector<IpcCompareRow> ipcCompare(const std::string& message);
