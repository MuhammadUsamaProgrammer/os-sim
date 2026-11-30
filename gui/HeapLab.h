// HeapLab.h - Memory > Heap Allocation: an animated heap memory simulator over the bounded
// educational allocator of core/heap.h (application-level heap, not the OS-level allocation pages).
//
//   HeapMapView   the main view: the heap as an address-ordered row of blocks with proportional
//                 widths (wrapped into rows for larger heaps, each block labelled once, continuations
//                 marked), compact header / padding regions, semantic highlights for every animation
//                 phase and, for the buddy allocator, a simplified buddy tree. It only draws the
//                 phases computed by core/heapanim.h (heapPhases), which replay the allocator's trace.
//   HeapUsageBar  one stacked bar: payload | headers | padding | free.
//   HeapLabPage   allocator / fit / heap size, Load Sample, graphical operations on readable ids
//                 (Allocate, Zero-initialized Allocate, Resize, Free on the selected block), playback
//                 over the session (Previous restores the exact snapshot), a simple inspector,
//                 essential statistics and the operation history with short warnings.
#pragma once
#include <QVariantAnimation>
#include <QWidget>
#include <vector>
#include "heapanim.h"

#include <QComboBox>
class QSpinBox; class QTableWidget; class QLabel; class QPushButton; class QFormLayout;
class PlaybackBar; class ModuleHeader;

class HeapMapView : public QWidget {
    Q_OBJECT
public:
    explicit HeapMapView(QWidget* parent = nullptr);
    // Shows the phases of one step. animMs > 0 animates them in order; 0 shows the last phase.
    void showStep(const std::vector<HeapPhase>& phases, HeapFamily family, int capacity, int animMs);
    void setSelected(int blockOffset) { selected_ = blockOffset; update(); }
    void setFrozen(bool frozen);                 // pause / resume the animation of the current step
    void finish();                               // jump to the last phase
    bool animating() const { return anim_.state() != QAbstractAnimation::Stopped; }
    int phaseIndex() const { return phase_; }
    int phaseCount() const { return (int)phases_.size(); }
    const HeapPhase* phase() const { return phase_ >= 0 && phase_ < (int)phases_.size() ? &phases_[phase_] : nullptr; }
    int rows() const { return rows_; }
    // Self-test / layout: where a block is drawn and how often its label was drawn last paint.
    QRectF blockRect(int offset) const;
    int labelCount(int offset) const;
    QSize sizeHint() const override { return QSize(640, 380); }
    QSize minimumSizeHint() const override { return QSize(240, 170); }
signals:
    void blockClicked(int blockOffset);
    void phaseChanged(int index);
    void animationFinished();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
private:
    struct Geo { double left, top, width, rowH, gap; int bytesPerRow; double treeTop, treeH, legendTop; };
    Geo geo() const;
    QList<QRectF> spans(const Geo& g, int from, int to) const;
    void chooseRows();
    std::vector<HeapPhase> phases_;
    std::vector<double> starts_;                 // cumulative phase weights
    HeapFamily family_ = HeapFamily::FreeList;
    int capacity_ = 1024, selected_ = -1, phase_ = 0, rows_ = 1;
    double u_ = 1;                               // progress inside the current phase (0..1)
    QVariantAnimation anim_;
    mutable std::map<int, int> labels_;
};

class HeapUsageBar : public QWidget {
    Q_OBJECT
public:
    explicit HeapUsageBar(QWidget* parent = nullptr) : QWidget(parent) {}
    void setStats(const HeapStats& s, bool buddy) { s_ = s; buddy_ = buddy; update(); }
    QSize sizeHint() const override { return QSize(220, 40); }
    QSize minimumSizeHint() const override { return QSize(120, 40); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    HeapStats s_;
    bool buddy_ = false;
};

class HeapLabPage : public QWidget {
    Q_OBJECT
public:
    explicit HeapLabPage(QWidget* parent = nullptr);
    // Samples (heapSamples()): fill the configuration and the operations; the heap starts empty
    // (step 0) so Run plays the sample.
    bool loadSample(int index);
    int sampleIndex() const { return sample_; }
    // Configuration: the operations are replayed from an empty heap (the step is kept).
    void setFamily(HeapFamily f);
    void setFit(FitAlgo a);
    void setCapacity(int bytes);                 // 256, 512, 1024, 2048 or 4096
    // Graphical operations (append after the current step; later steps are discarded).
    bool allocate(int bytes);
    bool zeroAllocate(int count, int elementSize);
    bool resizeSelected(int bytes);
    bool freeSelected();
    bool clearHeap();                            // removes every operation (empty heap)
    bool selectBlock(int blockOffset);           // a block of the current step
    bool selectId(int id);                       // allocation A<id>
    int selectedId() const { return selId_; }
    const HeapSimSession& session() const { return session_; }
    const HeapSimStep* current() const;
    PlaybackBar* playback() const { return bar_; }
    HeapMapView* view() const { return map_; }
    QPushButton* resizeButton() const { return bResize_; }
    QPushButton* freeButton() const { return bFree_; }
    QWidget* fitRowWidget() const { return fit_; }
    QComboBox* targetCombo() const { return target_; }      // Block: which allocation Resize / Free act on
    QTableWidget* allocTable() const { return allocs_; }    // live allocations (Requested editable = realloc)
    QString inspectorText() const;
    QString explanationText() const;
    QString statsText() const;
    QString warningText() const;
    QString reportText() const;
signals:
    void logMessage(const QString& line);
private:
    bool apply(const HeapAction& a);
    bool rebuild(int keepPos);                   // keepPos < 0: last step
    void onStep(int pos, bool forward);
    void onPhase(int index);
    void refreshInspector();
    void refreshStats(int step);
    void refreshButtons();
    void refreshHistory();
    void refreshAllocations();                   // Block combo + Allocations table for the current step
    bool readConfig(HeapConfig& c, QString& err) const;
    void syncFitRow();

    ModuleHeader* header_;
    QFormLayout* form_;
    QComboBox *family_, *fit_, *capacity_;
    QLabel* familyInfo_;
    QSpinBox *mallocSize_, *callocCount_, *callocSize_, *reallocSize_;
    QPushButton *bMalloc_, *bCalloc_, *bResize_, *bFree_, *bClear_;
    QLabel *selLabel_;
    QComboBox* target_;
    QTableWidget* allocs_;
    HeapMapView* map_;
    QLabel *blockInfo_, *explain_, *stats_;
    HeapUsageBar* usage_;
    PlaybackBar* bar_;
    QLabel* warning_;
    QTableWidget* history_;
    HeapSimSession session_;
    std::vector<HeapAction> actions_;
    std::vector<double> weights_;                // playback weight of each step
    int sample_ = 0, selId_ = 0, selOffset_ = -1;
    bool loading_ = false, syncing_ = false;
};
