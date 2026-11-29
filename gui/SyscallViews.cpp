// SyscallViews.cpp - code editor, animated process tree and state timeline of the System Call Laboratory.
#include "SyscallViews.h"
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QTextBlock>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <functional>
#include "ModuleKit.h"
#include "Style.h"
#include "Theme.h"

using namespace syslab;

QColor sysStateColor(PState s) {
    switch (s) {
        case PState::Ready: return ui::semReady();
        case PState::Running: return ui::semRunning();
        case PState::Waiting: return ui::semWaiting();
        case PState::Sleeping: return QColor("#76b7b2");
        case PState::Zombie: return ui::semDone();
        case PState::Reaped: return ui::semIdle();
    }
    return ui::semIdle();
}

QString sysStateLabel(PState s) { return pstateName(s); }

static QColor ink(const QWidget* w) { return w->palette().text().color(); }
static QColor faint(const QWidget* w, int a) { QColor c = ink(w); c.setAlpha(a); return c; }

// =================================================================== highlighter

SyscallHighlighter::SyscallHighlighter(QTextDocument* doc) : QSyntaxHighlighter(doc) {}

void SyscallHighlighter::highlightBlock(const QString& text) {
    bool dark = ui::darkTheme();
    QTextCharFormat kw, sys, str, num, com, pre;
    kw.setForeground(QColor(dark ? "#c792ea" : "#8b2bb9"));
    kw.setFontWeight(QFont::Bold);
    sys.setForeground(QColor(dark ? "#82aaff" : "#1a56c7"));
    sys.setFontWeight(QFont::Bold);
    str.setForeground(QColor(dark ? "#c3e88d" : "#3d7a1a"));
    num.setForeground(QColor(dark ? "#f78c6c" : "#b35a00"));
    com.setForeground(QColor(dark ? "#8a9199" : "#6a737d"));
    com.setFontItalic(true);
    pre.setForeground(QColor(dark ? "#ffcb6b" : "#9a6a00"));
    static const QRegularExpression rxKw("\\b(int|pid_t|char|void|long|short|unsigned|signed|const|if|else|for|while|return|break|continue|NULL)\\b");
    static const QRegularExpression rxSys("\\b(fork|getpid|getppid|sleep|wait|waitpid|exit|_exit|execl|execlp|execv|execvp|WIFEXITED|WEXITSTATUS|WIFSIGNALED|WTERMSIG)\\b");
    static const QRegularExpression rxFn("\\b(printf|puts|perror|fflush)\\b");
    static const QRegularExpression rxNum("\\b[0-9]+\\b");
    static const QRegularExpression rxStr("\"([^\"\\\\]|\\\\.)*\"|'([^'\\\\]|\\\\.)'");
    auto apply = [&](const QRegularExpression& rx, const QTextCharFormat& f) {
        for (auto it = rx.globalMatch(text); it.hasNext();) { auto m = it.next(); setFormat(m.capturedStart(), m.capturedLength(), f); }
    };
    if (text.trimmed().startsWith('#')) { setFormat(0, text.size(), pre); setCurrentBlockState(0); return; }
    apply(rxNum, num);
    apply(rxKw, kw);
    apply(rxSys, sys);
    QTextCharFormat fn = sys;
    fn.setFontWeight(QFont::Normal);
    apply(rxFn, fn);
    apply(rxStr, str);
    // comments (// and multi-line /* */)
    int start = previousBlockState() == 1 ? 0 : -1;
    int i = 0;
    setCurrentBlockState(0);
    if (start == 0) {
        int e = text.indexOf("*/");
        if (e < 0) { setFormat(0, text.size(), com); setCurrentBlockState(1); return; }
        setFormat(0, e + 2, com);
        i = e + 2;
    }
    while (i < text.size()) {
        int sl = text.indexOf("//", i), ml = text.indexOf("/*", i);
        // ignore markers inside strings (good enough for the supported subset)
        auto inString = [&](int pos) { return pos >= 0 && format(pos).foreground().color() == str.foreground().color(); };
        if (inString(sl)) sl = -1;
        if (inString(ml)) ml = -1;
        if (sl < 0 && ml < 0) break;
        if (sl >= 0 && (ml < 0 || sl < ml)) { setFormat(sl, text.size() - sl, com); break; }
        int e = text.indexOf("*/", ml + 2);
        if (e < 0) { setFormat(ml, text.size() - ml, com); setCurrentBlockState(1); break; }
        setFormat(ml, e + 2 - ml, com);
        i = e + 2;
    }
}

// =================================================================== editor

namespace {
class Gutter : public QWidget {
public:
    explicit Gutter(SyscallEditor* e) : QWidget(e), ed_(e) {}
    QSize sizeHint() const override { return {ed_->gutterWidth(), 0}; }
protected:
    void paintEvent(QPaintEvent* e) override { ed_->paintGutter(e); }
    bool event(QEvent* e) override {
        if (e->type() == QEvent::ToolTip) {
            auto* he = static_cast<QHelpEvent*>(e);
            QString t = ed_->gutterTip(he->pos().y());
            if (t.isEmpty()) QToolTip::hideText(); else QToolTip::showText(he->globalPos(), t, this);
            return true;
        }
        return QWidget::event(e);
    }
private:
    SyscallEditor* ed_;
};
}

SyscallEditor::SyscallEditor(QWidget* parent) : QPlainTextEdit(parent) {
    QFont f("Monospace");
    f.setStyleHint(QFont::TypeWriter);
    setFont(f);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(' ') * 4);
    gutter_ = new Gutter(this);
    hl_ = new SyscallHighlighter(document());
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { setViewportMargins(gutterWidth(), 0, 0, 0); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& r, int dy) {
        if (dy) gutter_->scroll(0, dy);
        else gutter_->update(0, r.y(), gutter_->width(), r.height());
    });
    setViewportMargins(gutterWidth(), 0, 0, 0);
    setAccessibleName("C source code editor");
}

QSize SyscallEditor::minimumSizeHint() const { return {fontMetrics().averageCharWidth() * 16, fontMetrics().height() * 6}; }

int SyscallEditor::gutterWidth() const {
    int digits = QString::number(std::max(1, blockCount())).size();
    return 10 + fontMetrics().horizontalAdvance('9') * digits + 3 * 11;
}

void SyscallEditor::resizeEvent(QResizeEvent* e) {
    QPlainTextEdit::resizeEvent(e);
    QRect cr = contentsRect();
    gutter_->setGeometry(QRect(cr.left(), cr.top(), gutterWidth(), cr.height()));
}

void SyscallEditor::changeEvent(QEvent* e) {
    QPlainTextEdit::changeEvent(e);
    if (e->type() == QEvent::PaletteChange) hl_->rehighlight();
}

void SyscallEditor::setMarkers(const std::vector<Marker>& m) {
    markers_ = m;
    refreshSelections();
    gutter_->update();
}

void SyscallEditor::setErrorLine(int line) {
    errorLine_ = line;
    refreshSelections();
    gutter_->update();
}

void SyscallEditor::refreshSelections() {
    QList<QTextEdit::ExtraSelection> sel;
    auto lineSel = [&](int line, QColor c) {
        QTextBlock b = document()->findBlockByNumber(line - 1);
        if (!b.isValid()) return;
        QTextEdit::ExtraSelection s;
        s.format.setBackground(c);
        s.format.setProperty(QTextFormat::FullWidthSelection, true);
        s.cursor = QTextCursor(b);
        sel << s;
    };
    for (const Marker& m : markers_) {
        QColor c = m.color;
        c.setAlpha(m.actor ? 110 : 45);
        lineSel(m.line, c);
    }
    if (errorLine_ > 0) { QColor c = ui::semError(); c.setAlpha(90); lineSel(errorLine_, c); }
    setExtraSelections(sel);
}

void SyscallEditor::paintGutter(QPaintEvent* e) {
    QPainter p(gutter_);
    p.fillRect(e->rect(), palette().window().color());
    QTextBlock b = firstVisibleBlock();
    int n = b.blockNumber();
    int top = (int)blockBoundingGeometry(b).translated(contentOffset()).top();
    int h = (int)blockBoundingRect(b).height();
    int numW = fontMetrics().horizontalAdvance('9') * QString::number(std::max(1, blockCount())).size();
    while (b.isValid() && top <= e->rect().bottom()) {
        if (b.isVisible() && top + h >= e->rect().top()) {
            int line = n + 1;
            p.setPen(line == errorLine_ ? ui::semError() : faint(this, 140));
            p.drawText(QRect(2, top, numW + 2, h), Qt::AlignRight | Qt::AlignVCenter, QString::number(line));
            int k = 0;
            for (const Marker& m : markers_) {
                if (m.line != line) continue;
                if (k >= 3) { p.setPen(ink(this)); p.drawText(QRect(numW + 6 + 3 * 11, top, 8, h), Qt::AlignVCenter, "+"); break; }
                QRectF r(numW + 7 + k * 11, top + h / 2.0 - 4.5, 9, 9);
                p.setPen(m.actor ? QPen(ink(this), 1.5) : Qt::NoPen);
                p.setBrush(m.color);
                if (m.actor) p.drawRect(r); else p.drawEllipse(r);
                ++k;
            }
        }
        b = b.next();
        top += h;
        h = (int)blockBoundingRect(b).height();
        ++n;
    }
}

QString SyscallEditor::gutterTip(int y) const {
    QTextCursor c = cursorForPosition(QPoint(4, y));
    int line = c.blockNumber() + 1;
    QStringList t;
    for (const Marker& m : markers_)
        if (m.line == line) t << m.tip;
    return t.join("\n");
}

// =================================================================== process tree

static const double kNW = 156, kNH = 62, kSysH = 40, kGapX = 20, kGapY = 34;

ProcessTreeView::ProcessTreeView(QWidget* parent) : QWidget(parent) {
    anim_.setStartValue(0.0);
    anim_.setEndValue(1.0);
    anim_.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { t_ = v.toDouble(); update(); });
    setMouseTracking(false);
    setAccessibleName("Process creation tree");
    setToolTip("Solid arrow = current parent, dashed arrow = original creator (after re-parenting).\n"
               "Wheel or +/- = zoom, drag = pan, double-click = fit, click = inspect a process.");
}

void ProcessTreeView::clear(const QString& message) {
    nodes_.clear();
    from_.clear();
    to_.clear();
    flashes_.clear();
    message_ = message;
    last_ = nullptr;
    update();
}

void ProcessTreeView::setSelected(int pid) { selected_ = pid; update(); }
void ProcessTreeView::setShowReaped(bool on) { showReaped_ = on; if (last_) setState(last_, {}, false, 0); }
void ProcessTreeView::setShowSystem(bool on) { showSystem_ = on; if (last_) setState(last_, {}, false, 0); fit(); }
void ProcessTreeView::setArrangeByCreator(bool on) { byCreator_ = on; if (last_) { layout(); from_ = to_; } fit(); }

QPointF ProcessTreeView::nodeCenter(int pid) const { return to_.value(pid, QPointF(-1, -1)); }

void ProcessTreeView::setState(const State* s, const std::vector<Event>& events, bool animate, int animMs) {
    message_.clear();
    QMap<int, QPointF> old = to_;
    last_ = s;
    nodes_.clear();
    if (!s) { update(); return; }
    for (const Proc& p : s->procs) {
        if (p.system && !showSystem_) continue;
        if (p.state == PState::Reaped && !showReaped_) continue;
        Node n;
        n.pid = p.pid; n.ppid = p.ppid; n.orig = p.origPpid; n.system = p.system; n.ghost = p.state == PState::Reaped; n.state = p.state;
        n.title = QString("PID %1").arg(p.pid);
        n.sub = p.system ? (p.pid == 1 ? QString("init") : p.name == "bash" ? QString("bash") : QString("systemd --user"))
                         : QString::fromStdString(p.cmd);
        if (p.system) n.state3 = p.pid == 1 ? "init (reaper)" : p.name == "bash" ? QString::fromStdString(p.waitReason.empty() ? "shell" : p.waitReason) : "subreaper";
        else {
            QString st = sysStateLabel(p.state);
            if (p.state == PState::Zombie) st += p.termSignal ? QString(" (signal %1)").arg(p.termSignal) : QString(" (exit %1)").arg(p.exitCode);
            else if (p.state != PState::Reaped && p.line() > 0) st += QString("  line %1").arg(p.line());
            n.state3 = st;
            if (p.lastForkRet != -999999) n.extra = QString("fork() returned %1").arg(p.lastForkRet);
            if (p.execs > 0) n.extra = QString("image: %1").arg(QString::fromStdString(p.image ? p.image->name : ""));
        }
        nodes_.push_back(n);
    }
    layout();
    // animation bookkeeping: new nodes grow out of their parent's old position
    from_.clear();
    born_.clear();
    for (const Node& n : nodes_) {
        if (old.contains(n.pid)) from_[n.pid] = old[n.pid];
        else {
            born_.insert(n.pid);
            from_[n.pid] = old.contains(n.ppid) ? old[n.ppid] : to_.value(n.ppid, to_[n.pid]);
        }
    }
    // highlights of this step's events
    flashes_.clear();
    reparentArrows_.clear();
    for (const Event& e : events) {
        switch (e.kind) {
            case Ev::Launch: flashes_.push_back({e.pid, ui::semRunning(), "started by the shell"}); break;
            case Ev::Fork:
                flashes_.push_back({e.other, ui::semRunning(), "new child: fork() = 0"});
                flashes_.push_back({e.pid, ui::semRunning(), QString("fork() = %1").arg(e.other)});
                break;
            case Ev::ForkFail: flashes_.push_back({e.pid, ui::semError(), "fork() = -1 (no child)"}); break;
            case Ev::Exit: flashes_.push_back({e.pid, ui::semDone(), "exited: now a zombie"}); break;
            case Ev::Fault: flashes_.push_back({e.pid, ui::semError(), "killed by a signal"}); break;
            case Ev::WaitBlock: flashes_.push_back({e.pid, ui::semWaiting(), "wait(): blocked"}); break;
            case Ev::WaitReap:
                flashes_.push_back({e.pid, ui::semRunning(), QString("wait() = %1").arg(e.other)});
                flashes_.push_back({e.other, ui::semIdle(), "reaped by its parent"});
                break;
            case Ev::WaitNoChild: flashes_.push_back({e.pid, ui::semError(), "wait() = -1 (ECHILD)"}); break;
            case Ev::Reap: flashes_.push_back({e.other, ui::semIdle(), QString("reaped by %1").arg(e.pid)}); break;
            case Ev::Reparent: {
                flashes_.push_back({e.pid, QColor("#3d8bd9"), QString("adopted by %1").arg(e.other)});
                const Proc* c = s->find(e.pid);
                if (c) reparentArrows_.push_back({c->origPpid, e.pid});
                break;
            }
            case Ev::ExecOk: flashes_.push_back({e.pid, QColor("#3d8bd9"), "exec: image replaced (same PID)"}); break;
            case Ev::ExecFail: flashes_.push_back({e.pid, ui::semError(), "exec() = -1: old image kept"}); break;
            case Ev::Sleep: flashes_.push_back({e.pid, sysStateColor(PState::Sleeping), "sleep()"}); break;
            case Ev::Wake: flashes_.push_back({e.pid, ui::semReady(), "wakes up"}); break;
            default: break;
        }
    }
    if (!userMoved_) fit();
    anim_.stop();
    if (animate && animMs > 0) {
        t_ = 0;
        anim_.setDuration(animMs);
        anim_.start();
    } else t_ = 1;
    update();
}

// The node a process is drawn under: its CURRENT parent; a reaped process (ghost) and, in
// "arrange by creator" mode, every process is drawn under its creator (ancestry) when present.
int ProcessTreeView::layoutParent(const Node& n, const QSet<int>& present) const {
    if ((n.ghost || byCreator_) && present.contains(n.orig) && n.orig != n.pid) return n.orig;
    return n.ppid;
}

// Tidy tree layout: leaves take consecutive columns, a parent is centred above its children.
// Rows that hold only system processes (init, subreaper, shell) are thinner.
void ProcessTreeView::layout() {
    to_.clear();
    systemPids_.clear();
    QSet<int> present;
    for (const Node& n : nodes_) { present.insert(n.pid); if (n.system) systemPids_.insert(n.pid); }
    QMap<int, std::vector<int>> kids;
    std::vector<int> roots;
    for (const Node& n : nodes_) {
        int par = layoutParent(n, present);
        if (present.contains(par) && par != n.pid) kids[par].push_back(n.pid);
        else roots.push_back(n.pid);
    }
    for (auto& v : kids) std::sort(v.begin(), v.end());
    double nextX = 0;
    QMap<int, double> xs;
    QMap<int, int> depthOf;
    QSet<int> visiting;
    std::function<double(int, int)> place = [&](int pid, int depth) -> double {
        if (visiting.contains(pid)) return nextX;   // defensive: never loop
        visiting.insert(pid);
        double x;
        const std::vector<int>& c = kids.value(pid);
        if (c.empty()) x = nextX++;
        else {
            double a = 0, b = 0;
            for (size_t i = 0; i < c.size(); ++i) { double cx = place(c[i], depth + 1); if (i == 0) a = cx; b = cx; }
            x = (a + b) / 2;
        }
        xs[pid] = x;
        depthOf[pid] = depth;
        return x;
    };
    for (int r : roots) place(r, 0);
    int maxDepth = 0;
    for (int d : depthOf) maxDepth = std::max(maxDepth, d);
    std::vector<double> rowH(maxDepth + 1, kSysH), rowY(maxDepth + 2, 0);
    for (const Node& n : nodes_) if (!n.system) rowH[depthOf[n.pid]] = kNH;
    for (int d = 0; d <= maxDepth; ++d) rowY[d + 1] = rowY[d] + rowH[d] + kGapY;
    for (Node& n : nodes_) {
        int d = depthOf[n.pid];
        n.pos = QPointF(xs[n.pid] * (kNW + kGapX) + kNW / 2, rowY[d] + rowH[d] / 2);
        to_[n.pid] = n.pos;
    }
    QRectF b;
    for (const Node& n : nodes_) b |= nodeRect(n.pos, n.system);
    bounds_ = b.adjusted(-30, -36, 30, 20);
}

QRectF ProcessTreeView::nodeRect(const QPointF& c, bool system) const {
    double h = system ? kSysH : kNH;
    return QRectF(c.x() - kNW / 2, c.y() - h / 2, kNW, h);
}

QTransform ProcessTreeView::view() const {
    QTransform t;
    t.translate(pan_.x(), pan_.y());
    t.scale(zoom_, zoom_);
    return t;
}

void ProcessTreeView::fit() {
    userMoved_ = false;
    if (bounds_.isEmpty()) { zoom_ = 1; pan_ = QPointF(); update(); return; }
    double top = 26;   // legend row
    zoom_ = std::clamp(std::min(width() / bounds_.width(), (height() - top) / bounds_.height()), 0.55, 1.25);
    pan_ = QPointF(std::max(0.0, (width() - bounds_.width() * zoom_) / 2) - bounds_.left() * zoom_,
                   top + std::max(0.0, (height() - top - bounds_.height() * zoom_) / 2) - bounds_.top() * zoom_);
    update();
}

void ProcessTreeView::zoomBy(double f) {
    QPointF c(width() / 2.0, height() / 2.0);
    QPointF sc = view().inverted().map(c);
    zoom_ = std::clamp(zoom_ * f, 0.15, 4.0);
    pan_ = c - QPointF(sc.x() * zoom_, sc.y() * zoom_);
    userMoved_ = true;
    update();
}

void ProcessTreeView::resizeEvent(QResizeEvent*) { if (!userMoved_) fit(); }

void ProcessTreeView::wheelEvent(QWheelEvent* e) {
    double f = e->angleDelta().y() > 0 ? 1.15 : 1 / 1.15;
    QPointF c = e->position();
    QPointF sc = view().inverted().map(c);
    zoom_ = std::clamp(zoom_ * f, 0.15, 4.0);
    pan_ = c - QPointF(sc.x() * zoom_, sc.y() * zoom_);
    userMoved_ = true;
    update();
    e->accept();
}

int ProcessTreeView::hit(const QPoint& p) const {
    QPointF sp = view().inverted().map(QPointF(p));
    for (const Node& n : nodes_)
        if (nodeRect(n.pos, n.system).contains(sp)) return n.pid;
    return -1;
}

void ProcessTreeView::mousePressEvent(QMouseEvent* e) {
    dragFrom_ = e->pos();
    dragging_ = false;
}
void ProcessTreeView::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & Qt::LeftButton)) return;
    if (!dragging_ && (e->pos() - dragFrom_).manhattanLength() < 4) return;
    dragging_ = true;
    pan_ += QPointF(e->pos() - dragFrom_);
    dragFrom_ = e->pos();
    userMoved_ = true;
    setCursor(Qt::ClosedHandCursor);
    update();
}
void ProcessTreeView::mouseReleaseEvent(QMouseEvent* e) {
    unsetCursor();
    if (!dragging_) {
        int pid = hit(e->pos());
        if (pid > 0) { selected_ = pid; emit processClicked(pid); update(); }
    }
    dragging_ = false;
}
void ProcessTreeView::mouseDoubleClickEvent(QMouseEvent*) { fit(); }

static void arrow(QPainter& p, QPointF a, QPointF b, double head) {
    p.drawLine(a, b);
    QLineF l(b, a);
    double ang = std::atan2(-l.dy(), l.dx());
    QPointF p1 = b + QPointF(std::sin(ang + M_PI / 3) * head, std::cos(ang + M_PI / 3) * head);
    QPointF p2 = b + QPointF(std::sin(ang + M_PI - M_PI / 3) * head, std::cos(ang + M_PI - M_PI / 3) * head);
    QPolygonF tri;
    tri << b << p1 << p2;
    QBrush old = p.brush();
    p.setBrush(p.pen().color());
    QPen pen = p.pen();
    pen.setStyle(Qt::SolidLine);
    p.setPen(pen);
    p.drawPolygon(tri);
    p.setBrush(old);
}

void ProcessTreeView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    if (nodes_.empty()) {
        p.setPen(faint(this, 150));
        p.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap,
                   message_.isEmpty() ? "Load a sample or write a program, then press Run." : message_);
        return;
    }
    // legend (screen coordinates)
    {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        double x = 8;
        for (PState s : {PState::Running, PState::Ready, PState::Waiting, PState::Sleeping, PState::Zombie, PState::Reaped}) {
            p.setPen(Qt::NoPen);
            p.setBrush(sysStateColor(s));
            p.drawRoundedRect(QRectF(x, 8, 12, 12), 3, 3);
            p.setPen(ink(this));
            QString t = sysStateLabel(s);
            p.drawText(QPointF(x + 16, 18), t);
            x += 22 + p.fontMetrics().horizontalAdvance(t);
        }
        p.setPen(QPen(ink(this), 1.2));
        p.drawLine(QPointF(x + 4, 14), QPointF(x + 26, 14));
        p.drawText(QPointF(x + 30, 18), "parent");
        x += 36 + p.fontMetrics().horizontalAdvance("parent");
        p.setPen(QPen(faint(this, 170), 1.2, Qt::DashLine));
        p.drawLine(QPointF(x + 4, 14), QPointF(x + 26, 14));
        p.setPen(ink(this));
        p.drawText(QPointF(x + 30, 18), "original creator");
    }
    p.setTransform(view());
    double t = t_;
    auto posOf = [&](int pid) -> QPointF {
        QPointF a = from_.value(pid, to_.value(pid)), b = to_.value(pid);
        return a + (b - a) * t;
    };
    auto findN = [&](int pid) -> const Node* { for (const Node& n : nodes_) if (n.pid == pid) return &n; return nullptr; };
    // edges: current parent (solid) and creation ancestry (dashed)
    for (const Node& n : nodes_) {
        const Node* par = findN(n.ppid);
        QPointF c = posOf(n.pid);
        if (par) {
            QPointF a = posOf(par->pid) + QPointF(0, (par->system ? kSysH : kNH) / 2), b = c - QPointF(0, (n.system ? kSysH : kNH) / 2);
            QColor col = n.ghost ? faint(this, 70) : faint(this, 200);
            p.setPen(QPen(col, 1.6));
            arrow(p, a, b, 8);
        }
        if (n.orig != n.ppid) {
            const Node* o = findN(n.orig);
            if (o) {
                QPointF a = posOf(o->pid) + QPointF(kNW / 2 - 10, (o->system ? kSysH : kNH) / 2), b = c - QPointF(-kNW / 2 + 10, kNH / 2);
                bool fresh = std::find_if(reparentArrows_.begin(), reparentArrows_.end(), [&](auto& r) { return r.second == n.pid; }) != reparentArrows_.end();
                QColor col = fresh ? QColor("#3d8bd9") : faint(this, 120);
                p.setPen(QPen(col, fresh ? 2.2 : 1.2, Qt::DashLine));
                QPainterPath path(a);
                path.cubicTo(a + QPointF(60, 40), b + QPointF(60, -40), b);
                p.setBrush(Qt::NoBrush);
                p.drawPath(path);
                p.setFont(QFont(font().family(), std::max(6, font().pointSize() - 2)));
                p.drawText(path.pointAtPercent(0.5) + QPointF(4, 0), fresh ? "re-parented" : "created by");
            }
        }
    }
    // nodes
    for (const Node& n : nodes_) {
        QPointF c = posOf(n.pid);
        double sc = born_.contains(n.pid) ? 0.35 + 0.65 * t : 1.0;
        QRectF r = nodeRect(c, n.system);
        r = QRectF(c.x() - r.width() * sc / 2, c.y() - r.height() * sc / 2, r.width() * sc, r.height() * sc);
        QColor sc0 = sysStateColor(n.state);
        QColor fill = n.system ? palette().alternateBase().color() : sc0.lighter(n.ghost ? 175 : 150);
        if (n.ghost) fill.setAlpha(110);
        QPen pen(n.system ? faint(this, 150) : sc0.darker(115), n.pid == selected_ ? 3.2 : 1.6, n.ghost ? Qt::DashLine : Qt::SolidLine);
        p.setPen(pen);
        p.setBrush(fill);
        p.drawRoundedRect(r, 8, 8);
        if (n.pid == selected_) {
            p.setPen(QPen(palette().highlight().color(), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-4, -4, 4, 4), 10, 10);
        }
        if (sc < 0.7) continue;
        QColor text = n.system ? ink(this) : ui::darkInk();
        if (n.ghost) text.setAlpha(140);
        p.setPen(text);
        QFont f = font();
        f.setBold(true);
        p.setFont(f);
        QRectF tr = r.adjusted(6, 3, -6, -3);
        double lh = tr.height() / (n.system ? 2 : 4);
        if (n.system) {  // compact two-line node
            p.drawText(QRectF(tr.left(), tr.top(), tr.width(), lh), Qt::AlignCenter,
                       QFontMetrics(f).elidedText(n.title + "  " + n.sub, Qt::ElideRight, (int)tr.width()));
            f.setBold(false);
            f.setPointSizeF(f.pointSizeF() * 0.88);
            p.setFont(f);
            p.drawText(QRectF(tr.left(), tr.top() + lh, tr.width(), lh), Qt::AlignCenter, QFontMetrics(f).elidedText(n.state3, Qt::ElideRight, (int)tr.width()));
            continue;
        }
        p.drawText(QRectF(tr.left(), tr.top(), tr.width(), lh), Qt::AlignCenter, n.title + (n.ghost ? "  (reaped)" : ""));
        f.setBold(false);
        f.setPointSizeF(f.pointSizeF() * 0.88);
        p.setFont(f);
        QFontMetrics fm(f);
        p.drawText(QRectF(tr.left(), tr.top() + lh, tr.width(), lh), Qt::AlignCenter, fm.elidedText(n.sub, Qt::ElideRight, (int)tr.width()));
        p.drawText(QRectF(tr.left(), tr.top() + 2 * lh, tr.width(), lh), Qt::AlignCenter, fm.elidedText(n.state3, Qt::ElideRight, (int)tr.width()));
        if (!n.extra.isEmpty())
            p.drawText(QRectF(tr.left(), tr.top() + 3 * lh, tr.width(), lh), Qt::AlignCenter, fm.elidedText(n.extra, Qt::ElideRight, (int)tr.width()));
    }
    // event highlights of the shown step: a ring that pulses during the animation and a label
    QMap<int, int> stack;
    for (const Flash& fl : flashes_) {
        if (!findN(fl.pid)) continue;
        QPointF c = posOf(fl.pid);
        const Node* fn = findN(fl.pid);
        QRectF r = nodeRect(c, fn->system);
        double grow = 4 + 8 * (1 - t);
        QColor col = fl.color;
        col.setAlpha((int)(120 + 135 * (1 - t)));
        p.setPen(QPen(col, 3));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(-grow, -grow, grow, grow), 12, 12);
        int k = stack[fl.pid]++;
        QFont f = font();
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        QFontMetrics fm(f);
        QRectF lr(c.x() - fm.horizontalAdvance(fl.label) / 2.0 - 6, r.top() - 22 - k * 20, fm.horizontalAdvance(fl.label) + 12, 18);
        QColor bg = fl.color;
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(lr, 6, 6);
        p.setPen(ui::contrastRatio(bg, Qt::white) > 3.0 ? QColor(Qt::white) : ui::darkInk());
        p.drawText(lr, Qt::AlignCenter, fl.label);
    }
}

// =================================================================== timeline

SyscallTimeline::SyscallTimeline(QWidget* parent) : QWidget(parent) { setAccessibleName("Process state timeline"); }

void SyscallTimeline::setTrace(const SysLab* lab) {
    rows_.clear();
    times_.clear();
    steps_ = 0;
    pos_ = 0;
    if (lab) {
        steps_ = lab->length();
        QMap<int, int> idx;
        lab->replay([&](int k, const State& s) {
            times_.push_back(s.timeMs);
            for (const Proc& p : s.procs) {
                if (p.system) continue;
                if (!idx.contains(p.pid)) {
                    idx[p.pid] = (int)rows_.size();
                    rows_.push_back({p.pid, QString::fromStdString(p.name), std::vector<signed char>(steps_ + 1, -1)});
                }
                rows_[idx[p.pid]].st[k] = (signed char)p.state;
            }
        });
    }
    updateGeometry();
    resize(sizeHint());
    update();
}

void SyscallTimeline::setPosition(int pos) { pos_ = pos; update(); }

QSize SyscallTimeline::sizeHint() const {
    return {110 + (steps_ + 1) * 12 + 20, 34 + std::max(1, (int)rows_.size()) * 20};
}

void SyscallTimeline::paintEvent(QPaintEvent* e) {
    QPainter p(this);
    p.fillRect(rect(), palette().base());
    if (rows_.empty()) {
        p.setPen(faint(this, 150));
        p.drawText(rect(), Qt::AlignCenter, "No program processes yet");
        return;
    }
    const int lw = 110, cw = 12, rh = 20, top = 24;
    p.setPen(ink(this));
    p.drawText(QRect(4, 2, lw - 8, 18), Qt::AlignVCenter, "PID / step");
    int first = std::max(0, (e->rect().left() - lw) / cw - 1), last = std::min(steps_, (e->rect().right() - lw) / cw + 1);
    for (int k = first; k <= last; ++k)
        if (k % 5 == 0) p.drawText(QRect(lw + k * cw - 10, 2, 32, 18), Qt::AlignLeft | Qt::AlignVCenter, QString::number(k));
    for (size_t r = 0; r < rows_.size(); ++r) {
        int y = top + (int)r * rh;
        p.setPen(ink(this));
        p.drawText(QRect(4, y, lw - 8, rh), Qt::AlignVCenter, QString("%1 %2").arg(rows_[r].pid).arg(rows_[r].name));
        for (int k = first; k <= last; ++k) {
            signed char s = rows_[r].st[k];
            if (s < 0) continue;
            QColor c = sysStateColor((PState)s);
            if ((PState)s == PState::Reaped) c.setAlpha(60);
            p.fillRect(QRect(lw + k * cw, y + 3, cw, rh - 6), c);
        }
    }
    int x = lw + pos_ * cw + cw / 2;
    p.setPen(QPen(palette().highlight().color(), 2));
    p.drawLine(x, top - 4, x, top + (int)rows_.size() * rh);
}
