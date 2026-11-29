// SyscallLabTab.h - Processes > System Call Laboratory: an animation-focused process simulator
// with exactly six generic simulations (Parent & Child, Synchronization, Multiple Children,
// Termination, Zombie, Orphan). Each one is a short program run by the deterministic interpreter
// in core/syslab.* (virtual processes, simulated PIDs - nothing runs natively).
//
// Layout (assembleModule / PanelLayout):
//   left    six simulation buttons, a short explanation, the number of children (only for
//           Multiple Child Processes)
//   centre  the animated process tree (the main view)
//   right   the selected process: PID, PPID, state, current operation, exit status
//   bottom  event log, simulated terminal and the read-only C code of the simulation
//   playback bar: Run, Pause / Resume, Previous, Next, Reset, speed
#pragma once
#include <QWidget>
#include <functional>
#include <memory>
#include "syslab.h"

class QButtonGroup; class QLabel; class QSpinBox; class QTableWidget; class QPlainTextEdit; class QTabWidget;
class PlaybackBar; class ModuleHeader; class SyscallEditor; class ProcessTreeView;

class SyscallLabPage : public QWidget {
    Q_OBJECT
public:
    explicit SyscallLabPage(QWidget* parent = nullptr);

    // Prepares a simulation (position 0, never plays). Returns false only for an invalid mode.
    bool setMode(syslab::SimMode m);
    syslab::SimMode mode() const { return mode_; }
    void setChildren(int n);                              // Multiple Child Processes: 1..8 direct children
    int children() const;
    // The six buttons load through this hook (the central sample registry), so the File menu's
    // built-in samples and the buttons always agree; without a hook setMode() is called directly.
    void setModeLoader(std::function<bool(syslab::SimMode)> f) { loader_ = std::move(f); }

    PlaybackBar* playback() const { return bar_; }
    void runToEnd();                                      // jump to the last step (tests, export)
    void pause();
    const syslab::SysLab* lab() const { return lab_.get(); }
    const syslab::State& shown() const { return shown_; }
    int shownPosition() const { return shownPos_; }
    void selectProcess(int pid);
    int selectedPid() const { return selected_; }
    int modeButtonCount() const;
    QString inspectorText() const;                        // "field: value" lines of the right panel
    QString terminalText() const;
    QString logText() const;
    QString explanationText() const;
    ProcessTreeView* treeView() const { return tree_; }

    QString reportText() const;
    QString csvSection() const;

signals:
    void logMessage(const QString& line);

private:
    bool rebuild();
    void showPosition(int pos, bool forward);
    void updateInspector();
    void updateBottom(int pos, bool forward);

    ModuleHeader* header_;
    QButtonGroup* modes_;
    QLabel *explain_, *childrenLabel_, *stepText_;
    QSpinBox* children_;
    ProcessTreeView* tree_;
    QTableWidget* fields_;
    QPlainTextEdit *log_, *terminal_;
    SyscallEditor* code_;
    QTabWidget* bottom_;
    PlaybackBar* bar_;
    std::function<bool(syslab::SimMode)> loader_;
    syslab::SimMode mode_ = syslab::SimMode::ParentChild;
    std::unique_ptr<syslab::SysLab> lab_;
    syslab::State shown_;
    int shownPos_ = -1, selected_ = -1, outShown_ = 0, logShown_ = 0;
    bool loading_ = false;
};
