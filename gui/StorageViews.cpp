// StorageViews.cpp - the animated block grid of File Allocation and File Recovery.
#include "StorageViews.h"
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include "Style.h"
#include "Theme.h"

// Semantic colours (always shown together with a text legend).
QColor cellColor(Cell c) {
    switch (c) {
        case Cell::Meta: return QColor("#6b7280");
        case Cell::Free: return ui::darkTheme() ? QColor("#3a3d42") : QColor("#ffffff");
        case Cell::Used: return QColor("#bab0ac");
        case Cell::Scan: return QColor("#edc948");
        case Cell::Candidate: return QColor("#f28e2b");
        case Cell::Allocated: return QColor("#59a14f");
        case Cell::Index: return QColor("#b07aa1");
        case Cell::Failed: return QColor("#e15759");
        case Cell::Original: return QColor("#4e79a7");
        case Cell::Deleted: return QColor("#f28e2b");
        case Cell::Overwritten: return QColor("#e15759");
        case Cell::Recovered: return QColor("#59a14f");
    }
    return Qt::gray;
}

QString cellName(Cell c) {
    switch (c) {
        case Cell::Meta: return "Metadata";
        case Cell::Free: return "Free";
        case Cell::Used: return "Other files";
        case Cell::Scan: return "Checked";
        case Cell::Candidate: return "Free run";
        case Cell::Allocated: return "New file";
        case Cell::Index: return "Index block";
        case Cell::Failed: return "Not usable";
        case Cell::Original: return "Original file";
        case Cell::Deleted: return "Deleted data (still there)";
        case Cell::Overwritten: return "Overwritten / lost";
        case Cell::Recovered: return "Recovered";
    }
    return "";
}

BlockAnimView::BlockAnimView(QWidget* parent) : QWidget(parent) {
    anim_.setStartValue(0.0);
    anim_.setEndValue(1.0);
    anim_.setEasingCurve(QEasingCurve::InOutQuad);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { t_ = v.toDouble(); update(); });
    setAccessibleName("Disk blocks");
}

void BlockAnimView::setLegend(const std::vector<Cell>& cells) { legend_ = cells; update(); }

void BlockAnimView::clear() { has_ = false; update(); }

void BlockAnimView::setStep(const FsAnimStep* s, bool animate, int animMs) {
    if (!s) { clear(); return; }
    std::vector<QColor> old;
    if (has_ && cur_.cells.size() == s->cells.size())
        for (size_t i = 0; i < cur_.cells.size(); ++i) {
            QColor a = from_.size() == cur_.cells.size() ? from_[i] : cellColor(cur_.cells[i]), b = cellColor(cur_.cells[i]);
            old.push_back(QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t_, a.greenF() + (b.greenF() - a.greenF()) * t_,
                                           a.blueF() + (b.blueF() - a.blueF()) * t_));
        }
    cur_ = *s;
    has_ = true;
    from_ = old;
    anim_.stop();
    if (animate && animMs > 0 && !from_.empty()) { t_ = 0; anim_.setDuration(animMs); anim_.start(); }
    else { t_ = 1; from_.clear(); }
    update();
}

// Cell rectangle: 8 blocks per row, square cells scaled to the widget (legend at the bottom).
QRectF BlockAnimView::cell(int b, int n) const {
    const int cols = 8;
    int rows = (n + cols - 1) / cols;
    double legendH = fontMetrics().height() * 2.6;
    double side = std::min((width() - 20.0) / cols, (height() - 16.0 - legendH) / std::max(1, rows));
    side = std::max(12.0, side);
    double x0 = (width() - side * cols) / 2;
    return QRectF(x0 + (b % cols) * side + 3, 8 + (b / cols) * side + 3, side - 6, side - 6);
}

void BlockAnimView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    QColor ink = palette().text().color();
    if (!has_) {
        p.setPen(ink);
        p.drawText(rect(), Qt::AlignCenter, "No simulation");
        return;
    }
    int n = (int)cur_.cells.size();
    QFont f = font();
    for (int b = 0; b < n; ++b) {
        QRectF r = cell(b, n);
        QColor target = cellColor(cur_.cells[b]);
        QColor c = target;
        if (t_ < 1 && b < (int)from_.size()) {
            const QColor& a = from_[b];
            c = QColor::fromRgbF(a.redF() + (target.redF() - a.redF()) * t_, a.greenF() + (target.greenF() - a.greenF()) * t_,
                                 a.blueF() + (target.blueF() - a.blueF()) * t_);
        }
        p.setPen(QPen(ink.lightness() > 128 ? QColor(255, 255, 255, 60) : QColor(0, 0, 0, 60), 1));
        p.setBrush(c);
        p.drawRoundedRect(r, 4, 4);
        // block number (small, top-left) and the label (centre)
        bool darkCell = c.lightness() < 140;
        QColor txt = darkCell ? QColor(Qt::white) : ui::darkInk();
        f.setPointSizeF(std::max(6.0, r.height() * 0.17));
        f.setBold(false);
        p.setFont(f);
        p.setPen(txt);
        p.drawText(r.adjusted(3, 1, -2, -2), Qt::AlignLeft | Qt::AlignTop, QString::number(b));
        if (b < (int)cur_.labels.size() && !cur_.labels[b].empty()) {
            f.setPointSizeF(std::max(7.0, r.height() * 0.26));
            f.setBold(true);
            p.setFont(f);
            p.drawText(r.adjusted(0, r.height() * 0.15, 0, 0), Qt::AlignCenter, QString::fromStdString(cur_.labels[b]));
        }
    }
    // pointer / index arrows (curved so that neighbouring blocks stay readable)
    QColor arrowC = ink;
    for (const auto& [a, b] : cur_.arrows) {
        if (a < 0 || b < 0 || a >= n || b >= n) continue;
        QPointF pa = cell(a, n).center(), pb = cell(b, n).center();
        QLineF l(pa, pb);
        QPointF mid = (pa + pb) / 2 + QPointF(-l.dy(), l.dx()) * 0.18;
        QPainterPath path(pa);
        path.quadTo(mid, pb);
        p.setPen(QPen(arrowC, 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        double ang = std::atan2(pb.y() - mid.y(), pb.x() - mid.x());
        QPointF tip = pb - QPointF(std::cos(ang), std::sin(ang)) * cell(b, n).width() * 0.32;
        QPolygonF head;
        head << tip << tip - QPointF(std::cos(ang - 0.45), std::sin(ang - 0.45)) * 10 << tip - QPointF(std::cos(ang + 0.45), std::sin(ang + 0.45)) * 10;
        p.setBrush(arrowC);
        p.drawPolygon(head);
    }
    // the block this step is about
    if (cur_.focus >= 0 && cur_.focus < n) {
        QRectF r = cell(cur_.focus, n).adjusted(-3, -3, 3, 3);
        p.setPen(QPen(palette().highlight().color(), 3));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 6, 6);
    }
    // legend (wraps)
    f.setPointSizeF(font().pointSizeF() * 0.9);
    f.setBold(false);
    p.setFont(f);
    QFontMetrics fm(f);
    double y = cell(n - 1, n).bottom() + 10, x = 8;
    for (Cell c : legend_) {
        QString t = cellName(c);
        double w = 18 + fm.horizontalAdvance(t) + 14;
        if (x + w > width() - 4) { x = 8; y += fm.height() + 4; }
        p.setPen(QPen(ink, 0.5));
        p.setBrush(cellColor(c));
        p.drawRoundedRect(QRectF(x, y + 2, 13, 13), 3, 3);
        p.setPen(ink);
        p.drawText(QPointF(x + 18, y + fm.ascent()), t);
        x += w;
    }
}
