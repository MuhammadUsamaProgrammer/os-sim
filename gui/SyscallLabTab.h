// SyscallLabTab.h - Processes > System Call Laboratory: the Lab Journal 06 process-management
// exercises (fork, getpid, getppid, wait, sleep, exit, orphan, zombie, exec) as interactive,
// animated simulations driven by the deterministic interpreter in core/syslab.*.
//
// Layout (assembleModule / PanelLayout): configuration (Load Sample, scenario, code editor,
// execution policy, fork failure, limits, manual execution) | animated process tree |
// inspector of the selected process; playback bar; bottom pages: terminal, system call log,
// timeline, process table, statistics, shell inspection, Live Linux demo (predefined helper
// programs only - never the editor's code).
#pragma once
#include <QWidget>
#include <functional>
#include <memory>
#include "syslab.h"

class QComboBox; class QSpinBox; class QLabel; class QLineEdit; class QPushButton; class QTableWidget;
class QPlainTextEdit; class QTabWidget; class QTimer; class QCheckBox; class QListWidget; class QScrollArea;
class QTreeWidget; class QGroupBox;
class PlaybackBar; class ModuleHeader; class SyscallEditor; class ProcessTreeView; class SyscallTimeline; class NativeRunner;

class SyscallLabPage : public QWidget {
    Q_OBJECT
public:
    explicit SyscallLabPage(QWidget* parent = nullptr);
    ~SyscallLabPage() override;

    // ---- inputs (public for the sample catalogue, the menu and the self-test)
    bool loadSample(const QString& id);                  // fills the inputs and rebuilds (never plays)
    // The scenario combo loads through this hook (the central sample registry), so the Load Sample
    // button and the File menu always agree; without a hook it calls loadSample() directly.
    void setSampleLoader(std::function<bool(const QString&)> f) { loader_ = std::move(f); }
    QString currentSample() const { return sampleId_; }
    void setSource(const QString& source, const QString& programName);
    QString source() const;
    void setPolicy(syslab::Policy p);
    syslab::Policy policy() const;
    void setSeed(unsigned seed);
    void setQuantum(int q);
    void setForkFailure(syslab::ForkFail f, int nth = 1);
    void setReaperPid(int pid);
    void setShellScript(const QStringList& cmds);
    void setLimits(int maxProcs, int maxSteps, int maxLoop, int maxOutputKb);
    bool rebuild();                                      // compile + new trace from the inputs
    QString compileError() const { return compileError_; }

    // ---- execution
    PlaybackBar* playback() const { return bar_; }
    void runToEnd();
    void pause();
    // Executes one instruction of pid (manual choice). In an automatic policy the rest of the run is
    // recomputed from there; after Previous it starts a new branch. Returns "" or the reason.
    QString execute(int pid);
    const syslab::SysLab* lab() const { return lab_.get(); }
    const syslab::State& shown() const { return shown_; }
    int shownPosition() const { return shownPos_; }
    void selectProcess(int pid);
    int selectedPid() const { return selected_; }
    QString inspectorText() const;                      // field: value lines of the inspector
    QString terminalText() const;                       // terminal text at the shown position
    QString statusText() const;
    QString runShell(const QString& cmd);               // read-only shell inspection of the shown state
    QString statistic(const QString& name) const;       // value of one statistics row
    ProcessTreeView* treeView() const { return tree_; }
    SyscallEditor* editor() const { return editor_; }

    // ---- Live Linux demo (predefined helper programs)
    bool startLiveDemo(const QString& key);
    bool liveRunning() const;
    int liveExitCode() const;

    QString reportText() const;
    QString csvSection() const;

signals:
    void logMessage(const QString& line);

private:
    void buildUi();
    syslab::Config configFromInputs() const;
    void showPosition(int pos, bool forward);
    void updateEditorMarkers();
    void updateInspector();
    void updateTerminal(int pos, bool forward);
    void updateEvents(int pos, bool forward);
    void updateProcessTable();
    void updateStats();
    void updateManual();
    void afterTraceChange(int pos, bool animateLast);
    void scheduleRebuild();

    ModuleHeader* header_;
    QComboBox *scenario_, *policy_, *forkFail_, *reaper_, *runnable_, *liveDemo_;
    QSpinBox *quantum_, *seed_, *failNth_, *firstPid_, *maxProcs_, *maxSteps_, *maxLoop_, *maxOut_;
    QLineEdit *progName_, *script_, *shellIn_;
    QLabel *error_, *stepText_, *expected_, *liveStatus_, *manualHint_;
    QPushButton *execBtn_, *endBtn_, *applyBtn_, *liveStart_, *liveStop_;
    QCheckBox *showReaped_, *showSystem_, *byCreator_;
    std::function<bool(const QString&)> loader_;
    SyscallEditor* editor_;
    ProcessTreeView* tree_;
    SyscallTimeline* timeline_;
    QScrollArea* timelineScroll_;
    QTableWidget *fields_, *vars_, *events_, *ptable_, *stats_, *liveTable_;
    QListWidget* history_;
    QPlainTextEdit *imageView_, *terminal_, *shellOut_;
    QGroupBox* imageBox_;
    QTabWidget* bottom_;
    PlaybackBar* bar_;
    QTimer* debounce_;
    NativeRunner* native_;
    std::unique_ptr<syslab::SysLab> lab_;
    syslab::State shown_;
    int shownPos_ = -1;
    int selected_ = -1;
    int eventsShown_ = 0, outShown_ = 0;
    bool loading_ = false;
    bool animateNext_ = false;
    QString sampleId_, compileError_;
};
