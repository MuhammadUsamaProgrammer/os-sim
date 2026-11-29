// IoTab.cpp - simplified, animation-focused I/O Management page.
// The engine (runIo / compareIo) computes every tick; ioFrames() turns the trace into packets;
// this page only shows them. Playback speed changes the wall-clock rate, never a result.
#include "IoTab.h"
#include <QButtonGroup>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include "BarChartWidget.h"
#include "IoViews.h"
#include "ModuleKit.h"
#include "Style.h"

static const IoMode kModes[3] = {IoMode::Polling, IoMode::Interrupt, IoMode::DMA};

IoTab::IoTab(QWidget* parent) : QWidget(parent) {
    header_ = new ModuleHeader("I/O Management: Polling, Interrupts and DMA",
        "Watch the same data transfer done three ways and see how much CPU time each one needs. "
        "Conceptual logical-tick model: no real hardware is touched.");

    // ---- configuration: mode, number of data units, Compare Modes
    auto* modeRow = new QWidget;
    auto* ml = new QHBoxLayout(modeRow);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(0);
    modeGroup_ = new QButtonGroup(this);
    modeGroup_->setExclusive(true);
    const char* names[3] = {"Polling", "Interrupt", "DMA"};
    const char* tips[3] = {"Polling: the CPU repeatedly checks the device and copies the data itself",
                           "Interrupt-driven I/O: the device interrupts the CPU when data is ready",
                           "Direct Memory Access: the DMA controller moves the data into RAM"};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(names[i]);
        b->setCheckable(true);
        b->setToolTip(tips[i]);
        b->setAccessibleName(QString("Mode %1").arg(names[i]));
        b->setMinimumWidth(10);
        modeGroup_->addButton(b, i);
        ml->addWidget(b, 1);
    }
    modeGroup_->button(0)->setChecked(true);
    // segmented look: the selected mode is filled with the theme's highlight colour (light and dark)
    modeRow->setStyleSheet("QPushButton { padding: 5px 4px; }"
                           "QPushButton:checked { background-color: palette(highlight); color: palette(highlighted-text);"
                           " font-weight: bold; border: 1px solid palette(highlight); }");
    modeInfo_ = new QLabel;
    modeInfo_->setWordWrap(true);
    units_ = new QSpinBox;
    units_->setRange(1, 16);
    units_->setValue(4);
    units_->setToolTip("Number of data units (D1, D2, ...) the device sends to RAM");
    units_->setAccessibleName("Number of data units");
    compareBtn_ = new QPushButton("Compare Modes");
    compareBtn_->setToolTip("Run Polling, Interrupt-driven I/O and DMA on the same workload and compare them");
    auto* hint = new QLabel("Timing costs come from the loaded sample.");
    hint->setWordWrap(true);
    hint->setEnabled(false);
    auto* cfgW = new QWidget;
    auto* cf = new QFormLayout(cfgW);
    cf->setSpacing(8);
    cf->addRow(new QLabel("<b>Mode</b>"));
    cf->addRow(modeRow);
    cf->addRow(modeInfo_);
    cf->addRow("Data units:", units_);
    cf->addRow(compareBtn_);
    cf->addRow(hint);

    // ---- central animation and the short inspector
    view_ = new IoSystemView;
    auto mk = [] { auto* l = new QLabel("-"); l->setWordWrap(true); l->setTextInteractionFlags(Qt::TextSelectableByMouse); return l; };
    cpuL_ = mk(); devL_ = mk(); doneL_ = mk(); leftL_ = mk(); busL_ = mk(); timeL_ = mk();
    explain_ = new QLabel;
    explain_->setWordWrap(true);
    explain_->setFrameShape(QFrame::StyledPanel);
    explain_->setMargin(6);
    explain_->setMinimumHeight(60);
    explain_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto* insW = new QWidget;
    auto* il = new QVBoxLayout(insW);
    auto* form = new QFormLayout;
    form->setSpacing(6);
    form->addRow("CPU:", cpuL_);
    form->addRow("Device:", devL_);
    form->addRow("Transferred:", doneL_);
    form->addRow("Remaining:", leftL_);
    form->addRow("Bus:", busL_);
    form->addRow("Elapsed time:", timeL_);
    il->addLayout(form);
    il->addWidget(new QLabel("<b>What is happening</b>"));
    il->addWidget(explain_);
    il->addStretch(1);

    // ---- playback (Run, Pause/Resume, Prev, Next, Reset, speed)
    bar_ = new PlaybackBar;
    bar_->setStopVisible(false);

    // ---- bottom: timeline, event log, comparison
    bottom_ = new QTabWidget;
    timeline_ = new IoTimeline;
    timelineScroll_ = new QScrollArea;
    timelineScroll_->setWidget(timeline_);
    bottom_->addTab(timelineScroll_, "Timeline");
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    bottom_->addTab(log_, "Event log");
    cmpLanes_ = new IoTimeline;
    auto* lanesScroll = new QScrollArea;
    lanesScroll->setWidget(cmpLanes_);
    lanesScroll->setMinimumHeight(90);
    cmpTable_ = new QTableWidget;
    cmpTable_->verticalHeader()->setVisible(false);
    cmpTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    cmpTable_->setMinimumHeight(110);
    cmpChart_ = new BarChartWidget;
    cmpChart_->setMinimumHeight(150);
    cmpNote_ = new QLabel;
    cmpNote_->setWordWrap(true);
    cmpPage_ = new QWidget;
    auto* cl = new QVBoxLayout(cmpPage_);
    auto* ch = new QHBoxLayout;
    ch->addWidget(cmpTable_, 3);
    ch->addWidget(cmpChart_, 2);
    cl->addWidget(lanesScroll, 2);
    cl->addLayout(ch, 3);
    cl->addWidget(cmpNote_);
    auto* cmpScroll = new QScrollArea;
    cmpPage_->setMinimumHeight(420);
    cmpScroll->setWidget(cmpPage_);
    cmpScroll->setWidgetResizable(true);
    bottom_->addTab(cmpScroll, "Compare modes");

    assembleModule(this, header_, cfgW, titledBox("System", view_), titledBox("Inspector", insW), bar_, bottom_);

    connect(modeGroup_, &QButtonGroup::idClicked, this, [this](int id) { setMode(kModes[id]); });
    connect(units_, &QSpinBox::valueChanged, this, [this] { if (!loading_) rebuild(); });
    connect(compareBtn_, &QPushButton::clicked, this, &IoTab::compareModes);
    connect(bar_, &PlaybackBar::positionChanged, this, &IoTab::showTick);
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { rebuild(); });
    // Pause freezes the packets in mid-flight; the last tick may finish its motion.
    connect(bar_, &PlaybackBar::playingChanged, this, [this](bool playing) {
        if (playing) view_->setFrozen(false);
        else if (bar_->position() < bar_->length()) view_->setFrozen(true);
    });
    loadSample(0);
}

bool IoTab::rebuild() {
    IoParams p = base_;
    p.units = units_->value();
    view_->setTrace(nullptr, nullptr);
    frames_.clear();
    try {
        result_ = runIo(mode_, p);
        compare_ = compareIo(p);
    } catch (const std::exception& e) {
        result_.reset();
        compare_.clear();
        bar_->setLength(0);
        header_->setStatus(QString("Invalid workload: %1").arg(e.what()), ui::semError());
        return false;
    }
    frames_ = ioFrames(*result_);
    view_->setTrace(&*result_, &frames_);
    modeInfo_->setText(QString::fromStdString(ioModeSummary(mode_)));
    log_->clear();
    static const QRegularExpression unitRe("\\bunit (\\d+)");
    for (const IoTick& k : result_->ticks)
        for (const std::string& e : k.events)
            log_->appendPlainText(QString("[t=%1] %2").arg(k.t).arg(QString::fromStdString(e).replace(unitRe, "D\\1")));
    bar_->setLength((int)result_->ticks.size());
    fillComparison();
    showTick(0, false);
    emit logMessage(QString("I/O: %1, %2 data units -> complete at t=%3, useful CPU %4 of %5 ticks")
                        .arg(ioModeName(result_->mode)).arg(p.units).arg(result_->m.completion)
                        .arg(result_->m.useful).arg(result_->m.window));
    return true;
}

void IoTab::showTick(int pos, bool forward) {
    if (!result_) return;
    view_->setPosition(pos, forward ? bar_->animMs() : 0);
    timeline_->setResults({&*result_}, pos);
    timelineScroll_->horizontalScrollBar()->setValue(std::max(0, pos * 14 - timelineScroll_->viewport()->width() / 2));
    const IoFrame f = pos > 0 ? frames_[pos - 1] : ioInitialFrame(*result_);
    cpuL_->setText(QString::fromStdString(f.cpuState));
    devL_->setText(QString::fromStdString(f.deviceStatus));
    doneL_->setText(QString("%1 of %2 data units").arg(f.transferred).arg(result_->params.units));
    leftL_->setText(QString("%1 data unit(s)").arg(f.remaining));
    busL_->setText(QString::fromStdString(f.busActivity));
    timeL_->setText(QString("%1 tick(s)").arg(pos));
    explain_->setText(QString::fromStdString(f.explanation));
    QString st = QString("%1 | t = %2 of %3 | %4").arg(ioModeName(result_->mode)).arg(pos).arg(result_->ticks.size())
                     .arg(QString::fromStdString(f.explanation));
    if (pos == (int)result_->ticks.size())
        st += QString(" | DONE: completion %1 ticks, useful CPU %2, I/O overhead %3, polls %4, interrupts %5")
                  .arg(result_->m.completion).arg(result_->m.useful).arg(result_->m.overhead()).arg(result_->m.polls).arg(result_->m.interrupts);
    header_->setStatus(st);
}

void IoTab::fillComparison() {
    std::vector<const IoResult*> rs;
    for (const IoResult& r : compare_) rs.push_back(&r);
    cmpLanes_->setResults(rs, 0);
    QStringList cols = {"Mode", "Completion time", "CPU useful work", "CPU I/O overhead", "Polling checks", "Interrupts",
                        "CPU utilization"};
    cmpTable_->setColumnCount(cols.size());
    cmpTable_->setHorizontalHeaderLabels(cols);
    cmpTable_->setRowCount((int)compare_.size());
    QStringList cats;
    std::vector<std::vector<double>> vals(3);
    for (int i = 0; i < (int)compare_.size(); ++i) {
        const IoMetrics& m = compare_[i].m;
        QStringList c = {ioModeName(compare_[i].mode), QString("%1 ticks").arg(m.completion), QString("%1 ticks").arg(m.useful),
                         QString("%1 ticks").arg(m.overhead()), QString::number(m.polls), QString::number(m.interrupts),
                         QString("%1 %").arg(m.usefulPct(), 0, 'f', 1)};
        for (int k = 0; k < c.size(); ++k) cmpTable_->setItem(i, k, ui::roItem(c[k]));
        cats << ioModeName(compare_[i].mode);
        vals[0].push_back(m.useful);
        vals[1].push_back(m.overhead());
        vals[2].push_back(m.completion);
    }
    cmpTable_->resizeColumnsToContents();
    cmpChart_->setData("Same workload (logical ticks)", cats, {"CPU useful work", "CPU I/O overhead", "completion time"}, vals,
                       {iocol::cpu(), iocol::irq(), iocol::ok()});
    if (compare_.empty()) { cmpNote_->clear(); return; }
    const IoParams& p = compare_[0].params;
    cmpNote_->setText(QString(
        "<b>Assumptions</b> (identical for all three modes, from the loaded sample): %1 data units, the device produces one "
        "every %2 ticks into a %3-unit buffer; the CPU copies a unit in %4 ticks, an interrupt handler takes %5 tick(s), "
        "polling checks every %6 ticks; DMA setup %7 ticks, completion interrupt %8 tick(s), %9 DMA tick(s) per unit, "
        "cycle stealing %10.<br><b>Completion time</b> = tick at which all data is in RAM and handled. "
        "<b>CPU I/O overhead</b> = polling + copying + interrupt service + DMA setup / completion. "
        "<b>CPU utilization</b> = useful-work ticks / common observation window of %11 ticks (the slowest mode). "
        "Results are computed by the simulation and depend on the workload and these costs: DMA is not always the "
        "fastest (try the Bulk sample with 1 data unit).")
        .arg(p.units).arg(p.deviceInterval).arg(p.bufferCap).arg(p.copyCost).arg(p.isrCost).arg(p.pollInterval)
        .arg(p.dmaSetup).arg(p.dmaComplete).arg(p.dmaRate).arg(p.cycleStealing ? "on" : "off").arg(compare_[0].m.window));
}

void IoTab::compareModes() {
    if (compare_.empty()) rebuild();
    for (int i = 0; i < bottom_->count(); ++i)
        if (bottom_->tabText(i) == "Compare modes") bottom_->setCurrentIndex(i);
    if (!compare_.empty())
        emit logMessage(QString("I/O comparison (%1 units): completion %2 / %3 / %4 ticks, useful CPU %5 / %6 / %7 (Polling / Interrupt / DMA)")
                            .arg(compare_[0].params.units).arg(compare_[0].m.completion).arg(compare_[1].m.completion)
                            .arg(compare_[2].m.completion).arg(compare_[0].m.useful).arg(compare_[1].m.useful).arg(compare_[2].m.useful));
}

bool IoTab::loadSample(int index) {
    std::vector<IoPreset> v = ioSamples();
    if (index < 0 || index >= (int)v.size()) return false;
    sample_ = index;
    bool ok = setWorkload(v[index].params);
    if (ok) header_->setStatus(QString::fromStdString(v[index].name + ": " + v[index].description));
    return ok;
}

bool IoTab::setWorkload(const IoParams& p) {
    base_ = p;
    loading_ = true;
    units_->setRange(1, std::max(16, p.units));
    units_->setValue(p.units);
    loading_ = false;
    return rebuild();
}

void IoTab::setMode(IoMode m) {
    mode_ = m;
    for (int i = 0; i < 3; ++i)
        if (kModes[i] == m) modeGroup_->button(i)->setChecked(true);
    rebuild();
}

void IoTab::setUnits(int n) { units_->setValue(n); }
QString IoTab::statusText() const { return header_->status(); }
QString IoTab::explanationText() const { return explain_->text(); }
QString IoTab::inspectorText() const {
    return QStringList{cpuL_->text(), devL_->text(), doneL_->text(), leftL_->text(), busL_->text(), timeL_->text()}.join("\n");
}

QString IoTab::reportText() const {
    if (compare_.empty()) return "(invalid parameters)\n";
    const IoParams& p = compare_[0].params;
    QString out = QString("N=%1 R=%2 B=%3 W=%4 P=%5 C=%6 I=%7 S=%8 E=%9 D=%10 cycle stealing=%11\n")
                      .arg(p.units).arg(p.deviceInterval).arg(p.bufferCap).arg(p.cpuWork).arg(p.pollInterval).arg(p.copyCost)
                      .arg(p.isrCost).arg(p.dmaSetup).arg(p.dmaComplete).arg(p.dmaRate).arg(p.cycleStealing ? "on" : "off");
    for (const IoResult& r : compare_)
        out += QString("%1: latency %2, window %3, useful %4 (%5%), overhead %6, idle %7, stall %8, polls %9, interrupts %10\n")
                   .arg(ioModeName(r.mode), -17).arg(r.m.completion).arg(r.m.window).arg(r.m.useful).arg(r.m.usefulPct(), 0, 'f', 1)
                   .arg(r.m.overhead()).arg(r.m.idle).arg(r.m.stall).arg(r.m.polls).arg(r.m.interrupts);
    return out;
}

QString IoTab::csvSection() const {
    QString out = "## I/O management\nmode,latency,window,useful,overhead,poll,copy,isr,dma_setup_done,idle,stall,polls,interrupts,units\n";
    for (const IoResult& r : compare_)
        out += QString("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12,%13,%14\n").arg(ioModeName(r.mode)).arg(r.m.completion).arg(r.m.window)
                   .arg(r.m.useful).arg(r.m.overhead()).arg(r.m.poll).arg(r.m.copy).arg(r.m.isr).arg(r.m.setup + r.m.dmaComplete)
                   .arg(r.m.idle).arg(r.m.stall).arg(r.m.polls).arg(r.m.interrupts).arg(r.m.transferred);
    return out;
}
