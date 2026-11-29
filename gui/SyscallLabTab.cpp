// SyscallLabTab.cpp - Processes > System Call Laboratory: six animated process simulations
// (display only; every result comes from the deterministic model in core/syslab.*).
#include "SyscallLabTab.h"
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include "ModuleKit.h"
#include "Style.h"
#include "SyscallViews.h"
#include "Theme.h"

using namespace syslab;

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
QString secs(long long ms) { return QString("%1.%2 s").arg(ms / 1000).arg(ms % 1000, 3, 10, QChar('0')); }

// Trimmed text of one source line of a program image.
QString lineText(const Program& p, int line) {
    QStringList l = q(p.source).split('\n');
    if (line < 1 || line > l.size()) return QString();
    QString t = l[line - 1].trimmed();
    return t;
}
}

SyscallLabPage::SyscallLabPage(QWidget* parent) : QWidget(parent) {
    header_ = new ModuleHeader("System Call Laboratory",
        "Watch processes being created, waiting, terminating and being adopted. Choose a simulation and press Run. "
        "Processes and PIDs are simulated; nothing runs natively.");

    // ---------------------------------------------------------------- left: the six simulations
    auto* cfgW = new QWidget;
    auto* cv = new QVBoxLayout(cfgW);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(6);
    cv->addWidget(new QLabel("<b>Simulation</b>"));
    modes_ = new QButtonGroup(this);
    modes_->setExclusive(true);
    for (SimMode m : simModes()) {
        auto* b = new QPushButton(q(simModeTitle(m)).replace("&", "&&"));   // "&&" shows a literal &
        b->setCheckable(true);
        b->setToolTip(q(simModeExplanation(m)));
        b->setAccessibleName(q(simModeTitle(m)));
        b->setMinimumHeight(fontMetrics().height() * 2);
        modes_->addButton(b, (int)m);
        cv->addWidget(b);
    }
    auto* ch = new QHBoxLayout;
    childrenLabel_ = new QLabel("Direct children:");
    children_ = new QSpinBox;
    children_->setRange(1, 8);
    children_->setValue(3);
    children_->setToolTip("How many children the parent creates (one fork() per loop iteration)");
    ch->addWidget(childrenLabel_);
    ch->addWidget(children_);
    ch->addStretch(1);
    cv->addLayout(ch);
    explain_ = new QLabel;
    explain_->setWordWrap(true);
    explain_->setTextFormat(Qt::RichText);
    cv->addSpacing(4);
    cv->addWidget(explain_);
    cv->addStretch(1);

    // ---------------------------------------------------------------- centre: animated process tree
    stepText_ = new QLabel;
    stepText_->setWordWrap(true);
    stepText_->setTextFormat(Qt::RichText);
    stepText_->setMinimumHeight(fontMetrics().height() * 2 + 6);
    tree_ = new ProcessTreeView;
    auto* zin = new QToolButton; zin->setText("+"); zin->setToolTip("Zoom in");
    auto* zout = new QToolButton; zout->setText("-"); zout->setToolTip("Zoom out");
    auto* zfit = new QToolButton; zfit->setText("Fit"); zfit->setToolTip("Fit the tree into the view (or double-click it)");
    auto* centerW = new QWidget;
    auto* cl = new QVBoxLayout(centerW);
    cl->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    top->addWidget(stepText_, 1);
    top->addWidget(zout);
    top->addWidget(zin);
    top->addWidget(zfit);
    cl->addLayout(top);
    cl->addWidget(tree_, 1);

    // ---------------------------------------------------------------- right: the selected process
    fields_ = new QTableWidget(0, 2);
    fields_->setHorizontalHeaderLabels({"Selected process", ""});
    fields_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    fields_->horizontalHeader()->setStretchLastSection(true);
    fields_->verticalHeader()->setVisible(false);
    fields_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fields_->setWordWrap(true);
    fields_->setMinimumHeight(80);

    // ---------------------------------------------------------------- bottom
    bar_ = new PlaybackBar;
    bar_->setStopVisible(false);
    bottom_ = new QTabWidget;
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setAccessibleName("Event log");
    bottom_->addTab(log_, "Event log");
    terminal_ = new QPlainTextEdit;
    terminal_->setReadOnly(true);
    terminal_->setAccessibleName("Simulated terminal");
    code_ = new SyscallEditor;
    code_->setReadOnly(true);
    code_->setAccessibleName("C code of the simulation (read-only)");
    terminal_->setFont(code_->font());
    bottom_->addTab(terminal_, "Terminal");
    bottom_->addTab(code_, "C code (read-only)");

    assembleModule(this, header_, cfgW, titledBox("Processes (simulated)", centerW),
                   titledBox("Process details", fields_), bar_, bottom_, "System Call Laboratory");

    // ---------------------------------------------------------------- connections
    connect(modes_, &QButtonGroup::idClicked, this, [this](int id) {
        if (loading_) return;
        SimMode m = (SimMode)id;
        if (!(loader_ ? loader_(m) : setMode(m))) {           // cancelled: keep the current mode checked
            loading_ = true;
            if (auto* b = modes_->button((int)mode_)) b->setChecked(true);
            loading_ = false;
        }
    });
    connect(children_, &QSpinBox::valueChanged, this, [this] { if (!loading_ && mode_ == SimMode::MultipleChildren) rebuild(); });
    connect(bar_, &PlaybackBar::positionChanged, this, [this](int pos, bool fwd) { showPosition(pos, fwd); });
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { rebuild(); });
    connect(tree_, &ProcessTreeView::processClicked, this, [this](int pid) { selectProcess(pid); });
    connect(zin, &QToolButton::clicked, tree_, [this] { tree_->zoomBy(1.2); });
    connect(zout, &QToolButton::clicked, tree_, [this] { tree_->zoomBy(1 / 1.2); });
    connect(zfit, &QToolButton::clicked, tree_, &ProcessTreeView::fit);

    setMode(SimMode::ParentChild);
}

int SyscallLabPage::modeButtonCount() const { return (int)modes_->buttons().size(); }

bool SyscallLabPage::setMode(SimMode m) {
    bool known = false;
    for (SimMode x : simModes()) known = known || x == m;
    if (!known) return false;
    bar_->pause();
    mode_ = m;
    loading_ = true;
    if (auto* b = modes_->button((int)m)) b->setChecked(true);
    bool multi = m == SimMode::MultipleChildren;
    childrenLabel_->setVisible(multi);
    children_->setVisible(multi);
    explain_->setText(QString("<b>%1</b><br>%2<br><br><i>Press Run, or step with Next / Previous. Click a process to see its "
                              "details.</i>").arg(q(simModeTitle(m)), q(simModeExplanation(m)).toHtmlEscaped()));
    loading_ = false;
    selected_ = -1;
    bool ok = rebuild();
    emit logMessage("System call laboratory: " + q(simModeTitle(m)));
    return ok;
}

void SyscallLabPage::setChildren(int n) { children_->setValue(n); }
int SyscallLabPage::children() const { return children_->value(); }

// New simulation of the current mode: the whole run is computed at once (it is short and bounded),
// then played back from step 0.
bool SyscallLabPage::rebuild() {
    bar_->pause();
    Config c = simModeConfig(mode_, children_->value());
    lab_ = std::make_unique<SysLab>(c);
    lab_->runToEnd();
    code_->setPlainText(q(c.source));
    terminal_->clear();
    log_->clear();
    outShown_ = logShown_ = 0;
    shownPos_ = -1;
    bar_->setLength(lab_->length());
    bar_->setPosition(0);
    header_->setStatus(QString("%1: %2 steps, %3 process(es) - press Run").arg(q(simModeTitle(mode_))).arg(lab_->length())
                           .arg(lab_->state().stats.created));
    return true;
}

void SyscallLabPage::runToEnd() { bar_->pause(); bar_->setPosition(bar_->length()); }
void SyscallLabPage::pause() { bar_->pause(); }

void SyscallLabPage::selectProcess(int pid) {
    selected_ = pid;
    tree_->setSelected(pid);
    updateInspector();
}

void SyscallLabPage::showPosition(int pos, bool forward) {
    if (!lab_) return;
    bool step1 = forward && pos == shownPos_ + 1;
    shown_ = lab_->stateAt(pos);
    const StepInfo& si = lab_->steps()[pos];
    std::vector<Event> evs(lab_->events().begin() + si.evBegin, lab_->events().begin() + si.evEnd);
    tree_->setState(&shown_, evs, step1, bar_->animMs());
    // follow the process that acts; keep the user's choice otherwise
    const Proc* sel = shown_.find(selected_);
    if (si.actor > 0 && (step1 || !sel || sel->system)) selected_ = si.actor;
    if (!shown_.find(selected_) || shown_.find(selected_)->system) {
        selected_ = -1;
        for (const Proc& p : shown_.procs) if (!p.system) { selected_ = p.pid; break; }
    }
    tree_->setSelected(selected_);
    QString who = pos == 0 ? "start" : si.system ? "system" : QString("PID %1").arg(si.actor);
    QString what = pos == 0 ? "the program is ready; press Run or Next" : q(si.summary).toHtmlEscaped();
    stepText_->setText(QString("<b>Step %1 / %2</b> &nbsp; t = %3 &nbsp; <b>%4</b>: %5")
                           .arg(pos).arg(lab_->length()).arg(secs(shown_.timeMs), who, what));
    shownPos_ = pos;
    // markers in the read-only code: where each live process is
    std::vector<SyscallEditor::Marker> m;
    for (const Proc& p : shown_.procs)
        if (!p.system && p.alive())
            m.push_back({p.line(), p.pid, ui::pidColor(p.pid), p.pid == si.actor,
                         QString("PID %1 (%2) at line %3").arg(p.pid).arg(pstateName(p.state)).arg(p.line())});
    code_->setMarkers(m);
    updateInspector();
    updateBottom(pos, step1);
}

void SyscallLabPage::updateInspector() {
    fields_->setRowCount(0);
    const Proc* p = shown_.find(selected_);
    if (!lab_ || !p) return;
    int r = 0;
    auto row = [&](const QString& a, const QString& b) {
        fields_->insertRow(r);
        fields_->setItem(r, 0, new QTableWidgetItem(a));
        auto* v = new QTableWidgetItem(b);
        v->setToolTip(b);
        fields_->setItem(r, 1, v);
        ++r;
    };
    QString role = p->origPpid == lab_->config().shellPid ? "parent (started by the shell)" : "child";
    row("Process", QString("%1 - %2").arg(q(p->cmd), role));
    row("PID", QString::number(p->pid));
    QString ppid = QString::number(p->ppid);
    if (p->ppid != p->origPpid) ppid += QString("  (adopted by init; created by %1)").arg(p->origPpid);
    else if (p->ppid == lab_->config().shellPid) ppid += "  (the shell)";
    row("PPID", ppid);
    QString st = pstateName(p->state);
    if (p->state == PState::Zombie) st += " - terminated, entry kept until wait()";
    if (p->state == PState::Reaped) st += " - removed from the process table";
    row("State", st);
    QString op;
    switch (p->state) {
        case PState::Waiting: case PState::Sleeping: op = q(p->waitReason); break;
        case PState::Zombie: op = "cannot run any more; waiting to be reaped by its parent"; break;
        case PState::Reaped: op = QString("reaped by %1").arg(p->reapedBy); break;
        default: op = p->image ? QString("line %1: %2").arg(p->line()).arg(lineText(*p->image, p->line())) : QString();
    }
    if (p->state != PState::Reaped && p->lastForkRet != -999999 && p->state != PState::Zombie)
        op += QString("  [fork() returned %1]").arg(p->lastForkRet);
    row("Current operation", op);
    QString ex = "-";
    if (p->state == PState::Zombie || p->state == PState::Reaped) ex = QString::number(p->exitCode);
    row("Exit status", ex);
    fields_->resizeRowsToContents();
}

void SyscallLabPage::updateBottom(int pos, bool forward) {
    const StepInfo& si = lab_->steps()[pos];
    if (!forward) { terminal_->clear(); log_->clear(); outShown_ = 0; logShown_ = 0; }
    QTextCursor c(terminal_->document());
    c.movePosition(QTextCursor::End);
    for (int i = outShown_; i < si.outEnd; ++i) {
        const OutChunk& o = lab_->output()[i];
        QTextCharFormat f;
        if (!o.shell) {
            QColor col = ui::pidColor(o.pid);
            f.setForeground(ui::darkTheme() ? col.lighter(125) : col.darker(150));
        } else f.setForeground(terminal_->palette().text().color());
        c.insertText(q(o.text), f);
    }
    outShown_ = si.outEnd;
    for (int k = std::max(1, logShown_ + 1); k <= pos; ++k) {
        const StepInfo& s = lab_->steps()[k];
        log_->appendPlainText(QString("%1  t=%2  %3%4").arg(k, 3).arg(secs(s.timeMs),
                              s.system ? QString("system: ") : QString("PID %1: ").arg(s.actor), q(s.summary)));
    }
    logShown_ = pos;
    terminal_->verticalScrollBar()->setValue(terminal_->verticalScrollBar()->maximum());
}

QString SyscallLabPage::inspectorText() const {
    QString t;
    for (int r = 0; r < fields_->rowCount(); ++r)
        if (fields_->item(r, 0) && fields_->item(r, 1)) t += fields_->item(r, 0)->text() + ": " + fields_->item(r, 1)->text() + "\n";
    return t;
}
QString SyscallLabPage::terminalText() const { return terminal_->toPlainText(); }
QString SyscallLabPage::logText() const { return log_->toPlainText(); }
QString SyscallLabPage::explanationText() const { return explain_->text(); }

QString SyscallLabPage::reportText() const {
    if (!lab_) return "(no simulation)\n";
    const State& e = lab_->state();
    return QString("Simulation: %1, %2 steps, %3 processes created, finished at t = %4\nTerminal:\n%5\n")
        .arg(q(simModeTitle(mode_))).arg(lab_->length()).arg(e.stats.created).arg(secs(e.timeMs))
        .arg(q(lab_->terminalText(lab_->length())));
}

QString SyscallLabPage::csvSection() const {
    QString c = "pid,ppid,creator,command,state,exit_status\n";
    if (!lab_) return c;
    for (const Proc& p : lab_->state().procs) {
        if (p.system) continue;
        c += QString("%1,%2,%3,%4,%5,%6\n").arg(p.pid).arg(p.ppid).arg(p.origPpid).arg(q(p.cmd)).arg(pstateName(p.state)).arg(p.exitCode);
    }
    return c;
}
