// IpcTab.h - Inter-Process Communication: shared memory, message passing (direct / indirect) and
// pipes (unnamed / named), as an animation-focused page. The student chooses the mechanism, its
// subtype and a message and presses Run; the operation sequence is built automatically
// (core/ipcanim.h) and executed by the unchanged IPC engine (core/ipc.h). The controlled Live
// Linux demos (NativeRunner + ossim_helper) stay on their own bottom page.
#pragma once
#include <QWidget>
#include <memory>
#include <vector>
#include "ipcanim.h"

class QButtonGroup; class QLineEdit; class QTableWidget; class QPlainTextEdit; class QTabWidget; class QComboBox;
class QLabel; class QPushButton; class PlaybackBar; class ModuleHeader; class NativeRunner; class IpcCommView;
class BarChartWidget;

class IpcTab : public QWidget {
    Q_OBJECT
public:
    explicit IpcTab(QWidget* parent = nullptr);
    // The six built-in samples (0 Basic Shared Memory ... 5 Blocking and Resuming).
    static QStringList sampleNames();
    static QStringList sampleDescriptions();
    bool loadSample(int index);
    void setMechanism(IpcMode m);              // resets the simulation
    IpcMode mechanism() const { return mode_; }
    void setSubtype(bool alt);                 // message passing: direct; pipes: named (FIFO)
    bool setMessage(const QString& text);      // false (and a warning) if the message is invalid
    void setBlocking(bool on);                 // blocking-and-resuming variant
    bool rebuild();
    void compareMechanisms();
    void showLiveDemo();
    bool startDemo(const QString& demo);       // shm, msg, pipe, fifo
    void stopDemo();
    bool demoRunning() const;
    int demoExitCode() const;
    PlaybackBar* playback() const { return bar_; }
    IpcCommView* view() const { return view_; }
    const IpcSim* sim() const { return sim_.get(); }
    const IpcScenario& scenario() const { return sc_; }
    const std::vector<IpcFrame>& frames() const { return frames_; }
    const std::vector<IpcCompareRow>& comparison() const { return compare_; }
    QString statusText() const;
    QString explanationText() const;
    QString inspectorText() const;             // the eight inspector values, one per line
    QString reportText() const;
    QString csvSection() const;
signals:
    void logMessage(const QString& line);
private:
    void showStep(int pos, bool forward);
    void fillComparison();
    void updateSubtypeRow();

    ModuleHeader* header_;
    QButtonGroup *mechGroup_, *subGroup_;
    QWidget* subRow_;
    QLabel *subLabel_, *mechInfo_, *scenarioLabel_;
    QLineEdit* message_;
    QPushButton *compareBtn_, *liveBtn_;
    IpcCommView* view_;
    QLabel *mechL_, *aL_, *bL_, *sentL_, *recvL_, *bufL_, *opL_, *statusL_, *explain_;
    PlaybackBar* bar_;
    QTabWidget* bottom_;
    QPlainTextEdit* log_;
    QTableWidget* cmpTable_;
    BarChartWidget* cmpChart_;
    QLabel* cmpNote_;
    QComboBox* demo_;
    QTableWidget* demoTable_;
    QLabel* demoStatus_;
    QPushButton *demoStart_, *demoStop_;
    NativeRunner* native_;
    IpcMode mode_ = IpcMode::SharedMemory;
    bool altMsg_ = false, altPipe_ = false, blocking_ = false;
    std::string text_ = "HELLO";
    IpcScenario sc_;
    std::unique_ptr<IpcSim> sim_;
    std::vector<IpcFrame> frames_;
    std::vector<IpcCompareRow> compare_;
};
