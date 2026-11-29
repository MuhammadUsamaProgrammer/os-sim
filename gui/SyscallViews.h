// SyscallViews.h - views of the System Call Laboratory (display only; the model is core/syslab.*).
//
//   SyscallEditor     editable C code editor: line numbers, syntax highlighting, the current
//                     instruction, one execution marker per process (coloured PID dots in the
//                     gutter) and the line of a compile error.
//   ProcessTreeView   animated process tree: nodes are processes coloured by state (with text
//                     labels), solid arrows = CURRENT parent, dashed arrows = creation ancestry
//                     after re-parenting; fork / exit / wait / exec / reap / re-parent events of the
//                     shown step are highlighted. Node positions are interpolated between two model
//                     snapshots (the animation only shows real state transitions). Zoom (wheel,
//                     buttons), pan (drag), fit (double-click); click selects a process.
//   SyscallTimeline   one row per program process, one column per step, coloured by state.
#pragma once
#include <QMap>
#include <QPlainTextEdit>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QVariantAnimation>
#include <QWidget>
#include <vector>
#include "syslab.h"

QColor sysStateColor(syslab::PState s);
QString sysStateLabel(syslab::PState s);

class SyscallHighlighter : public QSyntaxHighlighter {
public:
    explicit SyscallHighlighter(QTextDocument* doc);
protected:
    void highlightBlock(const QString& text) override;
};

class SyscallEditor : public QPlainTextEdit {
    Q_OBJECT
public:
    struct Marker { int line; int pid; QColor color; bool actor; QString tip; };
    explicit SyscallEditor(QWidget* parent = nullptr);
    void setMarkers(const std::vector<Marker>& m);
    void setErrorLine(int line);                 // 0 = none
    int errorLine() const { return errorLine_; }
    const std::vector<Marker>& markers() const { return markers_; }
    int gutterWidth() const;
    void paintGutter(QPaintEvent* e);
    QString gutterTip(int y) const;              // tooltip text for a gutter position
    QSize minimumSizeHint() const override;
protected:
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;        // re-highlight when the theme (palette) changes
private:
    void refreshSelections();
    QWidget* gutter_;
    std::vector<Marker> markers_;
    int errorLine_ = 0;
    SyscallHighlighter* hl_;
};

class ProcessTreeView : public QWidget {
    Q_OBJECT
public:
    explicit ProcessTreeView(QWidget* parent = nullptr);
    // Shows a state; with animate, node positions move from the previously shown state and the
    // step's events are highlighted. events = the events of the shown step.
    void setState(const syslab::State* s, const std::vector<syslab::Event>& events, bool animate, int animMs);
    void clear(const QString& message);
    void setSelected(int pid);
    int selected() const { return selected_; }
    void setShowReaped(bool on);
    void setShowSystem(bool on);
    void setArrangeByCreator(bool on);           // layout by creation ancestry instead of the current parent
    void zoomBy(double f);
    void fit();
    double zoom() const { return zoom_; }
    int nodeCount() const { return (int)nodes_.size(); }
    QPointF nodeCenter(int pid) const;           // scene position (for tests)
    QSize minimumSizeHint() const override { return {160, 120}; }
    QSize sizeHint() const override { return {520, 380}; }
signals:
    void processClicked(int pid);
protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
private:
    struct Node {
        int pid = 0, ppid = 0, orig = 0;
        bool system = false, ghost = false;
        syslab::PState state = syslab::PState::Ready;
        QString title, sub, state3, extra;
        QPointF pos;
    };
    void layout();
    QRectF nodeRect(const QPointF& c, bool system = false) const;
    int layoutParent(const Node& n, const QSet<int>& present) const;
    int hit(const QPoint& p) const;
    QTransform view() const;
    std::vector<Node> nodes_;
    QMap<int, QPointF> from_;                    // positions in the previous layout
    QMap<int, QPointF> to_;
    QSet<int> born_, gone_;
    struct Flash { int pid; QColor color; QString label; };
    std::vector<Flash> flashes_;
    std::vector<std::pair<int, int>> reparentArrows_;   // (old parent, child) of this step
    QVariantAnimation anim_;
    double t_ = 1.0;
    double zoom_ = 1.0;
    QPointF pan_;
    QPoint dragFrom_;
    bool dragging_ = false, userMoved_ = false;
    bool showReaped_ = true, showSystem_ = true, byCreator_ = false;
    QSet<int> systemPids_;
    int selected_ = -1;
    QString message_;
    QRectF bounds_;
    const syslab::State* last_ = nullptr;
};

class SyscallTimeline : public QWidget {
    Q_OBJECT
public:
    explicit SyscallTimeline(QWidget* parent = nullptr);
    void setTrace(const syslab::SysLab* lab);    // computes the rows (one linear replay)
    void setPosition(int pos);
    int rowCount() const { return (int)rows_.size(); }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {120, 60}; }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    struct Row { int pid; QString name; std::vector<signed char> st; };   // -1 = not existing
    std::vector<Row> rows_;
    std::vector<long long> times_;
    int steps_ = 0, pos_ = 0;
};
