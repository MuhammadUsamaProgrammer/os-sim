// StorageViews.h - QPainter views of Storage & Files (display only).
//   BlockAnimView: the disk as a grid of blocks for File Allocation and File Recovery. It shows one
//   animation step of core/fsanim.h (cell states, labels, pointer / index arrows, the block the step
//   is about). Colours change smoothly from the previous step (the animation only shows real model
//   steps); a legend explains every colour with text.
#pragma once
#include <QVariantAnimation>
#include <QWidget>
#include <utility>
#include <vector>
#include "fsanim.h"

QColor cellColor(Cell c);
QString cellName(Cell c);

class BlockAnimView : public QWidget {
    Q_OBJECT
public:
    explicit BlockAnimView(QWidget* parent = nullptr);
    void setLegend(const std::vector<Cell>& cells);       // which colours the legend explains
    void setStep(const FsAnimStep* s, bool animate, int animMs);
    void clear();
    QSize sizeHint() const override { return {520, 340}; }
    QSize minimumSizeHint() const override { return {200, 150}; }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QRectF cell(int b, int n) const;
    std::vector<Cell> legend_;
    FsAnimStep cur_;
    std::vector<QColor> from_;
    bool has_ = false;
    QVariantAnimation anim_;
    double t_ = 1;
};
