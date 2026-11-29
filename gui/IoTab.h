// IoTab.h - I/O Management: polling, interrupt-driven I/O and DMA on the same workload.
// Simplified page: mode, number of data units, Load Sample, playback and Compare Modes.
// Every timing cost comes from the loaded sample (core/ioanim.h ioSamples()); the student never
// has to set register values or costs. The engine is core/iomodel.h (unchanged).
#pragma once
#include <QWidget>
#include <optional>
#include <vector>
#include "ioanim.h"

class QButtonGroup; class QSpinBox; class QTableWidget; class QPlainTextEdit; class QTabWidget; class QLabel;
class QPushButton; class QScrollArea; class PlaybackBar; class ModuleHeader; class IoSystemView; class IoTimeline;
class BarChartWidget;

class IoTab : public QWidget {
    Q_OBJECT
public:
    explicit IoTab(QWidget* parent = nullptr);
    // Loads sample i of ioSamples() (0 Basic, 1 Slow Device, 2 Bulk); resets the simulation.
    bool loadSample(int index);
    int sampleIndex() const { return sample_; }
    void setMode(IoMode m);                   // safely resets the simulation
    IoMode mode() const { return mode_; }
    void setUnits(int n);                     // 1..16, keeps the sample's other parameters
    // Any internal workload (self-test / hand-traced checks); not exposed in the page.
    bool setWorkload(const IoParams& p);
    bool rebuild();
    void compareModes();                      // shows the comparison of the three modes
    PlaybackBar* playback() const { return bar_; }
    IoSystemView* view() const { return view_; }
    const std::optional<IoResult>& result() const { return result_; }
    const std::vector<IoFrame>& frames() const { return frames_; }
    const std::vector<IoResult>& comparison() const { return compare_; }
    QString statusText() const;
    QString explanationText() const;
    QString inspectorText() const;            // the six inspector values, one per line (self-test)
    QString reportText() const;
    QString csvSection() const;
signals:
    void logMessage(const QString& line);
private:
    void showTick(int pos, bool forward);
    void fillComparison();

    ModuleHeader* header_;
    QButtonGroup* modeGroup_;
    QLabel* modeInfo_;
    QSpinBox* units_;
    QPushButton* compareBtn_;
    IoSystemView* view_;
    QLabel *cpuL_, *devL_, *doneL_, *leftL_, *busL_, *timeL_, *explain_;
    PlaybackBar* bar_;
    QTabWidget* bottom_;
    IoTimeline* timeline_;
    QScrollArea* timelineScroll_;
    QPlainTextEdit* log_;
    QWidget* cmpPage_;
    IoTimeline* cmpLanes_;
    QTableWidget* cmpTable_;
    BarChartWidget* cmpChart_;
    QLabel* cmpNote_;
    IoMode mode_ = IoMode::Polling;
    IoParams base_;                           // workload of the loaded sample
    int sample_ = 0;
    std::optional<IoResult> result_;
    std::vector<IoFrame> frames_;
    std::vector<IoResult> compare_;
    bool loading_ = false;
};
