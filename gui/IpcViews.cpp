// IpcViews.cpp - animated processes and communication object (display only).
#include "IpcViews.h"
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include "Style.h"

namespace ipccol {
QColor sender()   { return QColor("#3b6fb6"); }
QColor shm()      { return QColor("#8e5ea2"); }
QColor pipe()     { return QColor("#17806d"); }
QColor waiting()  { return QColor("#f28e2b"); }
QColor ok()       { return QColor("#3d9142"); }
QColor inactive() { return QColor("#9aa0a6"); }
QColor error()    { return QColor("#d64545"); }
}

static QColor ink(const QWidget* w) { return w->palette().text().color(); }
static QColor faint(const QWidget* w, int a) { QColor c = ink(w); c.setAlpha(a); return c; }
static QColor alpha(QColor c, int a) { c.setAlpha(std::clamp(a, 0, 255)); return c; }
static QColor readable(const QWidget* w, QColor c) { return w->palette().base().color().lightness() < 128 ? c.lighter(160) : c; }
static double ease(double s) { return s < 0.5 ? 2 * s * s : 1 - std::pow(-2 * s + 2, 2) / 2; }
static QString qs(const std::string& s) { return QString::fromUtf8(s.data(), (int)s.size()); }
// One byte as a cell label (printable ASCII, else hex).
static QString byteText(char c) {
    unsigned char u = (unsigned char)c;
    if (u == 0) return QString();
    if (u >= 32 && u < 127) return QString(QChar(u));
    return QString("%1").arg(u, 2, 16, QChar('0')).toUpper();
}

IpcCommView::IpcCommView(QWidget* parent) : QWidget(parent) {
    anim_.setStartValue(0.0);
    anim_.setEndValue(1.0);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { t_ = v.toDouble(); update(); });
    connect(&anim_, &QVariantAnimation::finished, this, [this] { t_ = 1.0; update(); });
    setAccessibleName("IPC view: Process A, the communication object and Process B");
    setMinimumSize(minimumSizeHint());
}

void IpcCommView::setTrace(const IpcScenario* sc, const IpcSim* sim, const std::vector<IpcFrame>* frames) {
    anim_.stop();
    sc_ = sc;
    sim_ = sim;
    frames_ = frames;
    pos_ = 0;
    t_ = 1;
    update();
}

void IpcCommView::setPosition(int pos, int animMs) {
    anim_.stop();
    pos_ = pos;
    t_ = 1;
    if (animMs > 0 && pos > 0 && frames_ && pos < (int)frames_->size()) {
        t_ = 0;
        anim_.setDuration(animMs);
        anim_.start();
    }
    update();
}

void IpcCommView::setFrozen(bool on) {
    if (on && anim_.state() == QAbstractAnimation::Running) anim_.pause();
    else if (!on && anim_.state() == QAbstractAnimation::Paused) anim_.resume();
}

int IpcCommView::movingPackets() const {
    if (!frames_ || pos_ <= 0 || pos_ >= (int)frames_->size() || t_ >= 1.0) return 0;
    return (int)(*frames_)[pos_].packets.size();
}

void IpcCommView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    if (!sc_ || !sim_ || !frames_ || pos_ < 0 || pos_ >= (int)frames_->size()) {
        p.setPen(ink(this));
        p.drawText(rect(), Qt::AlignCenter, "Type a message and choose a mechanism");
        return;
    }
    const double W = width(), H = height();
    const IpcFrame& f = (*frames_)[pos_];
    const IpcSnapshot& s = sim_->trace()[pos_];
    const IpcSnapshot& prev = sim_->trace()[std::max(0, pos_ - 1)];
    const IpcConfig& cfg = sim_->config();
    const bool moving = t_ < 1.0;
    QFont small = font(), bold = font(), big = font(), mono = font();
    small.setPointSizeF(font().pointSizeF() * 0.85);
    bold.setBold(true);
    big.setBold(true);
    big.setPointSizeF(font().pointSizeF() * 1.1);
    mono.setFamily("monospace");
    mono.setStyleHint(QFont::Monospace);
    mono.setBold(true);

    const QRectF cardA(W * 0.02, H * 0.06, W * 0.21, H * 0.74), cardB(W * 0.77, H * 0.06, W * 0.21, H * 0.74);
    const QRectF obj(W * 0.28, H * 0.12, W * 0.44, H * 0.62);
    const QPointF portA(cardA.right(), cardA.center().y()), portB(cardB.left(), cardB.center().y());
    // progress of a packet inside this step
    auto prog = [&](const IpcPacket& pk) { return ease(std::clamp((t_ - pk.t0) / std::max(1e-6, pk.t1 - pk.t0), 0.0, 1.0)); };
    auto arrow = [&](QPointF a, QPointF b, const QColor& c, Qt::PenStyle st, double w = 2.5) {
        p.setPen(QPen(c, w, st, Qt::RoundCap));
        p.drawLine(a, b);
        double ang = std::atan2(b.y() - a.y(), b.x() - a.x());
        QPolygonF head;
        head << b << b - QPointF(std::cos(ang - 0.45) * 10, std::sin(ang - 0.45) * 10)
             << b - QPointF(std::cos(ang + 0.45) * 10, std::sin(ang + 0.45) * 10);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPolygon(head);
    };
    auto cell = [&](const QRectF& r, const QString& text, const QColor& fill, const QColor& border, bool dashed = false) {
        p.setPen(QPen(border, 1, dashed ? Qt::DashLine : Qt::SolidLine));
        p.setBrush(fill);
        p.drawRoundedRect(r, 3, 3);
        if (!text.isEmpty()) {
            p.setFont(mono);
            p.setPen(fill.alpha() > 120 && fill.lightness() < 170 ? QColor(Qt::white) : ink(this));
            p.drawText(r, Qt::AlignCenter, text);
        }
    };
    // the step's packets (for hiding contents that are still on the way)
    const IpcPacket* toObj = nullptr;
    const IpcPacket* toB = nullptr;
    for (const IpcPacket& pk : f.packets) {
        if (pk.to == -1 && pk.from == 0) toObj = &pk;
        if (pk.to == 1) toB = &pk;
    }

    // ================================================================ communication object
    std::vector<QRectF> cellR;            // queue cellR / pipe cells / shm cells (index = model index)
    if (sc_->mode == IpcMode::SharedMemory) {
        bool fadeIn = f.kind == IpcStepKind::Create && moving, fadeOut = f.kind == IpcStepKind::Remove && moving && !s.shmExists;
        const IpcSnapshot& seg = fadeOut ? prev : s;
        double a = fadeIn ? t_ : fadeOut ? 1 - t_ : 1;
        if (seg.shmExists) {
            QRectF box = obj.adjusted(0, obj.height() * 0.12, 0, -obj.height() * 0.12);
            p.setPen(QPen(alpha(ipccol::shm(), int(255 * a)), 2.5, seg.shmRemoved ? Qt::DashLine : Qt::SolidLine));
            p.setBrush(alpha(ipccol::shm(), int(28 * a)));
            p.drawRoundedRect(box, 10, 10);
            p.setFont(bold);
            p.setPen(alpha(ink(this), int(255 * a)));
            p.drawText(box.adjusted(10, 6, -8, 0), Qt::AlignLeft | Qt::AlignTop, "Shared memory segment");
            p.setFont(small);
            p.drawText(box.adjusted(10, 26, -8, 0), Qt::AlignLeft | Qt::AlignTop,
                       QString("id %1, %2 bytes, attached by %3 process(es)%4").arg(cfg.shmId).arg(seg.shmBytes.size()).arg(seg.shmAttach)
                           .arg(seg.shmRemoved ? " - marked for removal" : ""));
            int n = (int)seg.shmBytes.size(), cols = std::min(n, 8), rows = (n + cols - 1) / std::max(1, cols);
            QRectF area = box.adjusted(12, 50, -12, -30);
            double cw = area.width() / std::max(1, cols), ch = std::min(34.0, area.height() / std::max(1, rows));
            for (int i = 0; i < n; ++i) cellR.push_back(QRectF(area.left() + (i % cols) * cw + 2, area.top() + (i / cols) * ch + 2, cw - 4, ch - 4));
            for (int i = 0; i < n; ++i) {
                char c = seg.shmBytes[i];
                bool storing = false, loading = false;
                for (const IpcPacket& pk : f.packets) {
                    if (i < pk.slot || i >= pk.slot + pk.count) continue;
                    double share = moving ? prog(pk) * pk.count : pk.count;
                    if (pk.kind == IpcPacketKind::Store) { storing = true; if (i - pk.slot >= share) c = prev.shmBytes.size() > (size_t)i ? prev.shmBytes[i] : 0; }
                    if (pk.kind == IpcPacketKind::Load && i - pk.slot < share) loading = true;
                }
                QColor fill = c ? alpha(ipccol::shm(), int(200 * a)) : alpha(palette().base().color(), int(255 * a));
                if (loading) fill = alpha(ipccol::ok(), int(220 * a));
                cell(cellR[i], c ? byteText(c) : QString(), fill, storing || loading ? alpha(ink(this), 200) : faint(this, int(110 * a)));
                if (!c) { p.setFont(small); p.setPen(faint(this, int(90 * a))); p.drawText(cellR[i], Qt::AlignCenter, QString::number(i)); }
            }
            p.setFont(small);
            p.setPen(alpha(ink(this), int(230 * a)));
            p.drawText(box.adjusted(10, 0, -8, -6), Qt::AlignLeft | Qt::AlignBottom, "Both processes use these same bytes");
        } else {
            p.setPen(QPen(faint(this, 70), 1.5, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            QRectF box = obj.adjusted(obj.width() * 0.1, obj.height() * 0.3, -obj.width() * 0.1, -obj.height() * 0.3);
            p.drawRoundedRect(box, 10, 10);
            p.setFont(small);
            p.setPen(faint(this, 150));
            p.drawText(box, Qt::AlignCenter, s.shmRemoved || pos_ > 0 ? "segment removed" : "no shared segment yet");
        }
        // attachment links (grow on attach, shrink on detach)
        for (int pr = 0; pr < 2; ++pr) {
            bool now = s.procs[pr].attached, before = prev.procs[pr].attached;
            double len = now ? (moving && !before ? t_ : 1.0) : (moving && before ? 1 - t_ : 0.0);
            if (len <= 0 || cellR.empty()) continue;
            QPointF from = pr == 0 ? portA : portB;
            QPointF to(pr == 0 ? obj.left() : obj.right(), obj.center().y());
            QPointF end = from + (to - from) * len;
            p.setPen(QPen(ipccol::shm(), 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(from, end);
        }
        // memory store / load arrows
        for (const IpcPacket& pk : f.packets) {
            if (!moving || cellR.empty() || (pk.kind != IpcPacketKind::Store && pk.kind != IpcPacketKind::Load)) continue;
            QRectF cells = cellR[std::min(pk.slot, (int)cellR.size() - 1)].united(cellR[std::min(pk.slot + pk.count - 1, (int)cellR.size() - 1)]);
            QPointF a = pk.kind == IpcPacketKind::Store ? QPointF(portA.x(), portA.y() + 26) : QPointF(cells.right(), cells.center().y());
            QPointF b = pk.kind == IpcPacketKind::Store ? QPointF(cells.left(), cells.center().y()) : QPointF(portB.x(), portB.y() + 26);
            QColor c = pk.kind == IpcPacketKind::Store ? ipccol::sender() : ipccol::ok();
            arrow(a, b, alpha(c, 200), Qt::DashLine);
        }
    } else if (sc_->mode == IpcMode::MessagePassing) {
        // the kernel owns the queue
        p.setPen(QPen(faint(this, 120), 1.5, Qt::DashLine));
        p.setBrush(alpha(ipccol::sender(), 14));
        p.drawRoundedRect(obj, 12, 12);
        p.setFont(bold);
        p.setPen(ink(this));
        p.drawText(obj.adjusted(10, 6, -8, 0), Qt::AlignLeft | Qt::AlignTop, "Kernel");
        p.setFont(small);
        p.drawText(obj.adjusted(10, 26, -8, 0), Qt::AlignLeft | Qt::AlignTop,
                   cfg.direct ? QString("Link Process A -> Process B (holds %1)").arg(cfg.queueCapacity)
                              : QString("Mailbox %1: FIFO queue, holds %2 message(s)").arg(cfg.mailboxId).arg(cfg.queueCapacity));
        int cap = std::max<int>(cfg.queueCapacity, (int)s.queue.size());
        QRectF area = obj.adjusted(14, obj.height() * 0.32, -14, -obj.height() * 0.32);
        double sw = area.width() / std::max(1, cap);
        for (int i = 0; i < cap; ++i)          // slot 0 = head (oldest) next to the receiver
            cellR.push_back(QRectF(area.right() - (i + 1) * sw + 3, area.top(), sw - 6, area.height()));
        for (int i = 0; i < cap; ++i) {
            bool has = i < (int)s.queue.size();
            if (has && moving && toObj && toObj->slot == i) has = false;            // still on its way
            if (has) {
                const IpcMessage& m = s.queue[i];
                cell(cellR[i], qs(m.text), ipccol::sender(), ipccol::sender());
                if (m.to >= 0) {
                    p.setFont(small);
                    p.setPen(ink(this));
                    p.drawText(cellR[i].adjusted(0, cellR[i].height() + 2, 0, 18), Qt::AlignHCenter | Qt::AlignTop, "to B");
                }
            } else {
                cell(cellR[i], QString(), palette().base().color(), faint(this, 110), true);
            }
        }
        p.setFont(small);
        p.setPen(ink(this));
        p.drawText(QRectF(area.left(), area.bottom() + 20, area.width(), 16), Qt::AlignRight, "oldest message leaves first  ->");
        p.drawText(QRectF(obj.left() + 10, obj.bottom() - 22, obj.width() - 20, 16), Qt::AlignLeft,
                   QString("%1 / %2 message(s) queued; the kernel copies each one in and out").arg(s.queue.size()).arg(cfg.queueCapacity));
        arrow(portA, QPointF(obj.left(), portA.y()), faint(this, 90), Qt::SolidLine, 2);
        arrow(QPointF(obj.right(), portB.y()), portB, faint(this, 90), Qt::SolidLine, 2);
    } else {
        // pipe: write end on the left, read end on the right, oldest byte next to the read end
        double th = std::min(64.0, obj.height() * 0.32);
        QRectF tube(obj.left() + 10, obj.center().y() - th / 2, obj.width() - 20, th);
        p.setFont(bold);
        p.setPen(ink(this));
        p.drawText(QRectF(obj.left(), obj.top(), obj.width(), 20), Qt::AlignHCenter | Qt::AlignTop,
                   cfg.namedPipe ? "Named pipe (FIFO)  /tmp/ossim.fifo" : "Unnamed pipe  (pipe() + fork())");
        p.setFont(small);
        p.drawText(QRectF(obj.left(), obj.top() + 20, obj.width(), 18), Qt::AlignHCenter | Qt::AlignTop,
                   QString("kernel byte buffer: %1 / %2 bytes").arg(s.pipeBuf.size()).arg(cfg.pipeCapacity));
        p.setPen(QPen(ipccol::pipe(), 3));
        p.setBrush(alpha(ipccol::pipe(), 26));
        p.drawRoundedRect(tube, th / 2, th / 2);
        int cap = cfg.pipeCapacity;
        QRectF area = tube.adjusted(th / 2, 8, -th / 2, -8);
        double cw = area.width() / std::max(1, cap);
        for (int i = 0; i < cap; ++i)         // byte i of the buffer: i = 0 at the read end (right)
            cellR.push_back(QRectF(area.right() - (i + 1) * cw + 1, area.top(), cw - 2, area.height()));
        for (int i = 0; i < cap; ++i) {
            bool has = i < (int)s.pipeBuf.size();
            if (has && moving && toObj && i >= toObj->slot && i < toObj->slot + toObj->count) has = false;
            cell(cellR[i], has ? byteText(s.pipeBuf[i]) : QString(), has ? ipccol::pipe() : palette().base().color(), faint(this, 90));
        }
        // ends and their owners
        bool wOpen = s.procs[0].writeOpen, rOpen = s.procs[1].readOpen;
        QPointF wEnd(tube.left(), tube.center().y()), rEnd(tube.right(), tube.center().y());
        p.setPen(QPen(wOpen ? ipccol::pipe() : faint(this, 90), wOpen ? 3 : 2, wOpen ? Qt::SolidLine : Qt::DashLine));
        p.drawLine(portA, wEnd);
        p.setPen(QPen(rOpen ? ipccol::pipe() : faint(this, 90), rOpen ? 3 : 2, rOpen ? Qt::SolidLine : Qt::DashLine));
        p.drawLine(rEnd, portB);
        p.setFont(small);
        p.setPen(readable(this, wOpen ? ipccol::pipe() : ipccol::inactive()));
        p.drawText(QRectF(tube.left() - 30, tube.bottom() + 4, 120, 16), Qt::AlignLeft, wOpen ? "write end" : "write end CLOSED");
        p.setPen(readable(this, rOpen ? ipccol::pipe() : ipccol::inactive()));
        p.drawText(QRectF(tube.right() - 90, tube.bottom() + 4, 120, 16), Qt::AlignLeft, "read end");
        p.setPen(ink(this));
        p.drawText(QRectF(obj.left(), tube.bottom() + 24, obj.width(), 34), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   "bytes flow left to right; no message boundaries");
    }

    // ================================================================ process cards
    const std::string roleA = sc_->mode == IpcMode::MessagePassing ? "Sender" : "Writer";
    const std::string roleB = sc_->mode == IpcMode::MessagePassing ? "Receiver" : "Reader";
    for (int pr = 0; pr < 2; ++pr) {
        const QRectF& r = pr == 0 ? cardA : cardB;
        const IpcProcState& ps = s.procs[pr];
        const std::string& st = f.state[pr];
        bool blocked = ps.blocked, done = st == "Finished", resumed = f.wake && f.actor == pr;
        QColor accent = blocked ? ipccol::waiting() : pr == 0 ? ipccol::sender() : ipccol::ok();
        // blocked: pulsing orange ring; resumed: green ring fading out
        if (blocked || (resumed && moving)) {
            double pulse = blocked ? (moving ? 0.5 + 0.5 * std::sin(t_ * 6.28) : 0.6) : 1 - t_;
            p.setPen(QPen(alpha(blocked ? ipccol::waiting() : ipccol::ok(), int(70 + 150 * pulse)), 6));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-4, -4, 4, 4), 12, 12);
        }
        p.setPen(QPen(accent, f.actor == pr || blocked ? 3 : 1.5));
        p.setBrush(alpha(accent, 22));
        p.drawRoundedRect(r, 10, 10);
        p.setFont(big);
        p.setPen(ink(this));
        p.drawText(r.adjusted(10, 6, -6, 0), Qt::AlignLeft | Qt::AlignTop, pr == 0 ? "Process A" : "Process B");
        p.setFont(small);
        p.drawText(r.adjusted(10, 28, -6, 0), Qt::AlignLeft | Qt::AlignTop, qs(pr == 0 ? roleA : roleB));
        // state badge
        QString badge = blocked ? QString("⏸ Blocked") : (resumed ? "▶ " : done ? "✓ " : "") + qs(st);
        QRectF b(r.left() + 8, r.top() + 50, r.width() - 16, 24);
        QColor bc = blocked ? ipccol::waiting() : done ? ipccol::ok() : st == "Ready" ? ipccol::inactive() : pr == 0 ? ipccol::sender() : ipccol::ok();
        p.setPen(Qt::NoPen);
        p.setBrush(bc);
        p.drawRoundedRect(b, 6, 6);
        p.setFont(bold);
        p.setPen(blocked ? ui::darkInk() : QColor(Qt::white));
        p.drawText(b.adjusted(6, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(badge, Qt::ElideRight, int(b.width() - 10)));
        // mechanism detail
        QString detail;
        if (sc_->mode == IpcMode::SharedMemory)
            detail = ps.attached ? QString("segment mapped at\n0x%1").arg(ps.attachAddr, 0, 16) : QString("not attached");
        else if (sc_->mode == IpcMode::MessagePassing)
            detail = pr == 0 ? QString("messages sent: %1").arg(ps.sent) : QString("messages received: %1").arg(ps.received);
        else
            detail = pr == 0 ? QString("write end: %1").arg(ps.writeOpen ? "open" : "closed") : QString("read end: %1").arg(ps.readOpen ? "open" : "closed");
        if (blocked) detail = qs(st.substr(st.find(':') + 2)) + " - waiting\n" + detail;
        p.setFont(small);
        p.setPen(ink(this));
        p.drawText(r.adjusted(10, 82, -6, 0), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, detail);
        // data box: what A sent / what B received (B's box updates when the packet arrives)
        std::string data = pr == 0 ? f.sent : (moving && toB && pos_ > 0 ? (*frames_)[pos_ - 1].received : f.received);
        QRectF d(r.left() + 8, r.bottom() - 70, r.width() - 16, 60);
        p.setPen(QPen(faint(this, 110), 1));
        p.setBrush(pr == 1 && !data.empty() ? alpha(ipccol::ok(), 50) : palette().base().color());
        p.drawRoundedRect(d, 6, 6);
        p.setPen(ink(this));
        p.drawText(d.adjusted(6, 3, -4, 0), Qt::AlignLeft | Qt::AlignTop, pr == 0 ? "Data sent:" : "Data received:");
        p.setFont(mono);
        p.drawText(d.adjusted(6, 20, -4, -2), Qt::AlignLeft | Qt::AlignTop | Qt::TextWrapAnywhere, data.empty() ? QString("-") : qs(data));
    }

    // ================================================================ moving packets
    if (moving) {
        for (const IpcPacket& pk : f.packets) {
            if (pk.kind != IpcPacketKind::Message && pk.kind != IpcPacketKind::Bytes) continue;
            if (cellR.empty()) continue;
            int first = std::clamp(pk.slot, 0, (int)cellR.size() - 1), last = std::clamp(pk.slot + pk.count - 1, 0, (int)cellR.size() - 1);
            QPointF target = cellR[first].united(cellR[last]).center();
            QPainterPath path;
            if (pk.from == 0) {
                path.moveTo(portA);
                if (pk.kind == IpcPacketKind::Bytes) path.lineTo(QPointF(obj.left() + 10, target.y()));   // enter at the write end
                path.lineTo(target);
            } else {
                path.moveTo(target);
                if (pk.kind == IpcPacketKind::Bytes) path.lineTo(QPointF(obj.right() - 10, target.y()));  // leave at the read end
                path.lineTo(portB);
            }
            QPointF at = path.pointAtPercent(prog(pk));
            QColor c = pk.to == 1 ? ipccol::ok() : pk.kind == IpcPacketKind::Bytes ? ipccol::pipe() : ipccol::sender();
            p.setPen(QPen(alpha(c, 110), 3, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            if (pk.kind == IpcPacketKind::Message) {
                p.setFont(bold);
                QString t = "✉ " + qs(pk.label);
                double w = p.fontMetrics().horizontalAdvance(t) + 16;
                QRectF box(at.x() - w / 2, at.y() - 13, w, 26);
                p.setPen(QPen(Qt::white, 1.5));
                p.setBrush(c);
                p.drawRoundedRect(box, 6, 6);
                p.setPen(Qt::white);
                p.drawText(box, Qt::AlignCenter, t);
            } else {                           // a group of bytes travels as a row of byte cells
                double cw = 18, w = cw * pk.label.size();
                for (size_t i = 0; i < pk.label.size(); ++i)
                    cell(QRectF(at.x() - w / 2 + i * cw, at.y() - 12, cw - 2, 24), byteText(pk.label[i]), c, Qt::white);
            }
        }
    }

    // ================================================================ banner, legend
    if (f.complete || f.failed) {
        QRectF ban(obj.left(), H * 0.80, obj.width(), 26);
        double a = moving ? t_ : 1.0;
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(f.failed ? ipccol::error() : ipccol::ok(), int(60 + 190 * a)));
        p.drawRoundedRect(ban, 7, 7);
        p.setFont(bold);
        p.setPen(Qt::white);
        p.drawText(ban, Qt::AlignCenter, f.failed ? "✗ Operation failed" : "✓ Communication completed successfully");
    }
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
    chip(ipccol::sender(), "sender / data");
    chip(ipccol::shm(), "shared memory");
    chip(ipccol::pipe(), "pipe");
    chip(ipccol::waiting(), "blocked");
    chip(ipccol::ok(), "received");
    chip(ipccol::inactive(), "idle");
}
