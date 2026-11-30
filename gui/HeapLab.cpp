// HeapLab.cpp - Memory > Heap Allocation (see HeapLab.h). Display only: every block layout and
// every highlight comes from core/heapanim.h, which replays the allocator's own trace.
#include "HeapLab.h"
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>
#include "ModuleKit.h"
#include "Style.h"

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
QString idName(int id) { return q(heapBlockName(id)); }
double ease(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * (3 - 2 * t); }
int log2i(int x) { int k = 0; while ((1 << k) < x) ++k; return k; }

// Semantic colours (always shown together with a text tag).
namespace hc {
QColor candidate() { return QColor("#f9c74f"); }   // yellow: suitable / examined
QColor chosen()    { return QColor("#e8a33d"); }
QColor padding()   { return QColor("#f28e2b"); }   // orange: padding / internal fragmentation
QColor success()   { return QColor("#2e9e48"); }   // green: allocated / merged
QColor failure()   { return QColor("#d93025"); }   // red: refused
QColor neighbour() { return QColor("#1a73e8"); }
}
// Allocation colours: blues, purples and teals only, so they never look like the semantic
// colours (yellow candidate, orange padding, green success, red failure). One per id.
QColor allocColor(int id) {
    static const QColor pal[8] = {QColor("#7fa7d9"), QColor("#b39ddb"), QColor("#80cbc4"), QColor("#9fa8da"),
                                  QColor("#81c3f0"), QColor("#ce93d8"), QColor("#90a4ae"), QColor("#7986cb")};
    return pal[(std::max(id, 1) - 1) % 8];
}

QString markTag(HeapMark m) {
    switch (m) {
    case HeapMark::Scanning: return "checking";
    case HeapMark::Candidate: return "fits";
    case HeapMark::TooSmall: return "too small";
    case HeapMark::Chosen: return "chosen";
    case HeapMark::NewBlock: return "new";
    case HeapMark::Released: return "freed";
    case HeapMark::Neighbour: return "neighbour";
    case HeapMark::Merged: return "merged";
    case HeapMark::Failed: return "too small";
    case HeapMark::CopySource: return "old";
    case HeapMark::CopyTarget: return "new place";
    default: return QString();
    }
}
QColor markColor(HeapMark m) {
    switch (m) {
    case HeapMark::Scanning: case HeapMark::Candidate: return hc::candidate();
    case HeapMark::Chosen: return hc::chosen();
    case HeapMark::NewBlock: case HeapMark::Merged: case HeapMark::CopyTarget: return hc::success();
    case HeapMark::Failed: return hc::failure();
    case HeapMark::Neighbour: return hc::neighbour();
    case HeapMark::CopySource: return hc::padding();
    default: return QColor("#80868b");
    }
}
}

// ======================================================================= HeapMapView

HeapMapView::HeapMapView(QWidget* parent) : QWidget(parent) {
    anim_.setStartValue(0.0);
    anim_.setEndValue(1.0);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        double x = v.toDouble();
        int i = 0;
        while (i + 1 < (int)starts_.size() - 1 && x >= starts_[i + 1]) ++i;
        double len = std::max(1e-9, starts_[i + 1] - starts_[i]);
        u_ = std::clamp((x - starts_[i]) / len, 0.0, 1.0);
        if (i != phase_) { phase_ = i; emit phaseChanged(i); }
        update();
    });
    connect(&anim_, &QVariantAnimation::finished, this, [this] {
        int last = (int)phases_.size() - 1;
        u_ = 1;
        if (phase_ != last) { phase_ = last; emit phaseChanged(last); }
        update();
        emit animationFinished();
    });
    setMouseTracking(false);
}

void HeapMapView::showStep(const std::vector<HeapPhase>& phases, HeapFamily family, int capacity, int animMs) {
    anim_.stop();
    phases_ = phases;
    family_ = family;
    capacity_ = std::max(1, capacity);
    starts_.assign(1, 0.0);
    for (const HeapPhase& p : phases_) starts_.push_back(starts_.back() + std::max(0.05, p.weight));
    chooseRows();
    int last = (int)phases_.size() - 1;
    if (animMs > 0 && phases_.size() > 1) {
        phase_ = 0;
        u_ = 0;
        emit phaseChanged(0);
        anim_.setDuration(animMs);
        anim_.setStartValue(0.0);
        anim_.setEndValue(starts_.back());
        anim_.start();
    } else {
        phase_ = std::max(0, last);
        u_ = 1;
        emit phaseChanged(phase_);
        emit animationFinished();
    }
    update();
}

void HeapMapView::setFrozen(bool on) {
    if (on && anim_.state() == QAbstractAnimation::Running) anim_.pause();
    else if (!on && anim_.state() == QAbstractAnimation::Paused) anim_.resume();
}

void HeapMapView::finish() {
    if (anim_.state() != QAbstractAnimation::Stopped) anim_.setCurrentTime(anim_.duration());
    anim_.stop();
    int last = (int)phases_.size() - 1;
    u_ = 1;
    if (last >= 0 && phase_ != last) { phase_ = last; emit phaseChanged(last); emit animationFinished(); }
    update();
}

// Number of rows: the fewest (1, 2, 4 or 8) that make the smallest block of this step wide enough
// for its label, as long as the rows stay tall enough to read.
void HeapMapView::chooseRows() {
    int minBlock = capacity_;
    for (const HeapPhase& p : phases_) for (const HeapVisBlock& b : p.blocks) minBlock = std::min(minBlock, b.size);
    rows_ = 1;
    Geo g{};
    for (int r : {1, 2, 4, 8}) {
        rows_ = r;
        g = geo();
        if (g.rowH < 30 && r > 1) { rows_ = r / 2; break; }
        if (minBlock * g.width * r / capacity_ >= 44) break;
    }
}

void HeapMapView::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    chooseRows();
}

HeapMapView::Geo HeapMapView::geo() const {
    Geo g;
    g.left = 44;
    g.top = 34;
    g.width = std::max(40.0, width() - g.left - 8.0);
    int legendLines = width() < 720 ? 2 : 1;
    g.legendTop = height() - (legendLines * 16 + 6);
    double avail = g.legendTop - g.top - 4;
    double mapH = avail;
    if (family_ == HeapFamily::Buddy) {
        g.treeH = avail * 0.42;
        mapH = avail - g.treeH - 22;
        g.treeTop = g.top + mapH + 22;
    } else { g.treeH = 0; g.treeTop = 0; }
    g.gap = 12;
    g.rowH = std::clamp(mapH / rows_ - g.gap, 18.0, 74.0);
    g.bytesPerRow = std::max(1, capacity_ / rows_);
    return g;
}

// Rectangles of bytes [from, to), split at row borders.
QList<QRectF> HeapMapView::spans(const Geo& g, int from, int to) const {
    QList<QRectF> v;
    while (from < to) {
        int row = from / g.bytesPerRow;
        int end = std::min(to, (row + 1) * g.bytesPerRow);
        double x0 = g.left + g.width * (from - row * g.bytesPerRow) / g.bytesPerRow;
        double x1 = g.left + g.width * (end - row * g.bytesPerRow) / g.bytesPerRow;
        v << QRectF(x0, g.top + row * (g.rowH + g.gap), std::max(1.0, x1 - x0), g.rowH);
        from = end;
    }
    return v;
}

QRectF HeapMapView::blockRect(int offset) const {
    const HeapPhase* p = phase();
    if (!p) return QRectF();
    Geo g = geo();
    for (const HeapVisBlock& b : p->blocks)
        if (b.offset == offset) {
            QRectF r;
            for (const QRectF& s : spans(g, b.offset, b.offset + b.size)) r = r.isNull() ? s : r.united(s);
            return r;
        }
    return QRectF();
}

int HeapMapView::labelCount(int offset) const { auto it = labels_.find(offset); return it == labels_.end() ? 0 : it->second; }

void HeapMapView::mousePressEvent(QMouseEvent* e) {
    const HeapPhase* p = phase();
    if (!p) return;
    Geo g = geo();
    for (const HeapVisBlock& b : p->blocks)
        for (const QRectF& r : spans(g, b.offset, b.offset + b.size))
            if (r.contains(e->position())) { emit blockClicked(b.offset); return; }
    if (family_ == HeapFamily::Buddy && e->position().y() >= g.treeTop) {      // a leaf of the buddy tree
        double x = (e->position().x() - g.left) / g.width * capacity_;
        for (const HeapVisBlock& b : p->blocks)
            if (x >= b.offset && x < b.offset + b.size) { emit blockClicked(b.offset); return; }
    }
}

void HeapMapView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    const bool dark = palette().base().color().lightness() < 128;
    const QColor ink = palette().text().color();
    const QColor freeFill = dark ? QColor("#3c4043") : QColor("#e8eaed");
    const QColor freeInk = dark ? QColor("#e8eaed") : ui::darkInk();
    labels_.clear();
    const HeapPhase* ph = phase();
    if (!ph) { p.setPen(ink); p.drawText(rect(), Qt::AlignCenter, "No heap"); return; }
    Geo g = geo();
    QFont base = font();
    QFont small = base;
    small.setPointSizeF(std::max(6.5, base.pointSizeF() * 0.8));
    QFont bold = base;
    bold.setBold(true);
    const double e = ease(u_);

    // ---- title: phase badge (left) and request badge (right)
    p.setFont(bold);
    QString title = QString("%1").arg(q(ph->title));
    if (phases_.size() > 1) title += QString("  (%1/%2)").arg(phase_ + 1).arg(phases_.size());
    QColor tcol = ph->kind == HeapPhaseKind::Fail || (ph->kind == HeapPhaseKind::Done && ph->title == "Failed") ? hc::failure()
                : ph->kind == HeapPhaseKind::Allocate || ph->kind == HeapPhaseKind::Merge ? hc::success() : ink;
    p.setPen(tcol);
    p.drawText(QRectF(8, 6, width() * 0.6, 20), Qt::AlignLeft | Qt::AlignVCenter, title);
    if (ph->need > 0) {
        p.setFont(small);
        QString t = QString("request: %1 B block").arg(ph->need);
        double w = p.fontMetrics().horizontalAdvance(t) + 16;
        QRectF r(width() - w - 8, 6, w, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(ph->kind == HeapPhaseKind::Fail ? hc::failure() : hc::candidate());
        p.drawRoundedRect(r, 9, 9);
        p.setPen(ph->kind == HeapPhaseKind::Fail ? QColor(Qt::white) : ui::darkInk());
        p.drawText(r, Qt::AlignCenter, t);
    }

    // ---- row start offsets
    p.setFont(small);
    p.setPen(ink);
    for (int r = 0; r < rows_; ++r) {
        double y = g.top + r * (g.rowH + g.gap);
        p.drawText(QRectF(0, y, g.left - 4, g.rowH), Qt::AlignRight | Qt::AlignVCenter, QString("@%1").arg(r * g.bytesPerRow));
    }

    // ---- blocks
    for (const HeapVisBlock& b : ph->blocks) {
        QList<QRectF> segs = spans(g, b.offset, b.offset + b.size);
        QColor fill = b.free ? freeFill : allocColor(b.id);
        for (const QRectF& r : segs) p.fillRect(r, fill);
        // compact header region (dark), at least 3 px wide
        QColor hcol = b.free ? (dark ? QColor("#5f6368") : QColor("#9aa0a6")) : fill.darker(185);
        for (QRectF r : spans(g, b.offset, b.offset + b.header)) {
            if (r.width() < 3) r.setWidth(3);
            p.fillRect(r, hcol);
        }
        // padding / internal fragmentation (orange, hatched)
        int pad = b.free ? 0 : b.size - b.header - b.requested;
        if (pad > 0)
            for (const QRectF& r : spans(g, b.offset + b.header + b.requested, b.offset + b.size)) {
                p.fillRect(r, hc::padding().lighter(150));
                p.fillRect(r, QBrush(hc::padding().darker(120), Qt::BDiagPattern));
            }
        // marks (semantic overlay + border + tag)
        QColor mc = markColor(b.mark);
        double pulse = 0.65 + 0.35 * std::sin(u_ * 3.14159 * 2);
        for (const QRectF& r : segs) {
            QColor ov = mc;
            switch (b.mark) {
            case HeapMark::Scanning: ov.setAlphaF(0.30 + 0.25 * pulse); break;
            case HeapMark::Candidate: ov.setAlphaF(0.42); break;
            case HeapMark::Chosen: ov.setAlphaF(0.50); break;
            case HeapMark::NewBlock: case HeapMark::CopyTarget: ov.setAlphaF(0.35 * (1 - 0.6 * e)); break;
            case HeapMark::Merged: ov.setAlphaF(0.45 * (1 - 0.5 * e)); break;
            case HeapMark::Failed: ov.setAlphaF(0.18 + 0.2 * pulse); break;
            case HeapMark::Released: ov = QColor(128, 128, 128); ov.setAlphaF(0.25 * (1 - e)); break;
            default: ov.setAlphaF(0); break;
            }
            if (ov.alphaF() > 0) p.fillRect(r, ov);
            if (b.mark == HeapMark::TooSmall) p.fillRect(r, QBrush(QColor(120, 120, 120, 120), Qt::Dense6Pattern));
        }
        // outline: solid at real block boundaries, dashed where the block continues on another row
        for (int i = 0; i < segs.size(); ++i) {
            const QRectF& r = segs[i];
            bool startHere = i == 0, endHere = i == segs.size() - 1;
            QPen solid(dark ? QColor("#bdc1c6") : QColor("#3c4043"), 1.4);
            QPen dashed(solid.color(), 1.2, Qt::DashLine);
            p.setPen(solid);
            p.drawLine(r.topLeft(), r.topRight());
            p.drawLine(r.bottomLeft(), r.bottomRight());
            p.setPen(startHere ? solid : dashed);
            p.drawLine(r.topLeft(), r.bottomLeft());
            p.setPen(endHere ? solid : dashed);
            p.drawLine(r.topRight(), r.bottomRight());
            p.setFont(small);
            p.setPen(b.free ? freeInk : ui::darkInk());
            if (!endHere && r.width() > 16) p.drawText(QRectF(r.right() - 14, r.top(), 12, r.height()), Qt::AlignCenter, "»");
            if (!startHere && r.width() > 16) p.drawText(QRectF(r.left() + 2, r.top(), 12, r.height()), Qt::AlignCenter, "»");
            if (b.mark != HeapMark::None && b.mark != HeapMark::Released) {
                QPen mp(mc, b.mark == HeapMark::Scanning || b.mark == HeapMark::Chosen || b.mark == HeapMark::Failed ? 3.0 : 2.2,
                        b.mark == HeapMark::Neighbour || b.mark == HeapMark::CopySource || b.mark == HeapMark::CopyTarget ? Qt::DashLine : Qt::SolidLine);
                p.setPen(mp);
                p.setBrush(Qt::NoBrush);
                p.drawRect(r.adjusted(1.5, 1.5, -1.5, -1.5));
            }
        }
        // label once, on the widest piece of the block
        int wi = 0;
        for (int i = 1; i < segs.size(); ++i) if (segs[i].width() > segs[wi].width()) wi = i;
        QRectF lr = segs[wi].adjusted(4, 2, -4, -2);
        if (segs.size() > 1) lr.adjust(10, 0, -10, 0);
        QStringList lines;
        QFontMetrics fm(small);
        if (b.free) lines << "free" << QString("%1 B").arg(b.size) << QString("@%1").arg(b.offset);
        else {
            lines << idName(b.id) << QString("%1 B").arg(b.requested);
            QString both = QString("%1 B / %2 B").arg(b.requested).arg(b.size);   // requested / occupied
            if (b.requested + b.header != b.size && fm.horizontalAdvance(both) <= lr.width()) lines.last() = both;
            lines << QString("@%1").arg(b.offset);
        }
        int fit = std::max(0, (int)(lr.height() / fm.height()));
        if (fit > 0 && lr.width() >= QFontMetrics(bold).horizontalAdvance(lines[0]) + 2) {
            lines = lines.mid(0, fit);
            double y = lr.center().y() - lines.size() * fm.height() / 2.0;
            for (int k = 0; k < lines.size(); ++k) {
                p.setFont(k == 0 ? bold : small);
                p.setPen(b.free ? freeInk : ui::darkInk());
                QString t = QFontMetrics(p.font()).elidedText(lines[k], Qt::ElideRight, (int)lr.width());
                if (k > 0 && QFontMetrics(p.font()).horizontalAdvance(lines[k]) > lr.width()) break;   // no half labels
                p.drawText(QRectF(lr.left(), y + k * fm.height(), lr.width(), fm.height()), Qt::AlignCenter, t);
            }
            labels_[b.offset] += 1;
        }
        // tag pill above the piece that carries the label
        QString tag = markTag(b.mark);
        if (!tag.isEmpty()) {
            p.setFont(small);
            double tw = fm.horizontalAdvance(tag) + 10;
            QRectF tr(segs[wi].left() + 2, segs[wi].top() - 11, tw, 13);   // on the labelled piece
            if (tr.right() > g.left + g.width) tr.moveRight(g.left + g.width);
            p.setPen(Qt::NoPen);
            p.setBrush(mc);
            p.drawRoundedRect(tr, 6, 6);
            p.setPen(mc.lightness() > 150 ? ui::darkInk() : QColor(Qt::white));
            p.drawText(tr, Qt::AlignCenter, tag);
        }
        // the block the user selected
        if (b.offset == selected_)
            for (const QRectF& r : segs) {
                p.setPen(QPen(ink, 2.4, Qt::DotLine));
                p.setBrush(Qt::NoBrush);
                p.drawRect(r.adjusted(-2.5, -2.5, 2.5, 2.5));
            }
    }

    // ---- split: the new boundary is drawn top to bottom
    if (ph->splitAt >= 0 && ph->splitAt < capacity_) {
        QList<QRectF> s = spans(g, ph->splitAt, ph->splitAt + 1);
        if (!s.isEmpty()) {
            double x = s[0].left(), y0 = s[0].top() - 4, y1 = y0 + (s[0].height() + 8) * std::min(1.0, e * 1.4);
            p.setPen(QPen(hc::success(), 3.2));
            p.drawLine(QPointF(x, y0), QPointF(x, y1));
            p.setFont(bold);
            p.drawText(QRectF(x - 10, s[0].bottom() + 1, 20, 12), Qt::AlignCenter, "✂");
        }
    }
    // ---- calloc: zeros sweep across the payload
    if (ph->zeroFrom >= 0 && ph->zeroBytes > 0) {
        int swept = (int)(ph->zeroBytes * e);
        p.setFont(small);
        for (const QRectF& r : spans(g, ph->zeroFrom, ph->zeroFrom + swept)) {
            p.fillRect(r.adjusted(0, 3, 0, -3), QColor(255, 255, 255, 210));
            p.setPen(ui::darkInk());
            QString zeros;
            int n = std::max(1, (int)(r.width() / 12));
            for (int k = 0; k < n; ++k) zeros += "0 ";
            p.drawText(r, Qt::AlignCenter, zeros.trimmed());
        }
    }
    // ---- realloc move: the data travels from the old block to the new one
    if (ph->copyFrom >= 0 && ph->copyTo >= 0) {
        QList<QRectF> a = spans(g, ph->copyFrom, ph->copyFrom + 1), b = spans(g, ph->copyTo, ph->copyTo + 1);
        if (!a.isEmpty() && !b.isEmpty()) {
            QRectF ra = blockRect(ph->copyFrom), rb = blockRect(ph->copyTo);
            QPointF s(std::min(ra.center().x(), a[0].left() + 30), a[0].center().y());
            QPointF t(std::min(rb.center().x(), b[0].left() + 30), b[0].center().y());
            QPointF c((s.x() + t.x()) / 2, std::min(s.y(), t.y()) - g.rowH * 0.9 - 10);
            QPainterPath path(s);
            int n = 24;
            double k = ease(u_);
            QPointF last = s;
            for (int i = 1; i <= n * k; ++i) {
                double tt = double(i) / n;
                last = (1 - tt) * (1 - tt) * s + 2 * (1 - tt) * tt * c + tt * tt * t;
                path.lineTo(last);
            }
            p.setPen(QPen(hc::success(), 2.4, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            p.setBrush(hc::success());
            p.setPen(Qt::NoPen);
            p.drawEllipse(last, 5, 5);
            p.setFont(small);
            p.setPen(ink);
            p.drawText(QRectF(last.x() + 6, last.y() - 16, 120, 14), Qt::AlignLeft | Qt::AlignVCenter, QString("copy %1 B").arg(ph->copyBytes));
        }
    }

    // ---- buddy tree: one row per block size; split blocks dashed, existing blocks filled
    if (family_ == HeapFamily::Buddy && g.treeH > 20) {
        int maxO = log2i(capacity_), minO = maxO;
        for (const HeapVisBlock& b : ph->blocks) minO = std::min(minO, log2i(b.size));
        int levels = maxO - minO + 1;
        double lh = std::min(34.0, g.treeH / levels);
        p.setFont(small);
        p.setPen(ink);
        p.drawText(QRectF(g.left, g.treeTop - 18, g.width, 14), Qt::AlignLeft | Qt::AlignVCenter,
                   "Buddy tree: each split block has two equal buddies below it");
        std::set<std::pair<int, int>> split;    // (order, offset) of split ancestors
        for (const HeapVisBlock& b : ph->blocks)
            for (int o = log2i(b.size) + 1; o <= maxO; ++o) split.insert({o, b.offset & ~((1 << o) - 1)});
        auto boxOf = [&](int o, int off) {
            int lv = maxO - o;
            return QRectF(g.left + g.width * off / capacity_ + 1, g.treeTop + lv * lh + 2, std::max(2.0, g.width * (1 << o) / capacity_ - 2), lh * 0.64);
        };
        for (int lv = 0; lv < levels; ++lv) {
            p.setPen(ink);
            p.drawText(QRectF(0, g.treeTop + lv * lh, g.left - 4, lh * 0.7), Qt::AlignRight | Qt::AlignVCenter, QString("%1 B").arg(1 << (maxO - lv)));
        }
        for (const auto& sp : split) {
            QRectF r = boxOf(sp.first, sp.second);
            p.setPen(QPen(QColor("#80868b"), 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(r);
            int half = 1 << (sp.first - 1);
            p.setPen(QPen(QColor("#80868b"), 1));
            for (int c : {sp.second, sp.second + half}) {
                QRectF cr = boxOf(sp.first - 1, c);
                p.drawLine(QPointF(r.center().x(), r.bottom()), QPointF(cr.center().x(), cr.top()));
            }
        }
        for (const HeapVisBlock& b : ph->blocks) {
            QRectF r = boxOf(log2i(b.size), b.offset);
            p.setPen(QPen(b.mark != HeapMark::None ? markColor(b.mark) : QColor("#5f6368"), b.mark != HeapMark::None ? 2.4 : 1));
            p.setBrush(b.free ? freeFill : allocColor(b.id));
            p.drawRect(r);
            QString t = b.free ? "free" : idName(b.id);
            if (r.width() > p.fontMetrics().horizontalAdvance(t) + 4) {
                p.setPen(b.free ? freeInk : ui::darkInk());
                p.drawText(r, Qt::AlignCenter, t);
            }
        }
    }

    // ---- legend
    struct Item { QColor c; QString t; int pattern; };
    std::vector<Item> items = {{freeFill, "free", 0}, {allocColor(1), "allocated (payload)", 0}, {allocColor(1).darker(185), "header", 0},
                               {hc::padding().lighter(150), family_ == HeapFamily::Buddy ? "padding / internal fragmentation" : "padding", 1},
                               {hc::candidate(), "candidate", 0}, {hc::success(), "success / merged", 0}, {hc::failure(), "failure", 0}};
    p.setFont(small);
    double x = 8, y = g.legendTop + 3;
    QFontMetrics lfm(small);
    auto place = [&](double w) { if (x + w > width() - 6) { x = 8; y += 16; } };
    for (const Item& it : items) {
        double w = 16 + lfm.horizontalAdvance(it.t) + 12;
        place(w);
        QRectF sw(x, y + 2, 11, 11);
        p.fillRect(sw, it.c);
        if (it.pattern) p.fillRect(sw, QBrush(hc::padding().darker(120), Qt::BDiagPattern));
        p.setPen(QPen(QColor("#80868b"), 0.8));
        p.setBrush(Qt::NoBrush);
        p.drawRect(sw);
        p.setPen(ink);
        p.drawText(QRectF(x + 15, y, w, 15), Qt::AlignLeft | Qt::AlignVCenter, it.t);
        x += w;
    }
    if (rows_ > 1) {
        QString t = "» = block continues on the next row";
        place(lfm.horizontalAdvance(t) + 8);
        p.setPen(ink);
        p.drawText(QRectF(x, y, lfm.horizontalAdvance(t) + 8, 15), Qt::AlignLeft | Qt::AlignVCenter, t);
    }
}

// ======================================================================= HeapUsageBar

void HeapUsageBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor ink = palette().text().color();
    bool dark = palette().base().color().lightness() < 128;
    QRectF bar(0, 2, width() - 1, 14);
    if (s_.total <= 0) return;
    struct Part { int bytes; QColor c; QString name; };
    Part parts[4] = {{s_.payload, allocColor(1), "payload"}, {s_.headers, allocColor(1).darker(185), "headers"},
                     {s_.padding, hc::padding().lighter(150), buddy_ ? "internal frag." : "padding"},
                     {s_.freeBytes, dark ? QColor("#3c4043") : QColor("#e8eaed"), "free"}};
    double x = bar.left();
    for (const Part& pt : parts) {
        double w = bar.width() * pt.bytes / s_.total;
        p.fillRect(QRectF(x, bar.top(), w, bar.height()), pt.c);
        x += w;
    }
    p.setPen(QPen(QColor("#80868b"), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(bar);
    QFont f = font();
    f.setPointSizeF(std::max(6.5, f.pointSizeF() * 0.8));
    p.setFont(f);
    p.setPen(ink);
    p.drawText(QRectF(0, 18, width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
               QString("payload %1 | headers %2 | %3 %4 | free %5 B").arg(s_.payload).arg(s_.headers).arg(buddy_ ? "int. frag." : "padding").arg(s_.padding).arg(s_.freeBytes));
}

// ======================================================================= HeapLabPage

HeapLabPage::HeapLabPage(QWidget* parent) : QWidget(parent) {
    header_ = new ModuleHeader("Heap Allocation",
        "How a program's heap answers malloc, calloc, realloc and free: searching free blocks, splitting, coalescing and the buddy "
        "system. A simulated heap inside OS-Sim (application-level), not the OS-level memory allocation of the other pages.");
    family_ = new QComboBox;
    family_->addItem("Free List", (int)HeapFamily::FreeList);
    family_->addItem("Buddy System", (int)HeapFamily::Buddy);
    fit_ = new QComboBox;
    fit_->addItem("First Fit", (int)FitAlgo::First);
    fit_->addItem("Best Fit", (int)FitAlgo::Best);
    fit_->addItem("Worst Fit", (int)FitAlgo::Worst);
    fit_->setToolTip("Which suitable free block a request gets: the first one, the smallest one or the largest one");
    capacity_ = new QComboBox;
    for (int c : {256, 512, 1024, 2048, 4096}) capacity_->addItem(QString("%1 B").arg(c), c);
    capacity_->setCurrentIndex(2);
    familyInfo_ = new QLabel;
    familyInfo_->setWordWrap(true);
    auto* cfgTop = new QWidget;
    form_ = new QFormLayout(cfgTop);
    form_->setContentsMargins(0, 0, 0, 0);
    form_->addRow("Allocator:", family_);
    form_->addRow("Fit policy:", fit_);
    form_->addRow("Heap size:", capacity_);
    form_->addRow(familyInfo_);

    auto spin = [](int lo, int hi, int v, const QString& suffix) {
        auto* s = new QSpinBox;
        s->setRange(lo, hi);
        s->setValue(v);
        s->setSuffix(suffix);
        return s;
    };
    mallocSize_ = spin(1, 4096, 100, " B");
    mallocSize_->setToolTip("Number of bytes the program asks for");
    bMalloc_ = new QPushButton("Allocate (malloc)");
    callocCount_ = spin(1, 256, 4, "");
    callocCount_->setToolTip("calloc: number of elements");
    callocSize_ = spin(1, 1024, 16, " B");
    callocSize_->setToolTip("calloc: size of one element");
    bCalloc_ = new QPushButton("Zero-initialized allocate (calloc)");
    auto* callocHint = new QLabel("calloc(count, size) allocates count × size bytes and sets them to 0; malloc leaves whatever bytes were there.");
    callocHint->setWordWrap(true);
    selLabel_ = new QLabel;
    selLabel_->setWordWrap(true);
    target_ = new QComboBox;
    target_->setToolTip("The allocation that Resize and Free act on (or click a block in the heap map / a row in the Allocations table)");
    reallocSize_ = spin(1, 4096, 200, " B");
    reallocSize_->setToolTip("New size of the selected allocation");
    bResize_ = new QPushButton("Resize (realloc)");
    bFree_ = new QPushButton("Free");
    bClear_ = new QPushButton("Clear heap");
    bClear_->setToolTip("Remove every operation and start from an empty heap");
    auto* ops = new QGroupBox("Memory operations");
    auto* ol = new QFormLayout(ops);
    ol->addRow("Size:", mallocSize_);
    ol->addRow(bMalloc_);
    auto* cw = new QWidget;
    auto* cl = new QHBoxLayout(cw);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->addWidget(callocCount_, 1);
    cl->addWidget(new QLabel("×"));
    cl->addWidget(callocSize_, 1);
    ol->addRow("Elements:", cw);
    ol->addRow(bCalloc_);
    ol->addRow(callocHint);
    ol->addRow("Block:", target_);
    ol->addRow(selLabel_);
    ol->addRow("New size:", reallocSize_);
    ol->addRow(bResize_);
    ol->addRow(bFree_);
    ol->addRow(bClear_);
    auto* cfgW = new QWidget;
    auto* cv = new QVBoxLayout(cfgW);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->addWidget(cfgTop);
    cv->addWidget(ops);
    cv->addStretch();

    map_ = new HeapMapView;
    map_->setToolTip("Click a block to select it");

    blockInfo_ = new QLabel;
    blockInfo_->setWordWrap(true);
    blockInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    explain_ = new QLabel;
    explain_->setWordWrap(true);
    usage_ = new HeapUsageBar;
    stats_ = new QLabel;
    stats_->setWordWrap(true);
    auto* insW = new QWidget;
    auto* il = new QVBoxLayout(insW);
    il->setContentsMargins(0, 0, 0, 0);
    il->addWidget(new QLabel("<b>Current operation</b>"));
    il->addWidget(explain_);
    il->addWidget(new QLabel("<b>Selected block</b>"));
    il->addWidget(blockInfo_);
    il->addWidget(new QLabel("<b>Statistics</b>"));
    il->addWidget(usage_);
    il->addWidget(stats_);
    il->addStretch();

    bar_ = new PlaybackBar;
    bar_->setStopVisible(false);
    bar_->setStepWeight([this](int pos) { return pos >= 0 && pos < (int)weights_.size() ? weights_[pos] : 1.0; });
    warning_ = new QLabel;
    warning_->setWordWrap(true);
    history_ = new QTableWidget(0, 5);
    history_->setHorizontalHeaderLabels({"Step", "Operation", "Block", "Size", "Result"});
    history_->verticalHeader()->setVisible(false);
    history_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    history_->setSelectionBehavior(QAbstractItemView::SelectRows);
    history_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    history_->horizontalHeader()->setStretchLastSection(true);
    allocs_ = new QTableWidget(0, 6);
    allocs_->setHorizontalHeaderLabels({"Block", "Start", "Requested (B)", "Occupied", "Contents", ""});
    allocs_->horizontalHeaderItem(2)->setToolTip("Double-click and type a new size to resize this block (realloc)");
    allocs_->verticalHeader()->setVisible(false);
    allocs_->setSelectionBehavior(QAbstractItemView::SelectRows);
    allocs_->setSelectionMode(QAbstractItemView::SingleSelection);
    allocs_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    allocs_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    allocs_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    auto* allocHint = new QLabel("Click a row to select a block; double-click <i>Requested</i> and type a new size to resize it; "
                                 "<i>Free</i> releases that block.");
    allocHint->setWordWrap(true);
    auto* allocPage = new QWidget;
    auto* apl = new QVBoxLayout(allocPage);
    apl->setContentsMargins(0, 0, 0, 0);
    apl->addWidget(allocHint);
    apl->addWidget(allocs_, 1);
    auto* tabs = new QTabWidget;
    tabs->addTab(allocPage, "Allocations");
    tabs->addTab(history_, "Operation history");
    auto* bottom = new QWidget;
    auto* bl = new QVBoxLayout(bottom);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->addWidget(warning_);
    bl->addWidget(tabs, 1);

    assembleModule(this, header_, cfgW, map_, titledBox("Inspector", insW), bar_, bottom);

    for (QComboBox* c : {family_, fit_, capacity_})
        connect(c, &QComboBox::currentIndexChanged, this, [this] {
            if (loading_) return;
            syncFitRow();
            if (rebuild(bar_->position())) header_->setStatus("Configuration changed: the operations were replayed on an empty heap", ui::semReady());
        });
    connect(bMalloc_, &QPushButton::clicked, this, [this] { allocate(mallocSize_->value()); });
    connect(bCalloc_, &QPushButton::clicked, this, [this] { zeroAllocate(callocCount_->value(), callocSize_->value()); });
    connect(bResize_, &QPushButton::clicked, this, [this] { resizeSelected(reallocSize_->value()); });
    connect(bFree_, &QPushButton::clicked, this, [this] { freeSelected(); });
    connect(bClear_, &QPushButton::clicked, this, [this] { clearHeap(); });
    connect(map_, &HeapMapView::blockClicked, this, &HeapLabPage::selectBlock);
    connect(target_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (syncing_ || i < 0) return;
        int id = target_->itemData(i).toInt();
        if (id > 0) QTimer::singleShot(0, this, [this, id] { selectId(id); });   // the combo is refilled by selectId
    });
    connect(allocs_, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (auto* it = allocs_->item(row, 0)) {
            int id = it->data(Qt::UserRole).toInt();
            QTimer::singleShot(0, this, [this, id] { selectId(id); });              // the table is rebuilt by selectId
        }
    });
    connect(allocs_, &QTableWidget::cellChanged, this, [this](int row, int col) {
        if (syncing_ || col != 2) return;
        auto* idItem = allocs_->item(row, 0);
        auto* it = allocs_->item(row, 2);
        if (!idItem || !it) return;
        int id = idItem->data(Qt::UserRole).toInt(), old = it->data(Qt::UserRole).toInt();
        bool ok = false;
        int v = it->text().trimmed().remove("B").trimmed().toInt(&ok);
        if (!ok || v < 1 || v > 4096) {
            ui::warn(this, "Enter a new size between 1 and 4096 bytes.");
            QTimer::singleShot(0, this, [this] { refreshAllocations(); });
            return;
        }
        if (v == old) return;
        // the table is rebuilt by the operation: run it after this signal returns
        QTimer::singleShot(0, this, [this, id, v] { if (selectId(id)) resizeSelected(v); });
    });
    connect(map_, &HeapMapView::phaseChanged, this, &HeapLabPage::onPhase);
    connect(map_, &HeapMapView::animationFinished, this, [this] { refreshStats(bar_->position()); });
    connect(bar_, &PlaybackBar::positionChanged, this, &HeapLabPage::onStep);
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { rebuild(0); });
    connect(bar_, &PlaybackBar::playingChanged, this, [this](bool playing) {
        if (playing) map_->setFrozen(false);
        else if (bar_->position() < bar_->length()) map_->setFrozen(true);
    });
    loadSample(0);
}

bool HeapLabPage::readConfig(HeapConfig& c, QString& err) const {
    c.family = (HeapFamily)family_->currentData().toInt();
    c.fit = (FitAlgo)fit_->currentData().toInt();
    c.capacity = capacity_->currentData().toInt();
    c.alignment = 16;                            // fixed sensible default (headers and payloads 16-byte aligned)
    try { validateHeapConfig(c); } catch (const std::exception& e) { err = e.what(); return false; }
    return true;
}

void HeapLabPage::syncFitRow() {
    bool fl = family_->currentData().toInt() == (int)HeapFamily::FreeList;
    form_->setRowVisible(fit_, fl);
    familyInfo_->setText(fl ? "Free list: blocks of any size; a request takes a suitable free block (chosen by the fit policy) and splits off the rest. "
                              "Freed blocks merge with free neighbours."
                            : "Buddy system: blocks are powers of two. A larger block is split into two equal buddies; a freed block merges only "
                              "with its own buddy.");
}

void HeapLabPage::setFamily(HeapFamily f) { family_->setCurrentIndex(family_->findData((int)f)); }
void HeapLabPage::setFit(FitAlgo a) { fit_->setCurrentIndex(fit_->findData((int)a)); }
void HeapLabPage::setCapacity(int bytes) { int i = capacity_->findData(bytes); if (i >= 0) capacity_->setCurrentIndex(i); }

bool HeapLabPage::loadSample(int index) {
    std::vector<HeapSample> v = heapSamples();
    if (index < 0 || index >= (int)v.size()) return false;
    const HeapSample& smp = v[index];
    loading_ = true;
    family_->setCurrentIndex(family_->findData((int)smp.cfg.family));
    fit_->setCurrentIndex(fit_->findData((int)smp.cfg.fit));
    capacity_->setCurrentIndex(capacity_->findData(smp.cfg.capacity));
    loading_ = false;
    syncFitRow();
    sample_ = index;
    actions_ = smp.actions;
    selId_ = 0;
    selOffset_ = -1;
    if (!rebuild(0)) return false;
    header_->setStatus(QString("Sample '%1' loaded (%2 operations): press Run").arg(q(smp.name)).arg(smp.actions.size()), ui::semReady());
    emit logMessage(QString("Heap Allocation: sample '%1'").arg(q(smp.name)));
    return true;
}

bool HeapLabPage::rebuild(int keepPos) {
    HeapConfig c;
    QString err;
    if (!readConfig(c, err)) {
        header_->setStatus("Invalid configuration: " + err, ui::semError());
        ui::warn(this, "Heap configuration: " + err);
        return false;
    }
    try { session_ = runHeapActions(c, actions_); }
    catch (const std::exception& e) { ui::warn(this, QString("Heap: ") + e.what()); return false; }
    weights_.assign(session_.steps.size(), 1.0);
    for (int i = 1; i < (int)session_.steps.size(); ++i) {
        double w = 0;
        for (const HeapPhase& p : heapPhases(session_, i)) w += p.weight;
        weights_[i] = 0.5 * w + 0.4;
    }
    refreshHistory();
    int n = (int)session_.steps.size() - 1;
    bar_->setLength(n);
    bar_->setPosition(keepPos < 0 ? n : std::min(keepPos, n));
    return true;
}

bool HeapLabPage::apply(const HeapAction& a) {
    bar_->pause();
    map_->finish();
    bool hadSelection = current() && selId_ > 0 && current()->contents.count(selId_);
    int pos = bar_->position();
    int discarded = std::max(0, (int)actions_.size() - pos);
    actions_.resize(std::min((int)actions_.size(), pos));     // a new operation after Prev starts a new branch
    actions_.push_back(a);
    if (!rebuild(pos)) { actions_.pop_back(); return false; }
    const HeapSimStep& st = session_.steps.back();
    // the block created by this operation becomes the selection (it follows realloc moves)
    // a new allocation becomes the selection only when no allocation is selected (the user's choice is kept)
    if (st.result.ok && (a.kind == HeapOpKind::Malloc || a.kind == HeapOpKind::Calloc) && !hadSelection) selId_ = st.block;
    bar_->next();                                              // animate the new step
    QString msg = q(heapActionText(a)) + ": " + q(st.result.ok ? st.outcome : st.warning);
    if (discarded > 0) msg += QString(" (new branch: %1 later step(s) discarded)").arg(discarded);
    header_->setStatus(msg, st.result.ok ? ui::hitColor().darker(130) : ui::semError());
    emit logMessage("Heap Allocation: " + q(heapActionText(a)) + " -> " +
                    (st.result.ok ? (st.block > 0 ? idName(st.block) + " " : QString()) + q(st.outcome) : q(st.warning)));
    return st.result.ok;
}

bool HeapLabPage::allocate(int bytes) { return apply(heapMalloc(bytes)); }
bool HeapLabPage::zeroAllocate(int count, int elementSize) { return apply(heapCalloc(count, elementSize)); }

bool HeapLabPage::resizeSelected(int bytes) {
    const HeapSimStep* s = current();
    if (!s || selId_ <= 0 || !s->contents.count(selId_)) { header_->setStatus("Select an allocated block first", ui::semError()); return false; }
    return apply(heapRealloc(selId_, bytes));
}

bool HeapLabPage::freeSelected() {
    const HeapSimStep* s = current();
    if (!s || selId_ <= 0 || !s->contents.count(selId_)) { header_->setStatus("Select an allocated block first", ui::semError()); return false; }
    return apply(heapFree(selId_));
}

bool HeapLabPage::clearHeap() {
    bar_->pause();
    actions_.clear();
    selId_ = 0;
    selOffset_ = -1;
    if (!rebuild(0)) return false;
    header_->setStatus("Empty heap: enter a size and press Allocate", ui::semReady());
    return true;
}

const HeapSimStep* HeapLabPage::current() const {
    int p = bar_->position();
    return p >= 0 && p < (int)session_.steps.size() ? &session_.steps[p] : nullptr;
}

bool HeapLabPage::selectBlock(int blockOffset) {
    const HeapSimStep* s = current();
    if (!s) return false;
    for (const HeapBlock& b : s->blocks)
        if (b.offset == blockOffset) {
            selId_ = b.free ? 0 : b.handle;
            selOffset_ = b.offset;
            if (!b.free) reallocSize_->setValue(std::max(1, b.requested));
            map_->setSelected(b.offset);
            refreshInspector();
            refreshButtons();
            return true;
        }
    return false;
}

bool HeapLabPage::selectId(int id) {
    const HeapSimStep* s = current();
    if (!s) return false;
    for (const HeapBlock& b : s->blocks) if (!b.free && b.handle == id) return selectBlock(b.offset);
    return false;
}

void HeapLabPage::onStep(int pos, bool forward) {
    if (pos < 0 || pos >= (int)session_.steps.size()) return;
    std::vector<HeapPhase> phases;
    if (pos > 0) phases = heapPhases(session_, pos);
    else {
        HeapPhase p0;
        p0.blocks = heapVisBlocks(session_.steps[0].blocks);
        p0.title = "Empty heap";
        p0.text = "The whole heap is one free block of " + std::to_string(session_.cfg.capacity) + " B. " +
                  (actions_.empty() ? "Enter a size and press Allocate." : "Press Run to play the operations, or Next for one step.");
        phases.push_back(p0);
    }
    int ms = forward && pos > 0 ? (int)(bar_->stepMs(pos) * 0.88) : 0;
    refreshStats(ms > 0 ? pos - 1 : pos);
    for (int i = 0; i < history_->rowCount(); ++i)
        for (int k = 0; k < history_->columnCount(); ++k)
            if (auto* it = history_->item(i, k)) { QFont f = it->font(); f.setBold(i == pos); it->setFont(f); }
    if (pos < history_->rowCount()) history_->scrollToItem(history_->item(pos, 0));
    const HeapSimStep& s = session_.steps[pos];
    // warnings: the current step's own warning, or outstanding allocations at the end
    QString w = q(s.warning);
    if (w.isEmpty() && pos == (int)session_.steps.size() - 1 && pos > 0 && s.metrics.liveAllocations > 0) {
        QStringList ids;
        for (auto& kv : s.contents) ids << idName(kv.first);
        w = QString("%1 allocation(s) still in use (%2): potential leaks if the program ended now - they may still be needed.")
                .arg(s.metrics.liveAllocations).arg(ids.join(", "));
    }
    warning_->setText(w.isEmpty() ? QString() : "⚠ " + w);
    warning_->setStyleSheet(s.warning.empty() ? QString("color:%1").arg(ui::semWaiting().darker(115).name()) : QString("color:%1").arg(ui::semError().name()));
    warning_->setVisible(!w.isEmpty());
    if (pos > 0)
        header_->setStatus(QString("Step %1 of %2: %3 - %4").arg(pos).arg(session_.steps.size() - 1).arg(q(heapActionText(s.action)), q(s.result.ok ? s.outcome : s.warning)),
                           s.result.ok ? QColor() : ui::semError());
    map_->showStep(phases, session_.cfg.family, session_.cfg.capacity, ms);
    refreshButtons();
    refreshInspector();
}

void HeapLabPage::onPhase(int index) {
    const HeapPhase* p = map_->phase();
    if (!p) return;
    explain_->setText(QString("<b>%1</b>: %2").arg(q(p->title).toHtmlEscaped(), q(p->text).toHtmlEscaped()));
    // the selection follows its allocation (also to a new place after a realloc move)
    int off = -1;
    if (selId_ > 0) {
        for (const HeapVisBlock& b : p->blocks)
            if (!b.free && b.id == selId_ && (off < 0 || b.mark == HeapMark::CopyTarget || b.mark == HeapMark::NewBlock)) off = b.offset;
    } else off = selOffset_;
    map_->setSelected(off);
    if (index == map_->phaseCount() - 1) {
        refreshStats(bar_->position());
        refreshInspector();
        refreshButtons();
    }
}

void HeapLabPage::refreshButtons() {
    const HeapSimStep* s = current();
    bool live = s && selId_ > 0 && s->contents.count(selId_);
    bResize_->setEnabled(live);
    bFree_->setEnabled(live);
    const HeapBlock* b = nullptr;
    if (s) for (const HeapBlock& x : s->blocks) if ((live && !x.free && x.handle == selId_) || (!live && x.offset == selOffset_ && x.free)) b = &x;
    if (live && b) selLabel_->setText(QString("Selected: <b>%1</b> (%2 B at @%3)").arg(idName(selId_)).arg(b->requested).arg(b->offset));
    else if (b) selLabel_->setText(QString("Selected: free block @%1 (%2 B). Select an allocated block to resize or free it.").arg(b->offset).arg(b->size));
    else selLabel_->setText("Selected: none. Choose a block above, click one in the heap map or in the Allocations table.");
    refreshAllocations();
}

void HeapLabPage::refreshAllocations() {
    const HeapSimStep* s = current();
    syncing_ = true;
    target_->clear();
    allocs_->setRowCount(0);
    if (s) {
        for (const HeapBlock& b : s->blocks) {
            if (b.free) continue;
            target_->addItem(QString("%1 (%2 B @%3)").arg(idName(b.handle)).arg(b.requested).arg(b.offset), b.handle);
            int r = allocs_->rowCount();
            allocs_->insertRow(r);
            auto ro = [](const QString& t) { return ui::roItem(t); };
            auto* idIt = ro(idName(b.handle));
            idIt->setData(Qt::UserRole, b.handle);
            allocs_->setItem(r, 0, idIt);
            allocs_->setItem(r, 1, ro(QString("@%1").arg(b.offset)));
            auto* req = new QTableWidgetItem(QString::number(b.requested));
            req->setData(Qt::UserRole, b.requested);
            req->setToolTip("Double-click and type a new size to resize " + idName(b.handle) + " (realloc)");
            req->setTextAlignment(Qt::AlignCenter);
            allocs_->setItem(r, 2, req);
            allocs_->setItem(r, 3, ro(QString("%1 B").arg(b.size)));
            auto cit = s->contents.find(b.handle);
            auto* c = ro(cit != s->contents.end() ? q(cit->second) : QString());
            c->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            allocs_->setItem(r, 4, c);
            auto* fb = new QPushButton("Free");
            fb->setToolTip("free(" + idName(b.handle) + ")");
            int id = b.handle;
            connect(fb, &QPushButton::clicked, this, [this, id] {
                QTimer::singleShot(0, this, [this, id] { if (selectId(id)) freeSelected(); });
            });
            allocs_->setCellWidget(r, 5, fb);
            if (b.handle == selId_) allocs_->selectRow(r);
        }
    }
    if (target_->count() == 0) target_->addItem("(no allocations)", 0);
    int i = target_->findData(selId_);
    target_->setCurrentIndex(i >= 0 ? i : 0);
    target_->setEnabled(target_->itemData(0).toInt() > 0);
    if (i < 0) allocs_->clearSelection();
    syncing_ = false;
}

void HeapLabPage::refreshInspector() {
    const HeapSimStep* s = current();
    if (!s) return;
    const HeapBlock* b = nullptr;
    for (const HeapBlock& x : s->blocks) {
        if (selId_ > 0 && !x.free && x.handle == selId_) b = &x;
        if (selId_ <= 0 && x.offset == selOffset_) b = &x;
    }
    bool buddy = session_.cfg.family == HeapFamily::Buddy;
    if (!b) { blockInfo_->setText("Click a block in the heap map."); return; }
    QString t;
    if (b->free) {
        int usable = std::max(0, b->size - b->header);
        t = QString("Block: free block<br>Starting offset: @%1<br>Size: %2 B<br>State: <b>free</b><br>Can hold a request of up to %3 B (%4 B are needed for the header)")
                .arg(b->offset).arg(b->size).arg(usable).arg(b->header);
    } else {
        auto it = s->contents.find(b->handle);
        t = QString("Block: <b>%1</b><br>Starting offset: @%2 (payload @%3)<br>Requested size: %4 B<br>Occupied size: %5 B<br>State: <b>allocated</b><br>"
                    "Overhead: %6 B header<br>%7: %8 B")
                .arg(idName(b->handle)).arg(b->offset).arg(b->payloadOffset()).arg(b->requested).arg(b->size).arg(b->header)
                .arg(buddy ? "Internal fragmentation (rounding)" : "Padding / unused").arg(b->padding);
        if (it != s->contents.end()) t += "<br>Contents: " + q(it->second).toHtmlEscaped();
    }
    blockInfo_->setText(t);
}

void HeapLabPage::refreshStats(int step) {
    if (step < 0 || step >= (int)session_.steps.size()) return;
    HeapStats t = heapStats(session_.steps[step], session_.cfg.capacity);
    bool buddy = session_.cfg.family == HeapFamily::Buddy;
    usage_->setStats(t, buddy);
    QString ext = !t.extDefined ? "not defined (no free memory)"
                : t.freeBlocks <= 1 ? "none - all free memory is one block"
                : QString("%1% of the free memory lies outside the largest free block (%2 free blocks)").arg(qRound(t.extFrag * 100)).arg(t.freeBlocks);
    stats_->setText(QString("Total heap size: %1 B<br>Requested payload: %2 B<br>Occupied by allocated blocks: %3 B<br>Free memory: %4 B<br>"
                            "Active allocations: %5<br>Largest free block: %6 B (largest possible malloc now: %7 B)<br>External fragmentation: %8<br>"
                            "%9: %10 B (%11 B headers + %12 B %13)")
                        .arg(t.total).arg(t.payload).arg(t.occupied).arg(t.freeBytes).arg(t.active).arg(t.largestFree).arg(t.largestRequest).arg(ext)
                        .arg(buddy ? "Internal fragmentation and overhead" : "Allocator overhead").arg(t.overhead()).arg(t.headers).arg(t.padding)
                        .arg(buddy ? "rounding" : "padding"));
}

void HeapLabPage::refreshHistory() {
    history_->setRowCount((int)session_.steps.size());
    for (int i = 0; i < (int)session_.steps.size(); ++i) {
        const HeapSimStep& s = session_.steps[i];
        QString op = "(empty heap)", blk = "-", size = QString("%1 B free").arg(session_.cfg.capacity), res = q(s.outcome);
        if (s.hasAction) {
            const HeapAction& a = s.action;
            op = q(heapActionText(a));
            blk = s.block > 0 ? idName(s.block) : "-";
            int old = 0;
            for (const HeapBlock& b : session_.steps[i - 1].blocks) if (!b.free && b.handle == a.block) old = b.requested;
            switch (a.kind) {
            case HeapOpKind::Malloc: size = QString("%1 B").arg(a.size); break;
            case HeapOpKind::Calloc: size = QString("%1 × %2 = %3 B").arg(a.count).arg(a.size).arg(a.bytes()); break;
            case HeapOpKind::Realloc: size = old > 0 ? QString("%1 → %2 B").arg(old).arg(a.size) : QString("→ %1 B").arg(a.size); break;
            case HeapOpKind::Free: size = old > 0 ? QString("%1 B").arg(old) : QString("-"); break;
            }
            if (!s.result.ok) res = q(s.warning);
        }
        QStringList cells = {QString::number(i), op, blk, size, res};
        for (int k = 0; k < 5; ++k) {
            auto* it = ui::roItem(cells[k]);
            if (k == 1 || k == 4) it->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            if (k == 4 && s.hasAction) ui::shade(it, s.result.ok ? ui::lightGreen() : ui::lightRed());
            history_->setItem(i, k, it);
        }
    }
}

QString HeapLabPage::inspectorText() const { return blockInfo_->text(); }
QString HeapLabPage::explanationText() const { return explain_->text(); }
QString HeapLabPage::statsText() const { return stats_->text(); }
QString HeapLabPage::warningText() const { return warning_->text(); }

QString HeapLabPage::reportText() const {
    if (session_.steps.empty()) return "(not run)\n";
    const HeapSimStep& s = session_.steps.back();
    QString t = QString("Heap Allocation: %1%2, heap %3 B\n").arg(session_.cfg.family == HeapFamily::Buddy ? "Buddy System" : "Free List")
                    .arg(session_.cfg.family == HeapFamily::Buddy ? QString() : QString(" (%1)").arg(fitAlgoName(session_.cfg.fit))).arg(session_.cfg.capacity);
    for (size_t i = 1; i < session_.steps.size(); ++i) {
        const HeapSimStep& st = session_.steps[i];
        t += QString("  %1. %2 -> %3%4\n").arg(i).arg(q(heapActionText(st.action)), q(st.outcome), st.warning.empty() ? QString() : " (" + q(st.warning) + ")");
    }
    HeapStats h = heapStats(s, session_.cfg.capacity);
    t += QString("  final: payload %1 B, occupied %2 B (headers %3 B, padding %4 B), free %5 B in %6 block(s), largest free %7 B, active allocations %8\n")
             .arg(h.payload).arg(h.occupied).arg(h.headers).arg(h.padding).arg(h.freeBytes).arg(h.freeBlocks).arg(h.largestFree).arg(h.active);
    return t;
}
