// IpcViews.h - animated IPC view (display only). Draws the engine snapshot (core/ipc.h) and moves
// the packets of the current step described by the animation script (core/ipcanim.h):
//   Process A (sender / writer) on the left, Process B (receiver / reader) on the right, and the
//   communication object in the centre: the shared memory segment as byte cells with attachment
//   links, the kernel message queue (mailbox or direct link) with FIFO slots, or the pipe with its
//   write end, byte buffer and read end. One logical step = one interpolated animation (0..1).
#pragma once
#include <QVariantAnimation>
#include <QWidget>
#include <vector>
#include "ipcanim.h"

namespace ipccol {
QColor sender();     // blue: sender and normal data movement
QColor shm();        // purple: shared memory
QColor pipe();       // teal: pipe communication
QColor waiting();    // orange: waiting / blocked
QColor ok();         // green: received data, completed
QColor inactive();   // gray
QColor error();      // red
}

class IpcCommView : public QWidget {
    Q_OBJECT
public:
    explicit IpcCommView(QWidget* parent = nullptr);
    void setTrace(const IpcScenario* sc, const IpcSim* sim, const std::vector<IpcFrame>* frames);
    void setPosition(int pos, int animMs);       // pos = engine snapshot index
    void setFrozen(bool frozen);
    bool animating() const { return anim_.state() == QAbstractAnimation::Running; }
    bool frozen() const { return anim_.state() == QAbstractAnimation::Paused; }
    double phase() const { return t_; }
    int movingPackets() const;                   // packets in flight right now (self-test)
    QSize sizeHint() const override { return QSize(760, 430); }
    QSize minimumSizeHint() const override { return QSize(360, 240); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    const IpcScenario* sc_ = nullptr;
    const IpcSim* sim_ = nullptr;
    const std::vector<IpcFrame>* frames_ = nullptr;
    int pos_ = 0;
    double t_ = 1.0;
    QVariantAnimation anim_;
};
