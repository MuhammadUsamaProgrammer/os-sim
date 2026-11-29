// IoViews.cpp - animated I/O system diagram and the compact lane timeline (display only).
#include "IoViews.h"
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include "Style.h"

namespace iocol {
QColor cpu()      { return QColor("#3b6fb6"); }
QColor ok()       { return QColor("#3d9142"); }
QColor irq()      { return QColor("#f28e2b"); }
QColor memory()   { return QColor("#8e5ea2"); }
QColor dma()      { return QColor("#17806d"); }
QColor inactive() { return QColor("#9aa0a6"); }
QColor error()    { return QColor("#d64545"); }
QColor poll()     { return QColor("#e3b505"); }
}

QColor ioCpuColor(CpuAct a) {
    switch (a) {
        case CpuAct::Useful: return iocol::cpu();
        case CpuAct::Poll: return iocol::poll();
        case CpuAct::Copy: return iocol::memory();
        case CpuAct::ISR: case CpuAct::DMAComplete: return iocol::irq();
        case CpuAct::DMASetup: return iocol::dma();
        case CpuAct::Idle: return iocol::inactive();
        case CpuAct::BusStall: return QColor("#f7c08a");     // light orange: waiting for the bus
    }
    return iocol::inactive();
}

// One letter per CPU activity (the timeline never relies on colour alone).
static QString cpuLetter(CpuAct a) {
    switch (a) {
        case CpuAct::Useful: return "U";
        case CpuAct::Poll: return "P";
        case CpuAct::Copy: return "C";
        case CpuAct::ISR: case CpuAct::DMAComplete: return "I";
        case CpuAct::DMASetup: return "S";
        case CpuAct::Idle: return "-";
        case CpuAct::BusStall: return "W";
    }
    return "";
}

static QColor ink(const QWidget* w) { return w->palette().text().color(); }
static QColor faint(const QWidget* w, int a) { QColor c = ink(w); c.setAlpha(a); return c; }
static QColor alpha(QColor c, int a) { c.setAlpha(a); return c; }
// Coloured text stays readable on a dark background.
static QColor readable(const QWidget* w, QColor c) { return w->palette().base().color().lightness() < 128 ? c.lighter(160) : c; }
static double ease(double s) { return s < 0.5 ? 2 * s * s : 1 - std::pow(-2 * s + 2, 2) / 2; }   // in-out quad

// ================================================================ geometry of the diagram

namespace {
struct Geo {
    QRectF box[6];          // indexed by IoNode
    double busY = 0, busL = 0, busR = 0, irqX = 0;
    QRectF& at(IoNode n) { return box[(int)n]; }
    const QRectF& at(IoNode n) const { return box[(int)n]; }
    // Where a node meets the bus (or its link); packets park here.
    QPointF port(IoNode n) const {
        const QRectF& r = at(n);
        switch (n) {
            case IoNode::CPU: case IoNode::RAM: return {r.center().x(), r.bottom()};
            case IoNode::Controller: case IoNode::DMA: return {r.center().x(), r.top()};
            case IoNode::Device: return {r.right(), r.center().y()};
            case IoNode::IntCtrl: return {r.left(), r.center().y()};
        }
        return r.center();
    }
    // Route of one hop: direct link, interrupt line or system bus.
    std::vector<QPointF> hop(IoNode a, IoNode b) const {
        const QRectF &ra = at(a), &rb = at(b);
        if (a == IoNode::Device && b == IoNode::Controller)
            return {{ra.right(), ra.center().y()}, {rb.left(), ra.center().y()}};
        if (a == IoNode::Controller && b == IoNode::IntCtrl) return {{irqX, ra.top()}, {irqX, rb.bottom()}};
        if (a == IoNode::DMA && b == IoNode::IntCtrl)
            return {{ra.left() + ra.width() * 0.12, ra.top()}, {rb.right() - rb.width() * 0.12, rb.bottom()}};
        if (a == IoNode::IntCtrl && b == IoNode::CPU) return {{ra.left(), ra.center().y()}, {rb.right(), ra.center().y()}};
        QPointF pa = port(a), pb = port(b);
        return {pa, {pa.x(), busY}, {pb.x(), busY}, pb};
    }
    QPainterPath route(const std::vector<IoNode>& path) const {
        QPainterPath pp;
        if (path.empty()) return pp;
        if (path.size() == 1) { pp.moveTo(port(path[0])); return pp; }
        for (size_t i = 0; i + 1 < path.size(); ++i) {
            std::vector<QPointF> pts = hop(path[i], path[i + 1]);
            if (i == 0) pp.moveTo(pts[0]);
            for (size_t j = i == 0 ? 1 : 0; j < pts.size(); ++j) pp.lineTo(pts[j]);
        }
        return pp;
    }
};

Geo layoutFor(double W, double H) {
    Geo g;
    g.at(IoNode::CPU) = QRectF(W * 0.02, H * 0.04, W * 0.25, H * 0.29);
    g.at(IoNode::IntCtrl) = QRectF(W * 0.33, H * 0.04, W * 0.27, H * 0.20);
    g.at(IoNode::RAM) = QRectF(W * 0.66, H * 0.04, W * 0.32, H * 0.31);
    g.at(IoNode::Device) = QRectF(W * 0.02, H * 0.60, W * 0.15, H * 0.29);
    g.at(IoNode::Controller) = QRectF(W * 0.22, H * 0.60, W * 0.30, H * 0.29);
    g.at(IoNode::DMA) = QRectF(W * 0.64, H * 0.60, W * 0.27, H * 0.29);
    g.busY = H * 0.47;
    g.busL = W * 0.02;
    g.busR = W * 0.98;
    g.irqX = W * 0.46;
    return g;
}

// A packet that is drawn right now, with its position along the route (0..1).
struct Shown { const IoPacket* p; double frac, s; };
}

// ================================================================ IoSystemView

IoSystemView::IoSystemView(QWidget* parent) : QWidget(parent) {
    anim_.setStartValue(0.0);
    anim_.setEndValue(1.0);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { t_ = v.toDouble(); update(); });
    connect(&anim_, &QVariantAnimation::finished, this, [this] { t_ = 1.0; update(); });
    setAccessibleName("I/O system: CPU, interrupt controller, RAM, system bus, device, device controller and DMA controller");
    setMinimumSize(minimumSizeHint());
}

void IoSystemView::setTrace(const IoResult* r, const std::vector<IoFrame>* frames) {
    anim_.stop();
    r_ = r;
    frames_ = frames;
    pos_ = 0;
    t_ = 1;
    update();
}

void IoSystemView::setPosition(int pos, int animMs) {
    anim_.stop();
    pos_ = pos;
    t_ = 1;
    if (animMs > 0 && pos > 0 && frames_ && pos <= (int)frames_->size()) {
        t_ = 0;
        anim_.setDuration(animMs);
        anim_.start();
    }
    update();
}

void IoSystemView::setFrozen(bool on) {
    if (on && anim_.state() == QAbstractAnimation::Running) anim_.pause();
    else if (!on && anim_.state() == QAbstractAnimation::Paused) anim_.resume();
}

// The packets of the current tick that are visible at phase t: started, and not yet absorbed by
// their destination (data held by the CPU or part-way along a multi-tick route stays visible).
static std::vector<Shown> shownPackets(const IoFrame* f, double t) {
    std::vector<Shown> v;
    if (!f) return v;
    for (const IoPacket& p : f->packets) {
        if (t < p.t0) continue;
        double s = std::clamp((t - p.t0) / std::max(1e-6, p.t1 - p.t0), 0.0, 1.0);
        if (s >= 1.0 && !p.holds()) continue;
        v.push_back({&p, p.p0 + (p.p1 - p.p0) * ease(s), s});
    }
    return v;
}

int IoSystemView::visiblePackets() const {
    const IoFrame* f = frames_ && pos_ > 0 && pos_ <= (int)frames_->size() ? &(*frames_)[pos_ - 1] : nullptr;
    return (int)shownPackets(f, t_).size();
}

void IoSystemView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    if (!r_ || !frames_) { p.setPen(ink(this)); p.drawText(rect(), Qt::AlignCenter, "No simulation loaded"); return; }
    const double W = width(), H = height();
    const Geo g = layoutFor(W, H);
    const IoMode mode = r_->mode;
    const int N = r_->params.units;
    const IoFrame* f = pos_ > 0 && pos_ <= (int)frames_->size() ? &(*frames_)[pos_ - 1] : nullptr;
    const IoFrame init = ioInitialFrame(*r_);
    const IoFrame& cur = f ? *f : init;
    const std::vector<Shown> shown = shownPackets(f, t_);
    QFont base = font(), small = font(), bold = font(), big = font();
    small.setPointSizeF(base.pointSizeF() * 0.85);
    bold.setBold(true);
    big.setBold(true);
    big.setPointSizeF(base.pointSizeF() * 1.15);
    const bool moving = t_ < 1.0;

    // units not yet absorbed by RAM / the controller buffer in this tick
    auto arriving = [&](int unit, IoNode dest) {
        if (!f) return false;
        for (const IoPacket& pk : f->packets)
            if (pk.kind == PacketKind::Data && pk.unit == unit && pk.path.back() == dest && pk.p1 >= 1.0 && t_ < pk.t1) return true;
        return false;
    };

    // ---- system bus (owner colour) and the fixed links
    QColor busCol = cur.bus == BusUse::DMA ? iocol::dma() : cur.bus == BusUse::CPU ? iocol::cpu()
                  : (f && (f->cpu == CpuAct::Poll || f->cpu == CpuAct::DMASetup)) ? alpha(iocol::cpu(), 150) : faint(this, 90);
    p.setPen(QPen(busCol, 9, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(g.busL, g.busY), QPointF(g.busR, g.busY));
    for (IoNode n : {IoNode::CPU, IoNode::RAM, IoNode::Controller, IoNode::DMA}) {
        bool used = ioNodeUsed(mode, n);
        QColor c = faint(this, used ? 110 : 40);
        if (n == IoNode::DMA && cur.bus == BusUse::DMA) c = iocol::dma();
        p.setPen(QPen(c, 4, used ? Qt::SolidLine : Qt::DotLine));
        QPointF a = g.port(n);
        p.drawLine(a, QPointF(a.x(), g.busY));
    }
    {   // bus label on a small plate, so the vertical links never cross the text
        p.setFont(small);
        QString text = QString("System Bus: %1").arg(QString::fromStdString(cur.busActivity));
        QRectF plate(g.busL + 4, g.busY + 14, p.fontMetrics().horizontalAdvance(text) + 12, 18);
        p.setPen(QPen(faint(this, 70), 1));
        p.setBrush(palette().base());
        p.drawRoundedRect(plate, 4, 4);
        p.setPen(ink(this));
        p.drawText(plate, Qt::AlignCenter, text);
    }
    // device -> controller link
    {
        auto pts = g.hop(IoNode::Device, IoNode::Controller);
        p.setPen(QPen(faint(this, 110), 4));
        p.drawLine(pts[0], pts[1]);
    }
    // interrupt lines (dashed, orange when used)
    auto irqLine = [&](IoNode a, IoNode b, bool used) {
        auto pts = g.hop(a, b);
        p.setPen(QPen(used ? alpha(iocol::irq(), 150) : faint(this, 35), 2, Qt::DashLine));
        p.drawLine(pts[0], pts[1]);
    };
    irqLine(IoNode::Controller, IoNode::IntCtrl, mode == IoMode::Interrupt);
    irqLine(IoNode::DMA, IoNode::IntCtrl, mode == IoMode::DMA);
    irqLine(IoNode::IntCtrl, IoNode::CPU, mode != IoMode::Polling);
    if (mode != IoMode::Polling) {
        p.setFont(small);
        p.setPen(readable(this, alpha(iocol::irq(), 230)));
        p.drawText(QPointF(g.irqX + 4, g.busY - 8), "IRQ line");
    }

    // ---- highlighted routes of the moving packets (animated dashes, arrowhead)
    for (const Shown& s : shown) {
        if (s.p->path.size() < 2) continue;
        QPainterPath route = g.route(s.p->path);
        QColor c = s.p->kind == PacketKind::Irq ? iocol::irq()
                 : s.p->kind == PacketKind::DmaCommand || (s.p->kind == PacketKind::Data && mode == IoMode::DMA && s.p->path.front() != IoNode::Device) ? iocol::dma()
                 : s.p->kind == PacketKind::PollReply ? (s.p->positive ? iocol::ok() : iocol::irq()) : iocol::cpu();
        QPen pen(alpha(c, 170), 4, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin);
        pen.setDashOffset(-t_ * 12);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(route);
        // arrowhead at the destination
        QPointF end = route.pointAtPercent(1.0), before = route.pointAtPercent(0.97);
        double ang = std::atan2(end.y() - before.y(), end.x() - before.x());
        QPolygonF head;
        head << end << end - QPointF(std::cos(ang - 0.45) * 11, std::sin(ang - 0.45) * 11)
             << end - QPointF(std::cos(ang + 0.45) * 11, std::sin(ang + 0.45) * 11);
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(c, 220));
        p.drawPolygon(head);
    }

    // ---- components
    auto block = [&](IoNode n, const QString& title, const QColor& accent, bool active) {
        const QRectF& r = g.at(n);
        bool used = ioNodeUsed(mode, n);
        QColor a = used ? accent : iocol::inactive();
        p.setPen(QPen(used ? (active ? a : alpha(a, 170)) : alpha(a, 110), active ? 3 : 1.5, used ? Qt::SolidLine : Qt::DashLine));
        p.setBrush(alpha(a, !used ? 12 : active ? 55 : 24));
        p.drawRoundedRect(r, 8, 8);
        p.setFont(bold);
        p.setPen(used ? ink(this) : faint(this, 110));
        p.drawText(r.adjusted(7, 4, -4, 0), Qt::AlignLeft | Qt::AlignTop, p.fontMetrics().elidedText(title, Qt::ElideRight, int(r.width() - 10)));
        if (!used) {
            p.setFont(small);
            p.drawText(r.adjusted(7, 24, -4, -4), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                       QString("not used in %1").arg(ioModeName(mode)));
        }
        p.setFont(small);
        p.setPen(ink(this));
        return used;
    };
    auto line = [&](const QRectF& r, double y, const QString& text, const QColor& c = QColor(), const QFont* fnt = nullptr) {
        p.setFont(fnt ? *fnt : small);
        p.setPen(c.isValid() ? readable(this, c) : ink(this));
        p.drawText(QRectF(r.left() + 7, r.top() + y, r.width() - 12, 20), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(text, Qt::ElideRight, int(r.width() - 12)));
    };
    auto slot = [&](const QRectF& s, int unit, const QColor& fill, bool outlineOk) {
        p.setPen(QPen(outlineOk ? iocol::ok() : faint(this, 120), outlineOk ? 2.5 : 1));
        p.setBrush(unit > 0 ? fill : palette().base().color());
        p.drawRoundedRect(s, 3, 3);
        if (unit > 0 && s.width() > 16) {
            p.setPen(Qt::white);
            p.setFont(small);
            p.drawText(s, Qt::AlignCenter, QString("D%1").arg(unit));
        }
    };

    // CPU
    {
        const QRectF& r = g.at(IoNode::CPU);
        QColor c = f ? ioCpuColor(f->cpu) : iocol::cpu();
        block(IoNode::CPU, "CPU", c, f != nullptr);
        line(r, 26, QString::fromStdString(cur.cpuState), f ? (f->cpu == CpuAct::Poll ? ink(this) : c) : ink(this), &big);
        line(r, 50, QString("time t = %1").arg(pos_));
        if (f && f->cpu == CpuAct::Useful) {           // working: a small rotating activity arc
            QRectF arc(r.right() - 30, r.top() + 8, 18, 18);
            p.setPen(QPen(iocol::cpu(), 3, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawArc(arc, int(-(pos_ + t_) * 360 * 16 * 0.5) % (360 * 16), 270 * 16);
        }
        if (mode == IoMode::DMA && f && f->cpu == CpuAct::Useful && f->dmaActive)
            line(r, 70, "working during DMA", iocol::dma());
        else if (f && f->cpu == CpuAct::BusStall)
            line(r, 70, "cycle stolen by the DMA", iocol::irq());
        else if (f && (f->cpu == CpuAct::Poll || f->cpu == CpuAct::Copy || f->cpu == CpuAct::ISR || f->cpu == CpuAct::DMASetup || f->cpu == CpuAct::DMAComplete))
            line(r, 70, "CPU time spent on I/O", iocol::irq());
    }
    // Interrupt controller
    {
        const QRectF& r = g.at(IoNode::IntCtrl);
        bool irqNow = false;
        for (const Shown& s : shown)
            if (s.p->kind == PacketKind::Irq) irqNow = true;
        if (block(IoNode::IntCtrl, "Interrupt Controller", iocol::irq(), irqNow || cur.irqWaiting)) {
            bool lit = irqNow || cur.irqWaiting;
            QRectF lamp(r.left() + 8, r.top() + 30, 14, 14);
            p.setPen(QPen(faint(this, 150), 1));
            p.setBrush(lit ? iocol::irq() : palette().base().color());
            p.drawEllipse(lamp);
            p.setFont(small);
            p.setPen(ink(this));
            p.drawText(QRectF(lamp.right() + 6, lamp.top() - 3, r.width() - 34, 20), Qt::AlignLeft | Qt::AlignVCenter,
                       cur.irqWaiting ? "IRQ pending" : irqNow ? "IRQ signal" : "no interrupt");
        }
    }
    // RAM with the destination buffer slots
    {
        const QRectF& r = g.at(IoNode::RAM);
        bool writing = false;
        for (const Shown& s : shown)
            if (s.p->kind == PacketKind::Data && s.p->path.back() == IoNode::RAM) writing = true;
        block(IoNode::RAM, "RAM (destination buffer)", iocol::memory(), writing);
        std::vector<int> vis;
        for (int u : cur.ramUnits) if (!arriving(u, IoNode::RAM)) vis.push_back(u);
        line(r, 24, QString("%1 / %2 data units received").arg(vis.size()).arg(N));
        if (N <= 32) {
            int cols = std::min(N, 8), rows = (N + cols - 1) / cols;
            double top = r.top() + 46, sw = (r.width() - 14) / cols, sh = std::min(24.0, (r.bottom() - top - 6) / rows);
            for (int i = 0; i < N; ++i) {
                QRectF s(r.left() + 7 + (i % cols) * sw, top + (i / cols) * sh, sw - 3, sh - 3);
                int u = i < (int)vis.size() ? vis[i] : 0;
                bool fresh = false;
                if (u > 0 && f)
                    for (const IoPacket& pk : f->packets)
                        if (pk.kind == PacketKind::Data && pk.unit == u && pk.path.back() == IoNode::RAM && pk.p1 >= 1.0) fresh = true;
                slot(s, u, iocol::memory(), fresh);
            }
        }
        if (cur.complete) {
            QRectF b(r.left() + 7, r.bottom() - 26, r.width() - 14, 22);
            double a = moving ? t_ : 1.0;
            p.setPen(Qt::NoPen);
            p.setBrush(alpha(iocol::ok(), int(60 + 180 * a)));
            p.drawRoundedRect(b, 6, 6);
            p.setPen(Qt::white);
            p.setFont(bold);
            p.drawText(b, Qt::AlignCenter, "✓ Transfer complete");
        }
    }
    // I/O device
    {
        const QRectF& r = g.at(IoNode::Device);
        bool producing = false;
        for (const Shown& s : shown)
            if (s.p->path.front() == IoNode::Device) producing = true;
        block(IoNode::Device, "I/O Device", iocol::cpu(), producing);
        p.setFont(small);
        p.setPen(ink(this));
        p.drawText(r.adjusted(7, 24, -5, -22), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, QString::fromStdString(cur.deviceStatus));
        // progress towards the next data unit (device interval R)
        int last = -1, done = 0;
        for (int i = 0; i < pos_; ++i)
            for (const IoPacket& pk : (*frames_)[i].packets)
                if (pk.path.front() == IoNode::Device) { last = i; ++done; }
        if (done < N) {
            double prog = std::clamp((pos_ - 1 - last) / double(r_->params.deviceInterval), 0.0, 1.0);
            QRectF bar(r.left() + 7, r.bottom() - 16, r.width() - 14, 8);
            p.setPen(QPen(faint(this, 120), 1));
            p.setBrush(palette().base());
            p.drawRect(bar);
            p.fillRect(QRectF(bar.left(), bar.top(), bar.width() * prog, bar.height()), iocol::cpu());
        }
    }
    // device controller with its buffer and status register
    {
        const QRectF& r = g.at(IoNode::Controller);
        bool active = false;
        for (const Shown& s : shown)
            if (s.p->path.front() == IoNode::Controller || s.p->path.back() == IoNode::Controller) active = true;
        block(IoNode::Controller, "Device Controller", iocol::cpu(), active);
        std::vector<int> vis;
        for (int u : cur.bufferUnits) if (!arriving(u, IoNode::Controller)) vis.push_back(u);
        bool ready = !vis.empty();
        line(r, 24, QString("Status: %1").arg(ready ? "READY" : "BUSY"), ready ? iocol::ok() : iocol::irq(), &bold);
        int cap = r_->params.bufferCap, show = std::min(cap, 8);
        line(r, 44, QString("Buffer %1 / %2").arg(vis.size()).arg(cap));
        double top = r.top() + 66, sw = (r.width() - 14) / show, sh = std::min(24.0, r.bottom() - top - 6);
        for (int i = 0; i < show; ++i)
            slot(QRectF(r.left() + 7 + i * sw, top, sw - 3, sh), i < (int)vis.size() ? vis[i] : 0, iocol::cpu(), false);
    }
    // DMA controller
    {
        const QRectF& r = g.at(IoNode::DMA);
        if (block(IoNode::DMA, "DMA Controller", iocol::dma(), cur.dmaActive)) {
            int left = N - cur.transferred;
            line(r, 24, QString("Count register: %1").arg(f ? left : N));
            QString st = !f ? "waiting to be programmed" : cur.bus == BusUse::DMA ? "bus master: writing to RAM"
                       : cur.dmaActive ? (f->cpu == CpuAct::DMASetup ? "being programmed by the CPU" : "transferring")
                       : cur.complete || cur.transferred == N ? "finished" : "programmed, waiting for data";
            line(r, 44, st, cur.dmaActive ? iocol::dma() : QColor());
            line(r, 64, "source: controller  ->  RAM");
        }
    }

    // ---- packets on top
    for (const Shown& s : shown) {
        const IoPacket& pk = *s.p;
        QPainterPath route = g.route(pk.path);
        QPointF at = pk.path.size() == 1 ? g.port(pk.path[0]) : route.pointAtPercent(std::clamp(s.frac, 0.0, 1.0));
        p.setFont(bold);
        int tw = p.fontMetrics().horizontalAdvance(QString::fromStdString(pk.label)) + 14;
        QRectF box(at.x() - tw / 2.0, at.y() - 11, tw, 22);
        switch (pk.kind) {
            case PacketKind::Data: {
                bool viaDma = mode == IoMode::DMA && pk.path.front() != IoNode::Device;
                p.setPen(QPen(Qt::white, 1.5));
                p.setBrush(viaDma ? iocol::dma() : iocol::cpu());
                p.drawRoundedRect(box, 5, 5);
                p.setPen(Qt::white);
                break;
            }
            case PacketKind::PollRequest:
                p.setPen(QPen(iocol::cpu(), 2));
                p.setBrush(palette().base());
                p.drawRoundedRect(box, 10, 10);
                p.setPen(ink(this));
                break;
            case PacketKind::PollReply:
                p.setPen(QPen(ui::darkInk(), 1));
                p.setBrush(pk.positive ? iocol::ok() : iocol::irq());
                p.drawRoundedRect(box, 10, 10);
                p.setPen(pk.positive ? QColor(Qt::white) : ui::darkInk());
                break;
            case PacketKind::Irq: {
                double ring = 12 + 14 * s.s;            // expanding pulse
                p.setPen(QPen(alpha(iocol::irq(), int(200 * (1 - s.s)) + 30), 2));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(at, ring + tw / 2.0, ring);
                QPolygonF hex;
                double hw = tw / 2.0 + 4;
                hex << QPointF(at.x() - hw, at.y()) << QPointF(at.x() - hw + 8, at.y() - 12) << QPointF(at.x() + hw - 8, at.y() - 12)
                    << QPointF(at.x() + hw, at.y()) << QPointF(at.x() + hw - 8, at.y() + 12) << QPointF(at.x() - hw + 8, at.y() + 12);
                p.setPen(QPen(ui::darkInk(), 1));
                p.setBrush(iocol::irq());
                p.drawPolygon(hex);
                p.setPen(ui::darkInk());
                break;
            }
            case PacketKind::DmaCommand:
                p.setPen(QPen(iocol::dma(), 2));
                p.setBrush(palette().base());
                p.drawRect(box);
                p.setPen(ink(this));
                break;
        }
        p.drawText(box, Qt::AlignCenter, QString::fromStdString(pk.label));
    }

    // ---- legend
    p.setFont(small);
    double x = 8, y = H * 0.93;
    auto chip = [&](const QColor& c, const QString& t) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(x, y, 12, 12), 3, 3);
        p.setPen(ink(this));
        p.drawText(QPointF(x + 16, y + 11), t);
        x += 26 + p.fontMetrics().horizontalAdvance(t);
    };
    chip(iocol::cpu(), "data / CPU");
    chip(iocol::ok(), "ready / done");
    chip(iocol::irq(), "interrupt / waiting");
    chip(iocol::memory(), "RAM");
    chip(iocol::dma(), "DMA");
    chip(iocol::inactive(), "not used");
}

// ================================================================ IoTimeline

static const int kLab = 118, kCol = 14, kRow = 20, kHead = 18;

IoTimeline::IoTimeline(QWidget* parent) : QWidget(parent) { setAccessibleName("I/O timeline"); }

void IoTimeline::setResults(const std::vector<const IoResult*>& rs, int upto) {
    rs_ = rs;
    upto_ = upto;
    setMinimumSize(sizeHint());
    resize(sizeHint());
    update();
}

QSize IoTimeline::sizeHint() const {
    int ticks = 0;
    for (const IoResult* r : rs_) ticks = std::max(ticks, (int)r->ticks.size());
    int lanes = rs_.size() == 1 ? 2 : (int)rs_.size() + 1;
    return QSize(kLab + std::max(40, ticks + 2) * kCol, kHead + lanes * kRow + 34);
}

void IoTimeline::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().base());
    if (rs_.empty()) return;
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    p.setFont(small);
    int ticks = 0;
    for (const IoResult* r : rs_) ticks = std::max(ticks, (int)r->ticks.size());
    for (int t = 0; t <= ticks; t += 5) {
        p.setPen(faint(this, 50));
        p.drawLine(kLab + t * kCol, kHead, kLab + t * kCol, height() - 30);
        p.setPen(ink(this));
        p.drawText(QRect(kLab + t * kCol - 2, 0, 30, kHead), Qt::AlignLeft | Qt::AlignVCenter, QString::number(t));
    }
    int lane = 0;
    auto label = [&](const QString& s) {
        p.setPen(ink(this));
        p.drawText(QRect(4, kHead + lane * kRow, kLab - 8, kRow), Qt::AlignVCenter, s);
    };
    auto cell = [&](int t, const QColor& c, const QString& ch) {
        QRect r(kLab + t * kCol + 1, kHead + lane * kRow + 2, kCol - 2, kRow - 4);
        p.fillRect(r, c);
        if (!ch.isEmpty()) {
            p.setPen(c.lightness() > 150 ? ui::darkInk() : QColor(Qt::white));
            p.drawText(r, Qt::AlignCenter, ch);
        }
    };
    const bool single = rs_.size() == 1;
    for (const IoResult* r : rs_) {
        int lim = single ? upto_ : (int)r->ticks.size();
        label(single ? QString("CPU") : QString("%1 CPU").arg(r->mode == IoMode::Interrupt ? "Interrupt" : ioModeName(r->mode)));
        for (int t = 0; t < lim && t < (int)r->ticks.size(); ++t) cell(t, ioCpuColor(r->ticks[t].cpu), cpuLetter(r->ticks[t].cpu));
        if (r->m.completion > 0 && r->m.completion <= lim) {
            p.setPen(QPen(iocol::ok(), 3));
            int x = kLab + r->m.completion * kCol;
            p.drawLine(x, kHead + lane * kRow, x, kHead + (lane + 1) * kRow);
        }
        ++lane;
        if (single || r->mode == IoMode::DMA) {
            label(single ? "Data transfer" : "DMA transfer");
            for (int t = 0; t < lim && t < (int)r->ticks.size(); ++t) {
                const IoTick& k = r->ticks[t];
                if (k.dmaBusy) cell(t, k.bus == BusUse::DMA ? iocol::dma() : alpha(iocol::dma(), 120), "T");
                else if (k.cpu == CpuAct::Copy) cell(t, iocol::memory(), "C");
            }
            ++lane;
        }
    }
    // legend
    int y = kHead + lane * kRow + 10, x = 4;
    auto key = [&](const QColor& c, const QString& letter, const QString& name) {
        p.fillRect(QRect(x, y, 12, 12), c);
        p.setPen(c.lightness() > 150 ? ui::darkInk() : QColor(Qt::white));
        p.drawText(QRect(x, y, 12, 12), Qt::AlignCenter, letter);
        p.setPen(ink(this));
        p.drawText(x + 15, y + 11, name);
        x += 26 + p.fontMetrics().horizontalAdvance(name);
    };
    key(iocol::cpu(), "U", "useful work");
    key(iocol::poll(), "P", "polling");
    key(iocol::irq(), "I", "interrupt service");
    key(iocol::memory(), "C", "CPU copying");
    key(iocol::dma(), "S", "DMA setup");
    key(iocol::dma(), "T", "DMA transfer");
    key(iocol::inactive(), "-", "idle");
    key(ioCpuColor(CpuAct::BusStall), "W", "waiting for bus");
    p.setPen(ink(this));
    p.drawText(x + 4, y + 11, "| green bar = transfer complete");
}
