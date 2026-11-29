// SyscallLabTab.cpp - Processes > System Call Laboratory (display and input only; every result
// comes from the deterministic model in core/syslab.*).
#include "SyscallLabTab.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include "ModuleKit.h"
#include "NativeRunner.h"
#include "Style.h"
#include "SyscallViews.h"
#include "Theme.h"

using namespace syslab;

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
QString secs(long long ms) { return QString("%1.%2 s").arg(ms / 1000).arg(ms % 1000, 3, 10, QChar('0')); }

const char* kLive[][2] = {
    {"fork", "fork(): one real process becomes two; fork returns 0 in the child and the child's PID in the parent; wait() reaps it."},
    {"wait", "wait(): three real children end at different times; the parent reaps each one and reads its exit status."},
    {"sleep", "sleep(): the real child is blocked for about one second (wall-clock time, varies) while the parent waits."},
    {"exec", "exec(): the real child replaces its program image with a harmless helper program - the PID stays the same."},
    {"zombie", "Zombie: the real child exits but the parent delays wait(); /proc shows state Z until it is reaped."},
    {"orphan", "Orphan: the parent exits first; the real child is re-parented to a subreaper (the helper) - elsewhere init or a session subreaper."},
};

// One read-only table row: field + value.
void setRow(QTableWidget* t, int r, const QString& a, const QString& b) {
    if (t->rowCount() <= r) t->setRowCount(r + 1);
    auto* x = new QTableWidgetItem(a);
    auto* y = new QTableWidgetItem(b);
    y->setToolTip(b);
    t->setItem(r, 0, x);
    t->setItem(r, 1, y);
}

QTableWidget* makeTable(const QStringList& headers) {
    auto* t = new QTableWidget(0, headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->horizontalHeader()->setStretchLastSection(true);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    t->setMinimumHeight(60);
    return t;
}
}

SyscallLabPage::SyscallLabPage(QWidget* parent) : QWidget(parent) {
    native_ = new NativeRunner(this);
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(700);
    connect(debounce_, &QTimer::timeout, this, [this] { rebuild(); });
    buildUi();
    loadSample("task1");
}

SyscallLabPage::~SyscallLabPage() { native_->stop(); }

void SyscallLabPage::buildUi() {
    header_ = new ModuleHeader("System Call Laboratory",
        "Lab Journal 06 (CSL-320) as interactive simulations: a deterministic interpreter runs a documented C subset with "
        "VIRTUAL processes - fork(), getpid(), getppid(), wait(), sleep(), exit(), orphans, zombies and exec(). "
        "PIDs are simulated, never host PIDs; nothing you type is compiled or executed natively.");

    // ---------------------------------------------------------------- configuration
    scenario_ = new QComboBox;
    scenario_->addItem("(custom program)", QString());
    QString lastCat;
    for (const LabSample& s : labSamples()) {
        QString cat = q(s.category);
        if (cat != lastCat) {
            if (scenario_->count() > 1) scenario_->insertSeparator(scenario_->count());
            lastCat = cat;
        }
        scenario_->addItem(QString("%1  -  %2").arg(cat, q(s.title)), q(s.id));
        scenario_->setItemData(scenario_->count() - 1, q(s.description), Qt::ToolTipRole);
    }
    scenario_->setToolTip("Built-in programs: the original Lab Journal 06 tasks and clearly labelled additional examples");
    expected_ = new QLabel;
    expected_->setWordWrap(true);
    editor_ = new SyscallEditor;
    editor_->setMinimumHeight(220);
    error_ = new QLabel;
    error_->setWordWrap(true);
    error_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* syntaxBtn = new QPushButton("Supported C syntax...");
    applyBtn_ = new QPushButton("Apply && Reset");
    applyBtn_->setToolTip("Compile the editor's program and rebuild the simulation from the start (also done automatically after typing)");
    progName_ = new QLineEdit;
    progName_->setToolTip("File name of the program; the simulated shell runs it as ./<name>");
    script_ = new QLineEdit;
    script_->setToolTip("Simulated terminal commands, separated by ';'. Supported: ./name, ./name &, echo $$, echo $?, echo text, "
                        "ps, ps aux | grep Z, sleep N, wait");
    policy_ = new QComboBox;
    for (Policy p : {Policy::ParentFirst, Policy::ChildFirst, Policy::RoundRobin, Policy::Seeded, Policy::Manual})
        policy_->addItem(policyName(p), (int)p);
    policy_->setToolTip("Which Ready process executes the next instruction (one virtual CPU).\n"
                        "Parent / child first: the running process continues until it blocks or exits; after fork() the parent "
                        "(or the child) keeps the CPU.\nRound robin: each process runs 'quantum' instructions in turn.\n"
                        "Seeded: a reproducible random order - every order is legal.\nManual: you choose every instruction.");
    quantum_ = new QSpinBox;
    quantum_->setRange(1, 20);
    seed_ = new QSpinBox;
    seed_->setRange(1, 99999);
    forkFail_ = new QComboBox;
    forkFail_->addItems({"No failures", "Every fork() fails (-1, EAGAIN)", "Only the n-th fork() call fails"});
    forkFail_->setToolTip("Simulated failure: fork() returns -1 with errno EAGAIN and creates no child. No real resources are used.");
    failNth_ = new QSpinBox;
    failNth_->setRange(1, 64);
    reaper_ = new QComboBox;
    reaper_->addItem("init / systemd (PID 1)", 1);
    reaper_->addItem("subreaper systemd --user (PID 1410)", 1410);
    reaper_->setToolTip("Who adopts orphans. Linux re-parents to PID 1 or to the nearest subreaper (the journal screenshot shows 1410).");
    firstPid_ = new QSpinBox;
    firstPid_->setRange(100, 4000000);
    firstPid_->setToolTip("First simulated PID given to a program process (the shell is 3152)");
    maxProcs_ = new QSpinBox; maxProcs_->setRange(1, 256); maxProcs_->setValue(64);
    maxSteps_ = new QSpinBox; maxSteps_->setRange(10, 100000); maxSteps_->setValue(10000);
    maxLoop_ = new QSpinBox; maxLoop_->setRange(1, 100000); maxLoop_->setValue(1000);
    maxOut_ = new QSpinBox; maxOut_->setRange(1, 1024); maxOut_->setValue(64); maxOut_->setSuffix(" KB");

    auto* cfgW = new QWidget;
    auto* cv = new QVBoxLayout(cfgW);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(6);
    auto* sf = new QFormLayout;
    sf->addRow("Scenario:", scenario_);
    cv->addLayout(sf);
    cv->addWidget(expected_);
    cv->addWidget(new QLabel("<b>Program</b> (editable; validated while you type)"));
    cv->addWidget(editor_, 1);
    cv->addWidget(error_);
    auto* eb = new QHBoxLayout;
    eb->addWidget(applyBtn_);
    eb->addWidget(syntaxBtn);
    cv->addLayout(eb);
    auto* run = new QGroupBox("Run settings");
    auto* rf = new QFormLayout(run);
    rf->addRow("Program name:", progName_);
    rf->addRow("Terminal:", script_);
    rf->addRow("Execution policy:", policy_);
    rf->addRow("Quantum (instructions):", quantum_);
    rf->addRow("Seed:", seed_);
    rf->addRow("Fork failure:", forkFail_);
    rf->addRow("n-th fork() call:", failNth_);
    rf->addRow("Orphan reaper:", reaper_);
    rf->addRow("First PID:", firstPid_);
    cv->addWidget(run);
    auto* manual = new QGroupBox("Choose the next instruction");
    auto* mg = new QGridLayout(manual);
    runnable_ = new QComboBox;
    runnable_->setToolTip("Ready processes at the shown step");
    execBtn_ = new QPushButton("Execute one instruction");
    execBtn_->setToolTip("Runs one instruction of the selected Ready process from the SHOWN step. After Previous this starts a "
                         "new branch; in an automatic policy the rest of the run is recomputed from there.");
    endBtn_ = new QPushButton("Run to End");
    endBtn_->setToolTip("Jump to the last step of the run");
    manualHint_ = new QLabel;
    manualHint_->setWordWrap(true);
    mg->addWidget(new QLabel("Process:"), 0, 0);
    mg->addWidget(runnable_, 0, 1);
    mg->addWidget(execBtn_, 1, 0, 1, 2);
    mg->addWidget(endBtn_, 2, 0, 1, 2);
    mg->addWidget(manualHint_, 3, 0, 1, 2);
    cv->addWidget(manual);
    auto* lim = new QGroupBox("Simulation limits");
    auto* lf = new QFormLayout(lim);
    lf->addRow("Processes:", maxProcs_);
    lf->addRow("Instructions:", maxSteps_);
    lf->addRow("Loop iterations:", maxLoop_);
    lf->addRow("Terminal output:", maxOut_);
    cv->addWidget(lim);

    // ---------------------------------------------------------------- centre
    stepText_ = new QLabel;
    stepText_->setWordWrap(true);
    stepText_->setTextFormat(Qt::RichText);
    stepText_->setMinimumHeight(fontMetrics().height() * 2 + 6);
    tree_ = new ProcessTreeView;
    showReaped_ = new QCheckBox("Reaped processes");
    showReaped_->setChecked(true);
    showReaped_->setToolTip("Keep reaped processes as faded ghosts so the creation history stays visible");
    showSystem_ = new QCheckBox("init and shell");
    showSystem_->setChecked(true);
    byCreator_ = new QCheckBox("Arrange by creator");
    byCreator_->setToolTip("Off: each process is drawn under its CURRENT parent (orphans move to the reaper).\n"
                           "On: each process is drawn under the process that created it (fork ancestry).");
    auto* zin = new QToolButton; zin->setText("+"); zin->setToolTip("Zoom in");
    auto* zout = new QToolButton; zout->setText("-"); zout->setToolTip("Zoom out");
    auto* zfit = new QToolButton; zfit->setText("Fit"); zfit->setToolTip("Fit the tree into the view (double-click the view)");
    auto* centerW = new QWidget;
    auto* cl = new QVBoxLayout(centerW);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->addWidget(stepText_);
    auto* tb = new QHBoxLayout;
    tb->addWidget(new QLabel("Show:"));
    tb->addWidget(showReaped_);
    tb->addWidget(showSystem_);
    tb->addWidget(byCreator_);
    tb->addStretch(1);
    tb->addWidget(zout);
    tb->addWidget(zin);
    tb->addWidget(zfit);
    cl->addLayout(tb);
    cl->addWidget(tree_, 1);

    // ---------------------------------------------------------------- inspector
    fields_ = makeTable({"Field", "Value"});
    fields_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    vars_ = makeTable({"Variable", "Value", "Memory page"});
    history_ = new QListWidget;
    history_->setWordWrap(true);
    history_->setToolTip("Execution history of the selected process (up to the shown step)");
    imageView_ = new QPlainTextEdit;
    imageView_->setReadOnly(true);
    imageView_->setFont(editor_->font());
    imageView_->setLineWrapMode(QPlainTextEdit::NoWrap);
    imageBox_ = new QGroupBox("Program image after exec() (generated, read-only)");
    auto* ib = new QVBoxLayout(imageBox_);
    ib->addWidget(imageView_);
    imageBox_->setVisible(false);
    auto* ins = new QSplitter(Qt::Vertical);
    ins->addWidget(fields_);
    ins->addWidget(vars_);
    ins->addWidget(imageBox_);
    ins->addWidget(history_);
    ins->setSizes({300, 110, 120, 160});

    // ---------------------------------------------------------------- bottom
    bar_ = new PlaybackBar;
    bottom_ = new QTabWidget;
    terminal_ = new QPlainTextEdit;
    terminal_->setReadOnly(true);
    terminal_->setFont(editor_->font());
    terminal_->setAccessibleName("Simulated terminal");
    bottom_->addTab(terminal_, "Terminal");
    events_ = makeTable({"Step", "Time", "PID", "Event", "Line", "Description"});
    bottom_->addTab(events_, "System calls");
    timeline_ = new SyscallTimeline;
    timelineScroll_ = new QScrollArea;
    timelineScroll_->setWidget(timeline_);
    bottom_->addTab(timelineScroll_, "Timeline");
    ptable_ = makeTable({"PID", "PPID", "Creator", "Command", "State", "STAT", "Line", "Children", "Exit", "Wait status", "Instr."});
    bottom_->addTab(ptable_, "Process table");
    stats_ = makeTable({"Counter", "Value", "Definition"});
    bottom_->addTab(stats_, "Statistics");
    // shell inspection
    auto* shW = new QWidget;
    auto* shl = new QVBoxLayout(shW);
    auto* shTop = new QHBoxLayout;
    shellIn_ = new QLineEdit;
    shellIn_->setPlaceholderText("ps   |   ps aux | grep Z   |   echo $$   |   echo $?");
    auto* shRun = new QPushButton("Run");
    shTop->addWidget(new QLabel("$"));
    shTop->addWidget(shellIn_, 1);
    shTop->addWidget(shRun);
    for (const char* c : {"ps", "ps aux | grep Z", "echo $$", "echo $?"}) {
        auto* b = new QPushButton(c);
        shTop->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, c] { runShell(c); });
    }
    shellOut_ = new QPlainTextEdit;
    shellOut_->setReadOnly(true);
    shellOut_->setFont(editor_->font());
    auto* shNote = new QLabel("Read-only inspection of the SHOWN step of the simulation (it never changes the run).");
    shNote->setWordWrap(true);
    shl->addLayout(shTop);
    shl->addWidget(shNote);
    shl->addWidget(shellOut_, 1);
    bottom_->addTab(shW, "Shell (ps / echo)");
    // live Linux demo
    auto* lw = new QWidget;
    auto* ll = new QVBoxLayout(lw);
    liveDemo_ = new QComboBox;
    for (auto& d : kLive) liveDemo_->addItem(d[0]);
    liveStart_ = new QPushButton("Start live demo");
    liveStop_ = new QPushButton("Stop");
    liveStop_->setEnabled(false);
    liveStatus_ = new QLabel;
    liveStatus_->setWordWrap(true);
    liveTable_ = new QTableWidget;
    NativeRunner::showEvents(liveTable_, {});
    auto* ltop = new QHBoxLayout;
    ltop->addWidget(liveDemo_);
    ltop->addWidget(liveStart_);
    ltop->addWidget(liveStop_);
    auto* badge = new QLabel("<b>Live Linux Demo</b> - predefined, bounded helper programs with REAL fork/exec/wait on application-owned "
                             "children (all reaped). The editor's code is never executed natively. Times and PIDs are real and vary.");
    badge->setWordWrap(true);
    ltop->addWidget(badge, 1);
    ll->addLayout(ltop);
    ll->addWidget(liveStatus_);
    ll->addWidget(liveTable_, 1);
    bottom_->addTab(lw, "Live Linux demo");

    assembleModule(this, header_, cfgW, titledBox("Process creation tree (simulated)", centerW),
                   titledBox("Inspector: selected process", ins), bar_, bottom_, "System Call Laboratory");

    // ---------------------------------------------------------------- connections
    connect(scenario_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (loading_) return;
        QString id = scenario_->itemData(i).toString();
        if (id.isEmpty()) return;
        if (!(loader_ ? loader_(id) : loadSample(id))) {
            loading_ = true;
            scenario_->setCurrentIndex(std::max(0, scenario_->findData(sampleId_)));   // cancelled / failed: keep the old one
            loading_ = false;
        }
    });
    connect(editor_, &QPlainTextEdit::textChanged, this, [this] {
        if (loading_) return;
        if (!sampleId_.isEmpty()) {
            loading_ = true;
            scenario_->setCurrentIndex(0);
            expected_->setText("<i>Custom program (modified from " + sampleId_ + ")</i>");
            sampleId_.clear();
            loading_ = false;
        }
        scheduleRebuild();
    });
    connect(applyBtn_, &QPushButton::clicked, this, [this] { rebuild(); });
    connect(syntaxBtn, &QPushButton::clicked, this, [this] { ui::info(this, q(supportedSyntaxText())); });
    for (QSpinBox* s : {quantum_, seed_, failNth_, firstPid_, maxProcs_, maxSteps_, maxLoop_, maxOut_})
        connect(s, &QSpinBox::valueChanged, this, [this] { if (!loading_) rebuild(); });
    for (QComboBox* c : {policy_, forkFail_, reaper_})
        connect(c, &QComboBox::currentIndexChanged, this, [this] { if (!loading_) rebuild(); });
    for (QLineEdit* e : {progName_, script_})
        connect(e, &QLineEdit::editingFinished, this, [this] { if (!loading_) rebuild(); });
    connect(bar_, &PlaybackBar::positionChanged, this, [this](int pos, bool fwd) { showPosition(pos, fwd || animateNext_); animateNext_ = false; });
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { rebuild(); });
    connect(endBtn_, &QPushButton::clicked, this, [this] { runToEnd(); });
    connect(execBtn_, &QPushButton::clicked, this, [this] {
        QString e = execute(runnable_->currentData().toInt());
        if (!e.isEmpty()) header_->setStatus("Refused: " + e, ui::semError());
    });
    connect(tree_, &ProcessTreeView::processClicked, this, [this](int pid) { selectProcess(pid); });
    connect(showReaped_, &QCheckBox::toggled, tree_, &ProcessTreeView::setShowReaped);
    connect(showSystem_, &QCheckBox::toggled, tree_, &ProcessTreeView::setShowSystem);
    connect(byCreator_, &QCheckBox::toggled, tree_, &ProcessTreeView::setArrangeByCreator);
    connect(zin, &QToolButton::clicked, tree_, [this] { tree_->zoomBy(1.2); });
    connect(zout, &QToolButton::clicked, tree_, [this] { tree_->zoomBy(1 / 1.2); });
    connect(zfit, &QToolButton::clicked, tree_, &ProcessTreeView::fit);
    connect(ptable_, &QTableWidget::cellClicked, this, [this](int r) {
        if (auto* it = ptable_->item(r, 0)) selectProcess(it->text().toInt());
    });
    connect(shRun, &QPushButton::clicked, this, [this] { runShell(shellIn_->text()); });
    connect(shellIn_, &QLineEdit::returnPressed, this, [this] { runShell(shellIn_->text()); });
    connect(liveStart_, &QPushButton::clicked, this, [this] { startLiveDemo(liveDemo_->currentText()); });
    connect(liveStop_, &QPushButton::clicked, native_, &NativeRunner::stop);
    connect(native_, &NativeRunner::event, this, [this](const NativeEvent&) { NativeRunner::showEvents(liveTable_, native_->events()); });
    connect(native_, &NativeRunner::finished, this, [this](int code, bool crashed) {
        liveStart_->setEnabled(true);
        liveStop_->setEnabled(false);
        QString t = crashed ? "the helper was stopped" : QString("helper exited with code %1").arg(code);
        liveStatus_->setText(liveStatus_->text() + "\nFinished: " + t + "; every child was reaped by the helper.");
        emit logMessage("System call laboratory live demo finished: " + t);
    });
    if (!NativeRunner::available()) {
        liveStart_->setEnabled(false);
        liveStatus_->setText("Live Linux demos are not available here (needs Linux and the ossim_helper program). The simulation is unaffected.");
    } else liveStatus_->setText(kLive[0][1]);
    connect(liveDemo_, &QComboBox::currentIndexChanged, this, [this](int i) { if (!native_->running() && NativeRunner::available()) liveStatus_->setText(kLive[i][1]); });
    connect(bottom_, &QTabWidget::currentChanged, this, [this](int i) {
        bool live = bottom_->widget(i) && bottom_->tabText(i).startsWith("Live");
        header_->setMode(live);
    });
}

// ---------------------------------------------------------------- inputs

bool SyscallLabPage::loadSample(const QString& id) {
    const LabSample* s = findLabSample(id.toStdString());
    if (!s) return false;
    bar_->pause();
    loading_ = true;
    debounce_->stop();
    sampleId_ = id;
    int i = scenario_->findData(id);
    if (i >= 0) scenario_->setCurrentIndex(i);
    editor_->setPlainText(q(s->source));
    progName_->setText(q(s->programName));
    QStringList cmds;
    for (const std::string& c : s->shell) cmds << q(c);
    if (cmds.isEmpty()) cmds << "./" + q(s->programName);
    script_->setText(cmds.join("; "));
    policy_->setCurrentIndex(policy_->findData((int)s->policy));
    quantum_->setValue(1);
    seed_->setValue((int)s->seed);
    forkFail_->setCurrentIndex(s->forkFail == ForkFail::None ? 0 : s->forkFail == ForkFail::All ? 1 : 2);
    failNth_->setValue(s->failNth);
    reaper_->setCurrentIndex(reaper_->findData(s->reaperPid) >= 0 ? reaper_->findData(s->reaperPid) : 0);
    firstPid_->setValue(s->firstPid);
    expected_->setText(QString("<b>%1</b>%2 - %3<br><i>Expected:</i> %4")
                           .arg(q(s->task), s->journal ? " (original Lab Journal 06 program)" : " (additional educational example, not a journal task)",
                                q(s->description).toHtmlEscaped(), q(s->expected).toHtmlEscaped()));
    loading_ = false;
    selected_ = -1;
    bool ok = rebuild();
    emit logMessage(QString("System call laboratory: loaded %1").arg(q(s->title)));
    return ok;
}

void SyscallLabPage::setSource(const QString& source, const QString& programName) {
    loading_ = true;
    editor_->setPlainText(source);
    if (!programName.isEmpty()) {
        progName_->setText(programName);
        script_->setText("./" + programName);
    }
    scenario_->setCurrentIndex(0);
    sampleId_.clear();
    expected_->setText("<i>Custom program</i>");
    loading_ = false;
    rebuild();
}

QString SyscallLabPage::source() const { return editor_->toPlainText(); }
void SyscallLabPage::setPolicy(Policy p) { policy_->setCurrentIndex(policy_->findData((int)p)); }
Policy SyscallLabPage::policy() const { return (Policy)policy_->currentData().toInt(); }
void SyscallLabPage::setSeed(unsigned s) { seed_->setValue((int)s); }
void SyscallLabPage::setQuantum(int q) { quantum_->setValue(q); }
void SyscallLabPage::setForkFailure(ForkFail f, int nth) {
    loading_ = true;
    failNth_->setValue(nth);
    loading_ = false;
    forkFail_->setCurrentIndex(f == ForkFail::None ? 0 : f == ForkFail::All ? 1 : 2);
    rebuild();
}
void SyscallLabPage::setReaperPid(int pid) { int i = reaper_->findData(pid); if (i >= 0) reaper_->setCurrentIndex(i); }
void SyscallLabPage::setShellScript(const QStringList& cmds) { script_->setText(cmds.join("; ")); rebuild(); }
void SyscallLabPage::setLimits(int maxProcs, int maxSteps, int maxLoop, int maxOutputKb) {
    loading_ = true;
    maxProcs_->setValue(maxProcs);
    maxSteps_->setValue(maxSteps);
    maxLoop_->setValue(maxLoop);
    maxOut_->setValue(maxOutputKb);
    loading_ = false;
    rebuild();
}

void SyscallLabPage::scheduleRebuild() { debounce_->start(); }

Config SyscallLabPage::configFromInputs() const {
    Config c;
    c.source = editor_->toPlainText().toStdString();
    c.programName = progName_->text().trimmed().toStdString();
    for (const QString& s : script_->text().split(';', Qt::SkipEmptyParts))
        if (!s.trimmed().isEmpty()) c.shellScript.push_back(s.trimmed().toStdString());
    c.policy = policy();
    c.quantum = quantum_->value();
    c.seed = (unsigned)seed_->value();
    c.forkFail = forkFail_->currentIndex() == 0 ? ForkFail::None : forkFail_->currentIndex() == 1 ? ForkFail::All : ForkFail::Nth;
    c.failNth = failNth_->value();
    c.reaperPid = reaper_->currentData().toInt();
    c.firstPid = firstPid_->value();
    c.maxProcs = maxProcs_->value();
    c.maxSteps = maxSteps_->value();
    c.maxLoopIter = maxLoop_->value();
    c.maxOutput = maxOut_->value() * 1024;
    return c;
}

// New simulation from the inputs: compile, then (automatic policies) run to the end so the
// playback can move through the whole trace; Manual mode starts at the first instruction choice.
bool SyscallLabPage::rebuild() {
    debounce_->stop();
    bar_->pause();
    Policy p = policy();
    quantum_->setEnabled(p == Policy::RoundRobin);
    seed_->setEnabled(p == Policy::Seeded);
    failNth_->setEnabled(forkFail_->currentIndex() == 2);
    lab_.reset();
    compileError_.clear();
    try {
        lab_ = std::make_unique<SysLab>(configFromInputs());
    } catch (const CompileError& e) {
        compileError_ = e.what();
        editor_->setErrorLine(e.line);
    } catch (const std::exception& e) {
        compileError_ = e.what();
        editor_->setErrorLine(0);
    }
    if (!lab_) {
        error_->setText("<span style='color:" + ui::semError().name() + "'><b>Not runnable:</b> " + compileError_.toHtmlEscaped() + "</span>");
        header_->setStatus("Fix the program: " + compileError_, ui::semError());
        editor_->setMarkers({});
        tree_->clear("The program could not be compiled:\n" + compileError_ + "\n\nThe simulation runs again as soon as the error is fixed.");
        timeline_->setTrace(nullptr);
        shownPos_ = -1;
        shown_ = State();
        bar_->setLength(0);
        updateManual();
        return false;
    }
    editor_->setErrorLine(0);
    error_->setText("<span style='color:" + ui::semRunning().darker(130).name() + "'>Program valid: " +
                    QString::number(lab_->program()->stmtLines().size()) + " executable lines.</span>");
    if (p == Policy::Manual) lab_->drainSystem();
    else lab_->runToEnd();
    afterTraceChange(p == Policy::Manual ? lab_->length() : 0, false);
    const State& e = lab_->state();
    QString end = e.halted ? QString("HALTED: %1").arg(q(e.haltReason)) :
                  p == Policy::Manual ? "Manual mode: choose the process that executes each instruction" :
                  QString("%1 steps, %2 processes created, finished at t = %3").arg(lab_->length()).arg(e.stats.created).arg(secs(e.timeMs));
    header_->setStatus(end, e.halted ? ui::semError() : QColor());
    emit logMessage(QString("System call laboratory: %1 (%2)").arg(end, policyName(p)));
    return true;
}

// The trace changed (rebuild or a manual instruction): playback range, timeline, shown step.
void SyscallLabPage::afterTraceChange(int pos, bool animateLast) {
    eventsShown_ = outShown_ = 0;
    shownPos_ = -1;
    timeline_->setTrace(lab_.get());
    bar_->setLength(lab_ ? lab_->length() : 0);
    animateNext_ = animateLast;
    bar_->setPosition(pos);
    animateNext_ = false;
}

void SyscallLabPage::runToEnd() {
    bar_->pause();
    bar_->setPosition(bar_->length());
}

void SyscallLabPage::pause() { bar_->pause(); }

QString SyscallLabPage::execute(int pid) {
    if (!lab_) return "the program is not valid";
    if (pid <= 0) return "choose a Ready process";
    bar_->pause();
    int pos = bar_->position();
    if (pos < lab_->length()) lab_->truncate(pos);       // a new branch from the shown step
    lab_->drainSystem();
    std::string why;
    if (!lab_->step(pid, &why)) {
        afterTraceChange(lab_->length(), false);
        return q(why);
    }
    int at = lab_->length();
    lab_->drainSystem();
    if (policy() != Policy::Manual) lab_->runToEnd();     // the automatic policy continues from the choice
    afterTraceChange(policy() == Policy::Manual ? lab_->length() : at, true);
    emit logMessage(QString("System call laboratory (manual): PID %1 executed %2").arg(pid).arg(q(lab_->steps()[at].summary)));
    return QString();
}

void SyscallLabPage::selectProcess(int pid) {
    selected_ = pid;
    tree_->setSelected(pid);
    updateInspector();
}

// ---------------------------------------------------------------- display of one step

void SyscallLabPage::showPosition(int pos, bool forward) {
    if (!lab_) return;
    bool step1 = forward && pos == shownPos_ + 1;
    shown_ = lab_->stateAt(pos);
    const StepInfo& si = lab_->steps()[pos];
    std::vector<Event> evs(lab_->events().begin() + si.evBegin, lab_->events().begin() + si.evEnd);
    tree_->setState(&shown_, evs, step1, bar_->animMs());
    if (selected_ < 0 || !shown_.find(selected_)) {
        selected_ = -1;
        for (const Proc& p : shown_.procs) if (!p.system) { selected_ = p.pid; break; }
        if (si.actor > 0) selected_ = si.actor;
        tree_->setSelected(selected_);
    } else if (step1 && si.actor > 0) {
        selected_ = si.actor;
        tree_->setSelected(selected_);
    }
    QString who = si.system ? "system" : QString("PID %1").arg(si.actor);
    stepText_->setText(QString("<b>Step %1 / %2</b> &nbsp; t = %3 &nbsp; <b>%4</b>: %5")
                           .arg(pos).arg(lab_->length()).arg(secs(shown_.timeMs), who, q(si.summary).toHtmlEscaped()));
    shownPos_ = pos;
    updateEditorMarkers();
    updateInspector();
    updateTerminal(pos, step1);
    updateEvents(pos, step1);
    updateProcessTable();
    updateStats();
    updateManual();
    timeline_->setPosition(pos);
    if (shown_.halted && pos == lab_->length()) header_->setStatus("HALTED: " + q(shown_.haltReason), ui::semError());
}

void SyscallLabPage::updateEditorMarkers() {
    std::vector<SyscallEditor::Marker> m;
    if (lab_ && shownPos_ >= 0) {
        int actor = lab_->steps()[shownPos_].actor;
        for (const Proc& p : shown_.procs) {
            if (p.system || !p.alive() || p.image != lab_->program()) continue;
            m.push_back({p.line(), p.pid, ui::pidColor(p.pid), p.pid == actor,
                         QString("PID %1 (%2): next instruction at line %3").arg(p.pid).arg(pstateName(p.state)).arg(p.line())});
        }
        // the line the actor just executed
        const StepInfo& si = lab_->steps()[shownPos_];
        if (si.actor > 0 && si.line > 0) {
            const Proc* a = shown_.find(si.actor);
            if (a && a->image == lab_->program() && a->line() != si.line)
                m.push_back({si.line, si.actor, ui::pidColor(si.actor), true, QString("PID %1 executed line %2 in this step").arg(si.actor).arg(si.line)});
        }
    }
    editor_->setMarkers(m);
}

void SyscallLabPage::updateInspector() {
    fields_->setRowCount(0);
    vars_->setRowCount(0);
    history_->clear();
    imageBox_->setVisible(false);
    const Proc* p = shown_.find(selected_);
    if (!lab_ || !p) return;
    int r = 0;
    auto row = [&](const QString& a, const QString& b) { setRow(fields_, r++, a, b); };
    row("PID", QString::number(p->pid) + (p->system ? "  (modelled system process)" : "  (simulated)"));
    row("PPID (current parent)", QString::number(p->ppid));
    row("Original parent", QString::number(p->origPpid) + (p->origPpid != p->ppid ? "  (re-parented)" : ""));
    row("State", QString("%1  (ps: %2)").arg(pstateName(p->state)).arg(psStat(p->state)));
    row("Waiting reason", p->waitReason.empty() ? "-" : q(p->waitReason));
    row("Current source line", p->system ? "-" : QString::number(p->line()));
    row("Program image", p->image ? q(p->image->name) : "-");
    row("Command line", q(p->cmd));
    row("fork() return value", p->lastForkRet == -999999 ? "-" : QString::number(p->lastForkRet) +
                                   (p->lastForkRet == 0 ? "  (this process is the child)" : p->lastForkRet > 0 ? "  (parent: the child's PID)" : "  (failed)"));
    row("Last system call", p->lastCall.empty() ? "-" : q(p->lastCall));
    row("errno", p->lastErrno ? QString::number(p->lastErrno) : "0");
    if (p->state == PState::Zombie || p->state == PState::Reaped) {
        row("Exit status (decoded)", p->termSignal ? QString("killed by signal %1").arg(p->termSignal) : QString::number(p->exitCode));
        row("Wait status (encoded)", QString("%1  (0x%2)").arg(p->waitStatus).arg(p->waitStatus, 4, 16, QChar('0')));
    } else {
        row("Exit status", "- (still running)");
    }
    QStringList kids, made;
    for (int c : p->children) kids << QString::number(c);
    for (int c : p->forked) made << QString::number(c);
    row("Children (current)", kids.isEmpty() ? "-" : kids.join(", "));
    row("Children created (ancestry)", made.isEmpty() ? "-" : made.join(", "));
    row("Instructions executed", QString::number(p->instructions));
    row("Sleep wake-up time", p->wakeAt >= 0 ? secs(p->wakeAt) : "-");
    row("Created at", secs(p->createdAt));
    if (p->exitedAt >= 0) row("Exited at", secs(p->exitedAt));
    if (p->reapedAt >= 0) row("Reaped at / by", QString("%1 by PID %2").arg(secs(p->reapedAt)).arg(p->reapedBy));
    if (p->execs) row("exec() count", QString::number(p->execs));
    fields_->resizeRowsToContents();
    // variables (each process has its own copy)
    if (p->image) {
        int v = 0;
        for (size_t i = 0; i < p->vars.size(); ++i) {
            vars_->setRowCount(v + 1);
            const Value& x = p->vars[i];
            QString val = !p->init[i] ? "(uninitialised)" : x.kind == Value::Int ? QString::number(x.i) :
                          x.kind == Value::Str ? "\"" + q(p->image->strings[x.i]).replace("\n", "\\n") + "\"" : x.kind == Value::Null ? "NULL" : "?";
            if (x.kind == Value::Int && p->init[i] && p->image->varNames[i] == "status" && x.i > 0)
                val += QString("  (encoded; WEXITSTATUS = %1)").arg((x.i >> 8) & 0xff);
            vars_->setItem(v, 0, new QTableWidgetItem(q(p->image->varNames[i])));
            vars_->setItem(v, 1, new QTableWidgetItem(val));
            vars_->setItem(v, 2, new QTableWidgetItem(p->cow[i] ? "shared after fork (copy-on-write)" : "private"));
            ++v;
        }
        if (v == 0) { vars_->setRowCount(1); vars_->setItem(0, 0, new QTableWidgetItem("(no variables)")); }
        if (p->image->generated) {
            imageBox_->setVisible(true);
            QStringList lines = q(p->image->source).split('\n');
            int cur = p->line();
            for (int i = 0; i < lines.size(); ++i) lines[i] = QString(i + 1 == cur ? "=> " : "   ") + QString("%1  ").arg(i + 1, 2) + lines[i];
            imageView_->setPlainText(lines.join('\n'));
        }
    }
    // history (this process, up to the shown step)
    int end = lab_->steps()[shownPos_].evEnd;
    int count = 0;
    for (int i = end - 1; i >= 0 && count < 300; --i) {
        const Event& e = lab_->events()[i];
        if (e.pid != p->pid && e.other != p->pid) continue;
        auto* it = new QListWidgetItem(QString("#%1 %2  %3").arg(e.step).arg(secs(e.timeMs), q(e.text)));
        if (e.pid != p->pid) it->setForeground(palette().placeholderText().color());
        history_->insertItem(0, it);
        ++count;
    }
    history_->scrollToBottom();
}

void SyscallLabPage::updateTerminal(int pos, bool forward) {
    const StepInfo& si = lab_->steps()[pos];
    if (!forward || outShown_ > si.outEnd) { terminal_->clear(); outShown_ = 0; }
    QTextCursor c(terminal_->document());
    c.movePosition(QTextCursor::End);
    for (int i = outShown_; i < si.outEnd; ++i) {
        const OutChunk& o = lab_->output()[i];
        QTextCharFormat f;
        if (!o.shell) {
            QColor col = ui::pidColor(o.pid);
            f.setForeground(ui::darkTheme() ? col.lighter(125) : col.darker(150));
            f.setToolTip(QString("written by PID %1 (step %2)").arg(o.pid).arg(o.step));
        } else f.setForeground(terminal_->palette().text().color());
        c.insertText(q(o.text), f);
    }
    outShown_ = si.outEnd;
    terminal_->verticalScrollBar()->setValue(terminal_->verticalScrollBar()->maximum());
}

void SyscallLabPage::updateEvents(int pos, bool forward) {
    const StepInfo& si = lab_->steps()[pos];
    const int maxRows = 3000;
    int from = std::max(0, si.evEnd - maxRows);
    if (!forward || eventsShown_ > si.evEnd || eventsShown_ < from) { events_->setRowCount(0); eventsShown_ = from; }
    events_->setUpdatesEnabled(false);
    for (int i = eventsShown_; i < si.evEnd; ++i) {
        const Event& e = lab_->events()[i];
        int r = events_->rowCount();
        events_->insertRow(r);
        QStringList cells = {QString::number(e.step), secs(e.timeMs), e.pid ? QString::number(e.pid) : "-", evName(e.kind),
                             e.line ? QString::number(e.line) : "", q(e.text)};
        for (int k = 0; k < cells.size(); ++k) {
            auto* it = new QTableWidgetItem(cells[k]);
            if (k == 5) it->setToolTip(cells[k]);
            if (e.kind == Ev::ForkFail || e.kind == Ev::ExecFail || e.kind == Ev::Fault || e.kind == Ev::Limit) it->setForeground(ui::semError());
            events_->setItem(r, k, it);
        }
    }
    while (events_->rowCount() > maxRows) events_->removeRow(0);
    eventsShown_ = si.evEnd;
    events_->setUpdatesEnabled(true);
    events_->scrollToBottom();
}

void SyscallLabPage::updateProcessTable() {
    ptable_->setRowCount(0);
    for (const Proc& p : shown_.procs) {
        int r = ptable_->rowCount();
        ptable_->insertRow(r);
        QStringList kids;
        for (int c : p.children) kids << QString::number(c);
        QString ex = p.state == PState::Zombie || p.state == PState::Reaped ? (p.termSignal ? QString("sig %1").arg(p.termSignal) : QString::number(p.exitCode)) : "";
        QString ws = p.waitStatus >= 0 && !p.alive() ? QString::number(p.waitStatus) : "";
        QStringList c = {QString::number(p.pid), QString::number(p.ppid), QString::number(p.origPpid),
                         p.state == PState::Zombie ? QString("[%1] <defunct>").arg(q(p.name)) : q(p.cmd),
                         pstateName(p.state), QString(psStat(p.state)), p.system ? "" : QString::number(p.line()), kids.join(" "), ex, ws,
                         p.system ? "" : QString::number(p.instructions)};
        for (int k = 0; k < c.size(); ++k) {
            auto* it = new QTableWidgetItem(c[k]);
            if (k == 4 && !p.system) ui::shade(it, sysStateColor(p.state).lighter(150));
            if (p.state == PState::Reaped || p.system) it->setForeground(palette().placeholderText().color());
            ptable_->setItem(r, k, it);
        }
        if (p.pid == selected_) ptable_->selectRow(r);
    }
}

void SyscallLabPage::updateStats() {
    const Stats& s = shown_.stats;
    Counts c = shown_.counts();
    struct R { const char* name; QString value; const char* def; };
    std::vector<R> rows = {
        {"Total processes created", QString::number(s.created), "cumulative: every program process ever created, including the original program(s) started by the shell"},
        {"Child processes created", QString::number(s.childrenCreated), "processes created by a successful fork()"},
        {"Successful fork() calls", QString::number(s.forkOk), "fork() returned a PID to the parent and 0 to a new child"},
        {"Failed fork() calls", QString::number(s.forkFail), "fork() returned -1 (simulated EAGAIN); no child was created"},
        {"Existing process entries", QString::number(c.existing), "NOW in the process table (Ready, Running, Waiting, Sleeping or Zombie); not reaped yet"},
        {"Ready", QString::number(c.ready), "waiting for the virtual CPU"},
        {"Running", QString::number(c.running), "holding the single virtual CPU (at most 1)"},
        {"Waiting", QString::number(c.waiting), "blocked in wait() / waitpid() until a child terminates"},
        {"Sleeping", QString::number(c.sleeping), "blocked in sleep() until the simulated clock reaches the wake-up time"},
        {"Zombie", QString::number(c.zombie), "terminated, but the entry (with the exit status) is kept until the parent waits"},
        {"Reaped", QString::number(s.reaped), "cumulative: zombies removed from the process table by wait() or by the shell / init"},
        {"Orphan re-parenting events", QString::number(s.reparented), "a parent terminated before its child; the child was adopted by the reaper"},
        {"Successful exec()", QString::number(s.execOk), "program image replaced (same PID, no new process)"},
        {"Failed exec()", QString::number(s.execFail), "exec returned -1; the original program continued"},
        {"Executed instructions", QString::number(s.instructions), "instruction steps of program processes (a statement or a statement part ending in a system call)"},
        {"Simulated elapsed time", secs(shown_.timeMs), "1 ms per instruction plus sleep() time; idle periods are skipped by a clock jump"},
        {"Output events", QString::number(s.outputEvents), "printf / puts / perror calls of program processes"},
        {"Terminal output", QString("%1 bytes").arg(s.outputBytes), "everything written to the simulated terminal, including the shell"},
        {"System actions", QString::number(s.systemActions), "steps of the modelled system: shell commands, reaping by shell / init, wake-ups, clock jumps"},
    };
    stats_->setRowCount((int)rows.size());
    for (int i = 0; i < (int)rows.size(); ++i) {
        stats_->setItem(i, 0, new QTableWidgetItem(rows[i].name));
        stats_->setItem(i, 1, new QTableWidgetItem(rows[i].value));
        auto* d = new QTableWidgetItem(rows[i].def);
        d->setToolTip(rows[i].def);
        stats_->setItem(i, 2, d);
    }
    stats_->resizeColumnToContents(0);
    stats_->resizeColumnToContents(1);
}

void SyscallLabPage::updateManual() {
    runnable_->clear();
    bool ok = lab_ && shownPos_ >= 0 && !shown_.halted;
    if (ok)
        for (const Proc& p : shown_.procs)
            if (!p.system && p.runnable())
                runnable_->addItem(QString("PID %1  (%2, line %3)").arg(p.pid).arg(q(p.name)).arg(p.line()), p.pid);
    if (selected_ > 0) { int i = runnable_->findData(selected_); if (i >= 0) runnable_->setCurrentIndex(i); }
    execBtn_->setEnabled(ok && runnable_->count() > 0);
    endBtn_->setEnabled(lab_ && bar_->length() > 0);
    if (!lab_) manualHint_->setText("");
    else if (runnable_->count() == 0) manualHint_->setText(shown_.halted ? "The simulation was halted by a limit." :
                                                           "No process is Ready at this step (all are blocked, sleeping or finished).");
    else if (policy() == Policy::Manual) manualHint_->setText(QString("Manual mode: %1 Ready process(es). Different choices give different (legal) output orders.").arg(runnable_->count()));
    else manualHint_->setText("Pick a process to run it NOW instead of the policy's choice; the rest of the run is recomputed.");
}

QString SyscallLabPage::runShell(const QString& cmd) {
    QString c = cmd.trimmed();
    if (c.isEmpty()) return QString();
    QString out = lab_ ? q(SysLab::shellQuery(shown_, lab_->config(), c.toStdString())) : "no valid program\n";
    shellOut_->appendPlainText(QString("[step %1, t = %2] $ %3\n%4").arg(shownPos_).arg(secs(shown_.timeMs), c, out.trimmed()));
    return out;
}

// ---------------------------------------------------------------- read-out (tests, export)

QString SyscallLabPage::inspectorText() const {
    QString t;
    for (int r = 0; r < fields_->rowCount(); ++r)
        if (fields_->item(r, 0) && fields_->item(r, 1)) t += fields_->item(r, 0)->text() + ": " + fields_->item(r, 1)->text() + "\n";
    for (int r = 0; r < vars_->rowCount(); ++r)
        if (vars_->item(r, 0) && vars_->item(r, 1)) t += "var " + vars_->item(r, 0)->text() + " = " + vars_->item(r, 1)->text() + "\n";
    return t;
}

QString SyscallLabPage::terminalText() const { return terminal_->toPlainText(); }
QString SyscallLabPage::statusText() const { return header_->status(); }

QString SyscallLabPage::statistic(const QString& name) const {
    for (int r = 0; r < stats_->rowCount(); ++r)
        if (stats_->item(r, 0) && stats_->item(r, 0)->text() == name) return stats_->item(r, 1)->text();
    return QString();
}

bool SyscallLabPage::startLiveDemo(const QString& key) {
    int i = liveDemo_->findText(key);
    if (i < 0 || !NativeRunner::available()) return false;
    liveDemo_->setCurrentIndex(i);
    if (!native_->start({key})) return false;
    NativeRunner::showEvents(liveTable_, {});
    liveStart_->setEnabled(false);
    liveStop_->setEnabled(true);
    liveStatus_->setText(kLive[i][1]);
    bottom_->setCurrentIndex(bottom_->count() - 1);
    emit logMessage("System call laboratory live demo started: " + key);
    return true;
}

bool SyscallLabPage::liveRunning() const { return native_->running(); }
int SyscallLabPage::liveExitCode() const { return native_->lastExitCode(); }

QString SyscallLabPage::reportText() const {
    if (!lab_) return "(the program is not valid: " + compileError_ + ")\n";
    const State& e = lab_->state();
    QString t = QString("Program ./%1, %2, %3 steps, finished at t = %4%5\n")
                    .arg(q(lab_->config().programName), policyName(lab_->config().policy)).arg(lab_->length()).arg(secs(e.timeMs))
                    .arg(e.halted ? " (HALTED: " + q(e.haltReason) + ")" : "");
    t += QString("Processes created %1 (children %2), forks ok/failed %3/%4, reaped %5, re-parented %6, exec ok/failed %7/%8, "
                 "instructions %9\n")
             .arg(e.stats.created).arg(e.stats.childrenCreated).arg(e.stats.forkOk).arg(e.stats.forkFail).arg(e.stats.reaped)
             .arg(e.stats.reparented).arg(e.stats.execOk).arg(e.stats.execFail).arg(e.stats.instructions);
    t += "Terminal:\n" + q(lab_->terminalText(lab_->length())) + "\n";
    return t;
}

QString SyscallLabPage::csvSection() const {
    QString c = "pid,ppid,original_ppid,command,state,exit_status,wait_status,instructions\n";
    if (!lab_) return c;
    for (const Proc& p : lab_->state().procs) {
        if (p.system) continue;
        c += QString("%1,%2,%3,%4,%5,%6,%7,%8\n").arg(p.pid).arg(p.ppid).arg(p.origPpid).arg(q(p.cmd).replace(',', ' '))
                 .arg(pstateName(p.state)).arg(p.exitCode).arg(p.waitStatus).arg(p.instructions);
    }
    return c;
}
