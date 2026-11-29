// IoViews.h - display of the I/O engine trace (core/iomodel.h) through its animation script
// (core/ioanim.h). No simulation logic here.
//   IoSystemView: CPU, Interrupt Controller, RAM, System Bus, I/O Device, Device Controller and
//                 DMA Controller. The packets of the current tick (data units D1..Dn, status
//                 checks and replies, IRQ pulses, DMA commands) move along their routes; RAM and
//                 the controller buffer fill and empty as the packets arrive; components that the
//                 mode does not use are muted. One logical tick = one interpolated animation
//                 (QVariantAnimation, 0..1), so the frame rate never changes a result.
//   IoTimeline:   compact lanes (CPU activity, data transfer) for one run, or the three modes
//                 aligned for the comparison.
#pragma once
#include <QVariantAnimation>
#include <QWidget>
#include <vector>
#include "ioanim.h"

// Semantic colours of the I/O page (always shown with a text label or letter as well).
namespace iocol {
QColor cpu();        // blue: normal CPU activity and data
QColor ok();         // green: successful transfer, READY
QColor irq();        // orange: interrupts and waiting
QColor memory();     // purple: RAM and memory writes
QColor dma();        // teal: DMA operations
QColor inactive();   // gray: idle / unused
QColor error();      // red
QColor poll();       // yellow: status checks
}
// Colour of a CPU activity in the timeline / CPU box.
QColor ioCpuColor(CpuAct a);

class IoSystemView : public QWidget {
    Q_OBJECT
public:
    explicit IoSystemView(QWidget* parent = nullptr);
    // Shows the result; frames = ioFrames(*r). nullptr = nothing to show.
    void setTrace(const IoResult* r, const std::vector<IoFrame>* frames);
    // Shows playback position pos (0 = initial state). animMs > 0 animates the tick's packets.
    void setPosition(int pos, int animMs);
    void setFrozen(bool frozen);             // pause / resume the motion inside a tick
    bool animating() const { return anim_.state() == QAbstractAnimation::Running; }
    bool frozen() const { return anim_.state() == QAbstractAnimation::Paused; }
    double phase() const { return t_; }      // 0..1 inside the current tick (1 = settled)
    int visiblePackets() const;              // packets drawn right now (self-test)
    QSize sizeHint() const override { return QSize(760, 460); }
    QSize minimumSizeHint() const override { return QSize(340, 240); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    const IoResult* r_ = nullptr;
    const std::vector<IoFrame>* frames_ = nullptr;
    int pos_ = 0;
    double t_ = 1.0;
    QVariantAnimation anim_;
};

class IoTimeline : public QWidget {
    Q_OBJECT
public:
    explicit IoTimeline(QWidget* parent = nullptr);
    // One result: CPU and data-transfer lanes up to `upto` ticks. Several: one CPU lane per mode.
    void setResults(const std::vector<const IoResult*>& rs, int upto);
    QSize sizeHint() const override;
protected:
    void paintEvent(QPaintEvent*) override;
private:
    std::vector<const IoResult*> rs_;
    int upto_ = 0;
};
