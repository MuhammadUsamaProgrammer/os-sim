// IpcTab.cpp - simplified, animation-focused Inter-Process Communication page.
// ipcScenario() builds the operations, IpcSim (unchanged engine) executes them, ipcFrames()
// describes each step; this page only shows the result. Playback speed never changes a result.
#include "IpcTab.h"
#include <QButtonGroup>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include "BarChartWidget.h"
#include "IpcViews.h"
#include "ModuleKit.h"
#include "NativeRunner.h"
#include "Style.h"

static const IpcMode kMechs[3] = {IpcMode::SharedMemory, IpcMode::MessagePassing, IpcMode::Pipe};
static QString qs(const std::string& s) { return QString::fromUtf8(s.data(), (int)s.size()); }

static const char* kDemos[][2] = {
    {"shm", "System V shared memory: shmget (private key), server shmat + write \"HELLO\", client shmat (read-only) + read, shmdt, shmctl(IPC_RMID)."},
    {"msg", "System V message queue: non-blocking msgrcv on the empty queue fails (ENOMSG), the receiver then blocks in msgrcv until the sender's msgsnd; msgctl(IPC_RMID)."},
    {"pipe", "Anonymous pipe: pipe(), fork(); the child writes, the parent reads in 8-byte pieces until read() returns 0 (EOF)."},
    {"fifo", "Named pipe: mkfifo in a private temporary directory; a separately exec'ed writer program; the FIFO and directory are removed."},
};

QStringList IpcTab::sampleNames() {
    return {"Basic Shared Memory", "Direct Message Passing", "Indirect Message Passing", "Unnamed Pipe Communication",
            "Named Pipe Communication", "Blocking and Resuming"};
}
QStringList IpcTab::sampleDescriptions() {
    return {"Process A creates and attaches a segment, writes HELLO; Process B attaches the same bytes and reads them.",
            "Process A sends HELLO to Process B by name; the kernel holds the message until B receives it.",
            "Three messages (HELLO FROM A) go through mailbox 7 and arrive in FIFO order.",
            "pipe() + fork(): A writes HELLO, B reads it in 4-byte pieces, then gets end of file.",
            "A named pipe (FIFO) opened by path: the same byte stream between unrelated processes.",
            "A tiny queue / pipe: the receiver blocks on empty data, the sender blocks when it is full, both resume. "
            "Uses the selected message-passing or pipe mechanism."};
}

IpcTab::IpcTab(QWidget* parent) : QWidget(parent) {
    header_ = new ModuleHeader("Inter-Process Communication",
        "How two independent processes exchange data: shared memory, message passing and pipes. Choose a mechanism, "
        "type a message and press Run.");
    native_ = new NativeRunner(this);

    // ---- configuration
    auto segmented = [](QButtonGroup* g, const QStringList& names, bool vertical = false) {
        auto* row = new QWidget;
        QBoxLayout* l = vertical ? static_cast<QBoxLayout*>(new QVBoxLayout(row)) : new QHBoxLayout(row);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(0);
        for (int i = 0; i < names.size(); ++i) {
            auto* b = new QPushButton(names[i]);
            b->setCheckable(true);
            b->setMinimumWidth(10);
            b->setAccessibleName(names[i]);
            g->addButton(b, i);
            l->addWidget(b, 1);
        }
        g->button(0)->setChecked(true);
        row->setStyleSheet("QPushButton { padding: 5px 3px; }"
                           "QPushButton:checked { background-color: palette(highlight); color: palette(highlighted-text);"
                           " font-weight: bold; border: 1px solid palette(highlight); }");
        return row;
    };
    mechGroup_ = new QButtonGroup(this);
    QWidget* mechRow = segmented(mechGroup_, {"Shared Memory", "Message Passing", "Pipes"}, true);
    mechGroup_->button(0)->setToolTip("Shared memory: both processes map the same bytes");
    mechGroup_->button(1)->setToolTip("Message passing: the kernel copies and queues each message");
    mechGroup_->button(2)->setToolTip("Pipes: a kernel byte stream with a write end and a read end");
    subGroup_ = new QButtonGroup(this);
    subRow_ = segmented(subGroup_, {"Indirect", "Direct"});
    subLabel_ = new QLabel("Type:");
    mechInfo_ = new QLabel;
    mechInfo_->setWordWrap(true);
    message_ = new QLineEdit(qs(text_));
    message_->setMaxLength(kIpcMaxBytes);
    message_->setToolTip(QString("The data Process A sends (1-%1 bytes). Message passing sends one message per word.").arg(kIpcMaxBytes));
    message_->setAccessibleName("Message");
    scenarioLabel_ = new QLabel;
    scenarioLabel_->setWordWrap(true);
    compareBtn_ = new QPushButton("Compare Mechanisms");
    compareBtn_->setToolTip("The three mechanisms with the same message: copying, kernel involvement, buffering, blocking");
    liveBtn_ = new QPushButton("Live Linux Demo...");
    liveBtn_->setToolTip("Optional: real System V / pipe / FIFO system calls on owned, cleaned-up objects (bottom page)");
    auto* cfgW = new QWidget;
    auto* cf = new QFormLayout(cfgW);
    cf->setSpacing(8);
    cf->addRow(new QLabel("<b>Mechanism</b>"));
    cf->addRow(mechRow);
    cf->addRow(subLabel_, subRow_);
    cf->addRow(mechInfo_);
    cf->addRow("Message:", message_);
    cf->addRow(scenarioLabel_);
    cf->addRow(compareBtn_);
    cf->addRow(liveBtn_);

    // ---- centre and inspector
    view_ = new IpcCommView;
    auto mk = [] { auto* l = new QLabel("-"); l->setWordWrap(true); l->setTextInteractionFlags(Qt::TextSelectableByMouse); return l; };
    mechL_ = mk(); aL_ = mk(); bL_ = mk(); sentL_ = mk(); recvL_ = mk(); bufL_ = mk(); opL_ = mk(); statusL_ = mk();
    explain_ = new QLabel;
    explain_->setWordWrap(true);
    explain_->setFrameShape(QFrame::StyledPanel);
    explain_->setMargin(6);
    explain_->setMinimumHeight(70);
    explain_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto* insW = new QWidget;
    auto* il = new QVBoxLayout(insW);
    auto* form = new QFormLayout;
    form->setSpacing(6);
    form->addRow("Mechanism:", mechL_);
    form->addRow("Process A:", aL_);
    form->addRow("Process B:", bL_);
    form->addRow("Data sent:", sentL_);
    form->addRow("Data received:", recvL_);
    form->addRow("Buffer:", bufL_);
    form->addRow("Operation:", opL_);
    form->addRow("Status:", statusL_);
    il->addLayout(form);
    il->addWidget(new QLabel("<b>What is happening</b>"));
    il->addWidget(explain_);
    il->addStretch(1);

    // ---- playback and bottom pages (event log, comparison, Live Linux demo)
    bar_ = new PlaybackBar;
    bar_->setStopVisible(false);
    bottom_ = new QTabWidget;
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    bottom_->addTab(log_, "Event log");
    cmpTable_ = new QTableWidget;
    cmpTable_->verticalHeader()->setVisible(false);
    cmpTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    cmpTable_->setWordWrap(true);
    cmpTable_->setMinimumHeight(150);
    cmpChart_ = new BarChartWidget;
    cmpChart_->setMinimumHeight(150);
    cmpNote_ = new QLabel;
    cmpNote_->setWordWrap(true);
    auto* cmpPage = new QWidget;
    auto* cl = new QVBoxLayout(cmpPage);
    auto* ch = new QHBoxLayout;
    ch->addWidget(cmpTable_, 3);
    ch->addWidget(cmpChart_, 2);
    cl->addLayout(ch, 1);
    cl->addWidget(cmpNote_);
    cmpPage->setMinimumHeight(330);
    auto* cmpScroll = new QScrollArea;
    cmpScroll->setWidget(cmpPage);
    cmpScroll->setWidgetResizable(true);
    bottom_->addTab(cmpScroll, "Compare mechanisms");
    demo_ = new QComboBox;
    for (auto& d : kDemos) demo_->addItem(d[0]);
    demoStart_ = new QPushButton("Start live demo");
    demoStop_ = new QPushButton("Stop");
    demoStatus_ = new QLabel;
    demoStatus_->setWordWrap(true);
    demoTable_ = new QTableWidget;
    NativeRunner::showEvents(demoTable_, {});
    auto* dW = new QWidget;
    auto* dl = new QVBoxLayout(dW);
    auto* dt = new QHBoxLayout;
    dt->addWidget(demo_);
    dt->addWidget(demoStart_);
    dt->addWidget(demoStop_);
    auto* lab = new QLabel("<b>Live Linux Demo</b> (separate from the simulation): real system calls on private, owned IPC "
                           "objects that are removed afterwards; results are captured, never invented.");
    lab->setWordWrap(true);
    dt->addWidget(lab, 1);
    dl->addLayout(dt);
    dl->addWidget(demoStatus_);
    dl->addWidget(demoTable_, 1);
    bottom_->addTab(dW, "Live Linux demo");

    assembleModule(this, header_, cfgW, titledBox("Communication", view_), titledBox("Inspector", insW), bar_, bottom_);

    connect(mechGroup_, &QButtonGroup::idClicked, this, [this](int id) { setMechanism(kMechs[id]); });
    connect(subGroup_, &QButtonGroup::idClicked, this, [this](int id) { setSubtype(id == 1); });
    connect(message_, &QLineEdit::editingFinished, this, [this] { if (message_->text().toUtf8().toStdString() != text_) setMessage(message_->text()); });
    connect(compareBtn_, &QPushButton::clicked, this, &IpcTab::compareMechanisms);
    connect(liveBtn_, &QPushButton::clicked, this, &IpcTab::showLiveDemo);
    connect(bar_, &PlaybackBar::positionChanged, this, &IpcTab::showStep);
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { rebuild(); });
    connect(bar_, &PlaybackBar::playingChanged, this, [this](bool playing) {
        if (playing) view_->setFrozen(false);
        else if (bar_->position() < bar_->length()) view_->setFrozen(true);
    });
    connect(bottom_, &QTabWidget::currentChanged, this, [this](int i) { header_->setMode(i == 2); });
    connect(demo_, &QComboBox::currentIndexChanged, this, [this](int i) { demoStatus_->setText(kDemos[i][1]); });
    connect(demoStart_, &QPushButton::clicked, this, [this] { startDemo(demo_->currentText()); });
    connect(demoStop_, &QPushButton::clicked, this, &IpcTab::stopDemo);
    connect(native_, &NativeRunner::event, this, [this](const NativeEvent&) { NativeRunner::showEvents(demoTable_, native_->events()); });
    connect(native_, &NativeRunner::finished, this, [this](int code, bool crashed) {
        demoStart_->setEnabled(true);
        demoStop_->setEnabled(false);
        QString t = crashed ? "stopped" : QString("helper exited with code %1").arg(code);
        demoStatus_->setText(demoStatus_->text() + "\nFinished: " + t + ".");
        emit logMessage("IPC live demo finished: " + t);
    });
    demoStop_->setEnabled(false);
    if (!NativeRunner::available()) {
        demoStart_->setEnabled(false);
        demoStatus_->setText("Live Linux demos are not available here (needs Linux and ossim_helper). The simulation is unaffected.");
    } else demoStatus_->setText(kDemos[0][1]);
    loadSample(0);
}

void IpcTab::updateSubtypeRow() {
    bool show = mode_ != IpcMode::SharedMemory;
    subRow_->setVisible(show);
    subLabel_->setVisible(show);
    if (mode_ == IpcMode::MessagePassing) {
        subGroup_->button(0)->setText("Indirect");
        subGroup_->button(1)->setText("Direct");
        subGroup_->button(altMsg_ ? 1 : 0)->setChecked(true);
    } else if (mode_ == IpcMode::Pipe) {
        subGroup_->button(0)->setText("Unnamed");
        subGroup_->button(1)->setText("Named FIFO");
        subGroup_->button(altPipe_ ? 1 : 0)->setChecked(true);
    }
    for (int i = 0; i < 3; ++i) if (kMechs[i] == mode_) mechGroup_->button(i)->setChecked(true);
    const bool alt = mode_ == IpcMode::MessagePassing ? altMsg_ : altPipe_;
    mechInfo_->setText(mode_ == IpcMode::SharedMemory ? "Both processes map the same memory bytes; coordination (e.g. a semaphore) is up to them."
                     : mode_ == IpcMode::MessagePassing ? (alt ? "Direct: each send names the receiver, each receive names the sender."
                                                              : "Indirect: messages go through a shared mailbox owned by the kernel.")
                     : (alt ? "Named pipe: created with mkfifo, opened by its path - unrelated processes can use it."
                            : "Unnamed pipe: created with pipe() before fork() - only related processes share it."));
}

bool IpcTab::rebuild() {
    updateSubtypeRow();
    view_->setTrace(nullptr, nullptr, nullptr);
    frames_.clear();
    const bool alt = mode_ == IpcMode::MessagePassing ? altMsg_ : altPipe_;
    try {
        sc_ = ipcScenario(mode_, alt, text_, blocking_);
        sim_ = std::make_unique<IpcSim>(ipcRun(sc_));
        compare_ = ipcCompare(text_);
    } catch (const std::exception& e) {
        sim_.reset();
        compare_.clear();
        bar_->setLength(0);
        header_->setStatus(QString("Invalid message: %1").arg(e.what()), ui::semError());
        return false;
    }
    frames_ = ipcFrames(sc_, *sim_);
    view_->setTrace(&sc_, sim_.get(), &frames_);
    QString sc = "Scenario: " + qs(ipcScenarioName(sc_));
    if (blocking_ && mode_ == IpcMode::SharedMemory)
        sc += ". Shared memory has no built-in blocking (a semaphore would make B wait), so the basic run is shown.";
    scenarioLabel_->setText(sc);
    log_->clear();
    for (const IpcFrame& f : frames_)
        log_->appendPlainText(QString("[%1]%2 %3").arg(f.step).arg(f.failed ? " ERROR" : f.blockedNow ? " BLOCKED" : f.wake ? " RESUMED" : "")
                                  .arg(qs(f.explanation)));
    bar_->setLength((int)frames_.size() - 1);
    fillComparison();
    showStep(0, false);
    emit logMessage(QString("IPC: %1, \"%2\" -> %3 steps, B received \"%4\"").arg(qs(ipcScenarioName(sc_))).arg(qs(text_))
                        .arg(frames_.size() - 1).arg(qs(frames_.back().received)));
    return true;
}

void IpcTab::showStep(int pos, bool forward) {
    if (!sim_ || frames_.empty()) return;
    pos = std::clamp(pos, 0, (int)frames_.size() - 1);
    view_->setPosition(pos, forward ? bar_->animMs() : 0);
    const IpcFrame& f = frames_[pos];
    const IpcSnapshot& s = sim_->trace()[pos];
    const IpcConfig& c = sim_->config();
    mechL_->setText(qs(ipcScenarioName(sc_)));
    aL_->setText(qs(f.state[0]));
    bL_->setText(qs(f.state[1]));
    sentL_->setText(f.sent.empty() ? "-" : "\"" + qs(f.sent) + "\"");
    recvL_->setText(f.received.empty() ? "-" : "\"" + qs(f.received) + "\"");
    if (mode_ == IpcMode::SharedMemory) {
        QString bytes;
        for (char ch : s.shmBytes) bytes += ch ? QChar(ch) : QChar('.');
        while (bytes.endsWith('.')) bytes.chop(1);                       // empty cells at the end
        bufL_->setText(s.shmExists ? QString("%1 process(es) attached; shared contents \"%2\"").arg(s.shmAttach).arg(bytes) : QString("no segment"));
    } else if (mode_ == IpcMode::MessagePassing) {
        bufL_->setText(QString("%1 / %2 message(s) queued").arg(s.queue.size()).arg(c.queueCapacity));
    } else {
        bufL_->setText(QString("%1 / %2 bytes in the pipe").arg(s.pipeBuf.size()).arg(c.pipeCapacity));
    }
    opL_->setText(qs(f.operation));
    statusL_->setText(qs(f.status));
    explain_->setText(qs(f.explanation));
    header_->setStatus(QString("Step %1 of %2: %3").arg(pos).arg(frames_.size() - 1).arg(qs(f.explanation)),
                       f.failed ? ui::semError() : f.complete ? ui::hitColor().darker(130) : QColor());
}

void IpcTab::fillComparison() {
    QStringList rows = {"Communication method", "Data copying", "Kernel involvement", "Buffering", "Synchronization", "Blocking",
                        "Engine events (this message)", "Bytes copied by the kernel", "Bytes accessed in shared memory",
                        "Setup / cleanup events", "Delivered exactly"};
    cmpTable_->clear();
    cmpTable_->setRowCount(rows.size());
    cmpTable_->setColumnCount(4);
    cmpTable_->setHorizontalHeaderLabels({"", "Shared memory", "Message passing", "Pipe"});
    QStringList cats;
    std::vector<std::vector<double>> vals(3);
    for (int r = 0; r < rows.size(); ++r) {
        auto* h = ui::roItem(rows[r]);
        h->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        QFont fb = h->font();
        fb.setBold(true);
        h->setFont(fb);
        cmpTable_->setItem(r, 0, h);
    }
    for (int i = 0; i < (int)compare_.size(); ++i) {
        const IpcCompareRow& c = compare_[i];
        QStringList v = {qs(c.method), qs(c.copying), qs(c.kernel), qs(c.buffering), qs(c.sync), qs(c.blocking),
                         QString::number(c.operations), QString::number(c.kernelCopyBytes), QString::number(c.memoryBytes),
                         QString::number(c.setupOps), c.delivered ? "yes" : "no"};
        for (int r = 0; r < v.size(); ++r) {
            auto* it = ui::roItem(v[r]);
            it->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            cmpTable_->setItem(r, i + 1, it);
        }
        cats << ipcModeName(c.mode);
        vals[0].push_back(c.kernelCopyBytes);
        vals[1].push_back(c.memoryBytes);
        vals[2].push_back(c.setupOps);
    }
    cmpTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    cmpTable_->resizeRowsToContents();
    cmpChart_->setData(QString("Model counts for \"%1\"").arg(qs(text_)), cats,
                       {"bytes copied by the kernel", "bytes accessed in shared memory", "setup / cleanup events"}, vals,
                       {ipccol::sender(), ipccol::shm(), ipccol::inactive()});
    cmpNote_->setText(QString(
        "<b>Assumptions:</b> the same message \"%1\" (%2 bytes) in the basic scenario of each mechanism (indirect mailbox, "
        "unnamed pipe). The first six rows are conceptual. The counts are taken from the simulation: one engine event per "
        "operation; bytes the kernel copies into and out of the queue / pipe; bytes Process A stores and Process B loads "
        "directly in shared memory. These are <b>model counts, not measured times</b>: no mechanism is claimed to be "
        "universally faster. Real performance depends on message size, frequency and the OS - the Live Linux demo runs "
        "the real system calls, but does not benchmark them.").arg(qs(text_)).arg(text_.size()));
}

void IpcTab::compareMechanisms() {
    if (compare_.empty()) rebuild();
    bottom_->setCurrentIndex(1);
    if (compare_.size() == 3)
        emit logMessage(QString("IPC comparison (\"%1\"): kernel copies %2 / %3 / %4 bytes (shared memory / messages / pipe)")
                            .arg(qs(text_)).arg(compare_[0].kernelCopyBytes).arg(compare_[1].kernelCopyBytes).arg(compare_[2].kernelCopyBytes));
}

void IpcTab::showLiveDemo() { bottom_->setCurrentIndex(2); }

bool IpcTab::loadSample(int index) {
    if (index < 0 || index >= sampleNames().size()) return false;
    std::string msg = index == 2 || index == 5 ? "HELLO FROM A" : "HELLO";
    blocking_ = index == 5;
    switch (index) {
        case 0: mode_ = IpcMode::SharedMemory; break;
        case 1: mode_ = IpcMode::MessagePassing; altMsg_ = true; break;
        case 2: mode_ = IpcMode::MessagePassing; altMsg_ = false; break;
        case 3: mode_ = IpcMode::Pipe; altPipe_ = false; break;
        case 4: mode_ = IpcMode::Pipe; altPipe_ = true; break;
        case 5: if (mode_ == IpcMode::SharedMemory) mode_ = IpcMode::MessagePassing; break;   // adapts to queue / pipe
    }
    text_ = msg;
    message_->setText(qs(msg));
    bool ok = rebuild();
    if (ok) header_->setStatus(sampleNames()[index] + ": " + sampleDescriptions()[index]);
    return ok;
}

void IpcTab::setMechanism(IpcMode m) {
    mode_ = m;
    rebuild();
}

void IpcTab::setSubtype(bool alt) {
    if (mode_ == IpcMode::MessagePassing) altMsg_ = alt;
    else if (mode_ == IpcMode::Pipe) altPipe_ = alt;
    rebuild();
}

void IpcTab::setBlocking(bool on) {
    blocking_ = on;
    rebuild();
}

bool IpcTab::setMessage(const QString& text) {
    std::string t = text.toUtf8().toStdString();
    try {
        ipcScenario(mode_, false, t, false);      // validation only
    } catch (const std::exception& e) {
        ui::warn(this, QString("The message cannot be used: %1.").arg(e.what()));
        message_->setText(qs(text_));
        return false;
    }
    text_ = t;
    if (message_->text() != text) message_->setText(text);
    return rebuild();
}

bool IpcTab::startDemo(const QString& demo) {
    int i = demo_->findText(demo);
    if (i < 0) return false;
    demo_->setCurrentIndex(i);
    if (!native_->start({demo})) return false;
    NativeRunner::showEvents(demoTable_, {});
    demoStart_->setEnabled(false);
    demoStop_->setEnabled(true);
    bottom_->setCurrentIndex(2);
    emit logMessage("IPC live demo started: " + demo);
    return true;
}

void IpcTab::stopDemo() { native_->stop(); }
bool IpcTab::demoRunning() const { return native_->running(); }
int IpcTab::demoExitCode() const { return native_->lastExitCode(); }
QString IpcTab::statusText() const { return header_->status(); }
QString IpcTab::explanationText() const { return explain_->text(); }
QString IpcTab::inspectorText() const {
    return QStringList{mechL_->text(), aL_->text(), bL_->text(), sentL_->text(), recvL_->text(), bufL_->text(), opL_->text(),
                       statusL_->text()}.join("\n");
}

QString IpcTab::reportText() const {
    if (!sim_) return "(invalid message)\n";
    QString out = QString("%1, message \"%2\", %3 steps:\n").arg(qs(ipcScenarioName(sc_))).arg(qs(text_)).arg(frames_.size() - 1);
    for (const IpcFrame& f : frames_)
        out += QString("  [%1]%2 %3\n").arg(f.step).arg(f.failed ? " ERROR" : f.wake ? " RESUMED" : "").arg(qs(f.explanation));
    out += "Engine events:\n";
    for (const IpcSnapshot& s : sim_->trace())
        out += QString("  [%1]%2 %3\n").arg(s.step).arg(s.failed ? " FAILED" : s.wake ? " WAKE" : "").arg(qs(s.event));
    for (const IpcCompareRow& c : compare_)
        out += QString("Compare %1: kernel copies %2 bytes, shared-memory accesses %3 bytes, %4 events, delivered %5\n")
                   .arg(ipcModeName(c.mode)).arg(c.kernelCopyBytes).arg(c.memoryBytes).arg(c.operations).arg(c.delivered ? "yes" : "no");
    if (!native_->events().isEmpty()) {
        out += "Last Live Linux demo:\n";
        for (const NativeEvent& e : native_->events()) out += QString("  %1 ms %2 pid %3: %4: %5\n").arg(e.ms).arg(e.role).arg(e.pid).arg(e.event, e.detail);
    }
    return out;
}

QString IpcTab::csvSection() const {
    QString out = "## IPC\nstep,status,event\n";
    if (sim_)
        for (const IpcSnapshot& s : sim_->trace()) {
            QString e = qs(s.event);
            e.replace('"', '\'');
            out += QString("%1,%2,\"%3\"\n").arg(s.step).arg(s.failed ? "failed" : s.wake ? "wake" : "ok").arg(e);
        }
    return out;
}
