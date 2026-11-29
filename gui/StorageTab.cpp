// StorageTab.cpp - Storage & Files: File Management, File Permissions, File Allocation and File
// Recovery (see StorageTab.h). The pages only display and forward user actions; every result comes
// from the VirtualFs engine (core/vfs.h) or from traces derived from it (core/fsanim.h).
#include "StorageTab.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include "ModuleKit.h"
#include "StorageViews.h"
#include "Style.h"
#include "Theme.h"

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s(const QString& t) { return t.toStdString(); }

// Every path of the filesystem, breadth first ("/" first).
QStringList allPaths(const VirtualFs& fs) {
    QStringList out;
    std::vector<std::pair<int, std::string>> todo = {{0, "/"}};
    for (size_t i = 0; i < todo.size(); ++i) {
        out << q(todo[i].second);
        const Inode* d = fs.inode(todo[i].first);
        if (!d || d->type != FileType::Directory) continue;
        for (auto& kv : d->entries) todo.push_back({kv.second, (todo[i].second == "/" ? "/" : todo[i].second + "/") + kv.first});
    }
    return out;
}

QString joinPath(const QString& dir, const QString& name) { return dir == "/" ? "/" + name : dir + "/" + name; }
QString parentOf(const QString& p) { int k = p.lastIndexOf('/'); return k <= 0 ? "/" : p.left(k); }
QString baseOf(const QString& p) { return p.mid(p.lastIndexOf('/') + 1); }

// A plain "label: value" row of a two-column table.
void putRow(QTableWidget* t, int r, const QString& a, const QString& b) {
    if (t->rowCount() <= r) t->setRowCount(r + 1);
    t->setItem(r, 0, new QTableWidgetItem(a));
    auto* v = new QTableWidgetItem(b);
    v->setToolTip(b);
    t->setItem(r, 1, v);
}

QTableWidget* propsTable() {
    auto* t = new QTableWidget(0, 2);
    t->horizontalHeader()->setVisible(false);
    t->verticalHeader()->setVisible(false);
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->setWordWrap(true);
    t->setMinimumHeight(60);
    return t;
}

QLabel* wrapLabel(const QString& t = QString()) {
    auto* l = new QLabel(t);
    l->setWordWrap(true);
    return l;
}
}

// ======================================================================= StorageArea

StorageArea::StorageArea(QWidget* parent) : QTabWidget(parent), fs_(64, 64, AllocStrategy::Indexed) {
    loadSampleFs(fs_);
    explorer_ = new ExplorerPage(this);
    access_ = new AccessPage(this);
    blocks_ = new BlockPage(this);
    recovery_ = new RecoveryPage(this);
    addTab(explorer_, "File Management");
    addTab(access_, "File Permissions");
    addTab(blocks_, "File Allocation");
    addTab(recovery_, "File Recovery");
    notifyChanged();
}

void StorageArea::notifyChanged() { emit changed(); }

void StorageArea::report(const FsResult& r, const QString& what) {
    emit logMessage(QString("Storage: %1 -> %2").arg(what, q(r.message)));
    emit changed();
}

bool StorageArea::newDisk(int blocks, int blockSize, AllocStrategy st, bool sample) {
    try {
        VirtualFs fresh(blocks, blockSize, st);
        if (sample) loadSampleFs(fresh);
        replaceFs(fresh, sample ? "virtual disk reset to the sample files" : "new empty virtual disk");
        return true;
    } catch (const std::exception& e) {
        ui::warn(this, e.what());
        return false;
    }
}

void StorageArea::replaceFs(const VirtualFs& fs, const QString& why) {
    fs_ = fs;
    explorer_->setCwd("/");
    emit logMessage("Storage: " + why);
    emit changed();
}

bool StorageArea::saveImage(const QString& path, QString* err) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) { if (err) *err = "Cannot write " + path + ": " + f.errorString(); return false; }
    f.write(QByteArray::fromStdString(fs_.saveImage()));
    return true;
}

bool StorageArea::loadImage(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) { if (err) *err = "Cannot read " + path + ": " + f.errorString(); return false; }
    if (f.size() > 4 * 1024 * 1024) { if (err) *err = "The image is larger than 4 MB: refused"; return false; }
    VirtualFs fs;
    std::string e;
    if (!VirtualFs::loadImage(f.readAll().toStdString(), fs, e)) { if (err) *err = "Invalid virtual disk image: " + q(e); return false; }
    replaceFs(fs, "loaded image " + path);
    return true;
}

QString StorageArea::reportText() const {
    DiskStats st = fs_.stats();
    QString t = QString("Shared virtual disk: %1 blocks x %2 bytes, %3 allocation; %4 free blocks; %5 files, %6 folders\n")
                    .arg(fs_.blockCount()).arg(fs_.blockSize()).arg(allocStrategyName(fs_.strategy())).arg(st.free).arg(st.files).arg(st.dirs);
    for (const QString& p : allPaths(fs_)) {
        FsResult r = fs_.resolve(s(p), false);
        if (!r.ok()) continue;
        const Inode* n = fs_.inode(r.value);
        t += QString("  %1 %2 %3:%4 %5 B\n").arg(q(VirtualFs::modeString(n->mode, n->type)), -10).arg(p)
                 .arg(q(fs_.userName(n->uid)), q(fs_.groupName(n->gid))).arg(n->size);
    }
    t += "File allocation (demonstration disk): " + q(blocks_->animation().result) + "\n";
    if (const RecoveryAnimation* a = recovery_->animation())
        t += QString("File recovery (%1): %2 of %3 bytes (%4 %%)\n").arg(recoveryScenarioName(a->scenario))
                 .arg(a->report.recoverableBytes).arg(a->report.totalBytes).arg(a->percent);
    return t;
}

QString StorageArea::csvSection() const {
    QString c = "## Storage and files\nstrategy,blocks,block_size,free,data,index,meta,largest_free_run,files,dirs,deleted_records\n";
    DiskStats st = fs_.stats();
    c += QString("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11\n").arg(allocStrategyName(fs_.strategy())).arg(fs_.blockCount()).arg(fs_.blockSize())
             .arg(st.free).arg(st.data).arg(st.index).arg(st.meta).arg(st.largestFreeRun).arg(st.files).arg(st.dirs).arg(fs_.deleted().size());
    return c;
}

// ======================================================================= File Management

ExplorerPage::ExplorerPage(StorageArea* area) : area_(area) {
    header_ = new ModuleHeader("File Management",
        "A simple file manager for the virtual disk: create, open, rename, copy, move and delete files and folders. "
        "Changes are highlighted. Everything lives in memory - your real files are never touched.");
    // ---- left: user and folder tree
    user_ = new QComboBox;
    user_->setToolTip("Operations are performed with this user's permissions");
    tree_ = new QTreeWidget;
    tree_->setHeaderHidden(true);
    tree_->setMinimumHeight(140);
    tree_->setAccessibleName("Folders");
    auto* cfgW = new QWidget;
    auto* cl = new QVBoxLayout(cfgW);
    cl->setContentsMargins(0, 0, 0, 0);
    auto* uf = new QFormLayout;
    uf->addRow("User:", user_);
    cl->addLayout(uf);
    cl->addWidget(new QLabel("<b>Folders</b>"));
    cl->addWidget(tree_, 1);

    // ---- centre: toolbar + file list
    QStringList ops = {"New File", "New Folder", "Open", "Rename", "Copy", "Move", "Delete"};
    auto* bar = new QGridLayout;                  // two rows of four: stays narrow in small windows
    std::vector<QPushButton*> btns;
    for (const QString& o : ops) {
        auto* b = new QPushButton(o);
        b->setAccessibleName(o);
        bar->addWidget(b, (int)btns.size() / 4, (int)btns.size() % 4);
        btns.push_back(b);
    }
    auto* more = new QToolButton;
    more->setText("More");
    more->setPopupMode(QToolButton::InstantPopup);
    more->setToolTip("Reset the disk, or save / load a disk image");
    auto* moreMenu = new QMenu(more);
    more->setMenu(moreMenu);
    more->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(more, 1, 3);
    for (int c = 0; c < 4; ++c) bar->setColumnStretch(c, 1);   // four equal columns
    crumb_ = new QLabel;
    crumb_->setTextFormat(Qt::RichText);
    list_ = new QListWidget;
    list_->setViewMode(QListView::IconMode);
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setWordWrap(true);
    list_->setGridSize(QSize(110, 78));
    list_->setIconSize(QSize(36, 36));
    list_->setSpacing(4);
    list_->setAccessibleName("Files");
    status_ = wrapLabel();
    auto* centerW = new QWidget;
    auto* cv = new QVBoxLayout(centerW);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->addLayout(bar);
    cv->addWidget(crumb_);
    cv->addWidget(list_, 1);
    cv->addWidget(status_);

    // ---- right: properties + preview
    props_ = propsTable();
    editor_ = new QPlainTextEdit;
    editor_->setPlaceholderText("Select a file to see its content");
    saveBtn_ = new QPushButton("Save");
    saveBtn_->setToolTip("Write the edited text into the selected file");
    auto* insW = new QWidget;
    auto* iv = new QVBoxLayout(insW);
    iv->setContentsMargins(0, 0, 0, 0);
    iv->addWidget(new QLabel("<b>Properties</b>"));
    iv->addWidget(props_, 2);
    iv->addWidget(new QLabel("<b>Content</b>"));
    iv->addWidget(editor_, 3);
    iv->addWidget(saveBtn_);

    assembleModule(this, header_, cfgW, titledBox("Files", centerW), titledBox("Selected item", insW), nullptr, nullptr, "File Management");

    fade_ = new QTimer(this);
    fade_->setInterval(80);
    connect(fade_, &QTimer::timeout, this, [this] {
        for (auto it = flash_.begin(); it != flash_.end();) { if (--it->second <= 0) it = flash_.erase(it); else ++it; }
        for (auto it = ghosts_.begin(); it != ghosts_.end();) { if (--it->second <= 0) it = ghosts_.erase(it); else ++it; }
        if (flash_.isEmpty() && ghosts_.isEmpty()) fade_->stop();
        refreshList();
    });

    // ---- connections
    connect(area_, &StorageArea::changed, this, [this] { refresh(); });
    connect(user_, &QComboBox::currentIndexChanged, this, [this] {
        if (updating_) return;
        setUser(user_->currentData().toInt());
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (!updating_ && it) setCwd(it->data(0, Qt::UserRole).toString());
    });
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (updating_ || !it || it->data(Qt::UserRole).toString().isEmpty()) return;
        selected_ = it->data(Qt::UserRole).toString();
        refreshDetails();
    });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        QString p = it->data(Qt::UserRole).toString();
        if (!p.isEmpty()) open(p);
    });
    auto ask = [this](const QString& title, const QString& label, const QString& def, bool* ok) {
        return QInputDialog::getText(this, title, label, QLineEdit::Normal, def, ok);
    };
    auto pickFolder = [this](const QString& title, bool* ok) {
        QStringList dirs;
        for (const QString& p : allPaths(area_->fs())) {
            FsResult r = area_->fs().resolve(s(p), false);
            if (r.ok() && area_->fs().inode(r.value)->type == FileType::Directory) dirs << p;
        }
        return QInputDialog::getItem(this, title, "Destination folder:", dirs, 0, false, ok);
    };
    auto needSel = [this] {
        if (selected_.isEmpty()) { status_->setText("Select a file or folder first."); return false; }
        return true;
    };
    connect(btns[0], &QPushButton::clicked, this, [=] { bool ok; QString n = ask("New File", "File name:", "new.txt", &ok); if (ok && !n.isEmpty()) newFile(n); });
    connect(btns[1], &QPushButton::clicked, this, [=] { bool ok; QString n = ask("New Folder", "Folder name:", "new-folder", &ok); if (ok && !n.isEmpty()) newFolder(n); });
    connect(btns[2], &QPushButton::clicked, this, [=] { if (needSel()) open(selected_); });
    connect(btns[3], &QPushButton::clicked, this, [=] {
        if (!needSel()) return;
        bool ok;
        QString n = ask("Rename", "New name:", baseOf(selected_), &ok);
        if (ok && !n.isEmpty()) rename(selected_, n);
    });
    connect(btns[4], &QPushButton::clicked, this, [=] { if (!needSel()) return; bool ok; QString d = pickFolder("Copy to", &ok); if (ok) copyTo(selected_, d); });
    connect(btns[5], &QPushButton::clicked, this, [=] { if (!needSel()) return; bool ok; QString d = pickFolder("Move to", &ok); if (ok) moveTo(selected_, d); });
    connect(btns[6], &QPushButton::clicked, this, [=] {
        if (!needSel()) return;
        if (!ui::selfTestMode() && QMessageBox::question(this, "Delete", QString("Delete %1?").arg(selected_)) != QMessageBox::Yes) return;
        remove(selected_);
    });
    connect(saveBtn_, &QPushButton::clicked, this, [this] { if (!selected_.isEmpty()) save(selected_, editor_->toPlainText()); });
    connect(moreMenu->addAction("Reset to the sample files..."), &QAction::triggered, this, [this] {
        if (QMessageBox::question(this, "Reset", "Replace the virtual disk with the sample files? Your virtual files are lost.") == QMessageBox::Yes)
            area_->newDisk(area_->fs().blockCount(), area_->fs().blockSize(), area_->fs().strategy(), true);
    });
    connect(moreMenu->addAction("Save disk image..."), &QAction::triggered, this, [this] {
        QString f = QFileDialog::getSaveFileName(this, "Save virtual disk image", "virtual_disk.osvfs", "OS-Sim virtual disk (*.osvfs)");
        QString err;
        if (!f.isEmpty() && !area_->saveImage(f, &err)) ui::warn(this, err);
    });
    connect(moreMenu->addAction("Load disk image..."), &QAction::triggered, this, [this] {
        QString f = QFileDialog::getOpenFileName(this, "Load virtual disk image", QString(), "OS-Sim virtual disk (*.osvfs);;All files (*)");
        QString err;
        if (!f.isEmpty() && !area_->loadImage(f, &err)) ui::warn(this, err);
    });
}

QString ExplorerPage::full(const QString& p) const { return p.startsWith('/') ? p : joinPath(cwd_, p); }

void ExplorerPage::refresh() {
    updating_ = true;
    const VirtualFs& fs = area_->fs();
    user_->clear();
    for (const VUser& u : fs.users()) user_->addItem(QString("%1%2").arg(q(u.name), u.uid == 0 ? " (administrator)" : ""), u.uid);
    user_->setCurrentIndex(std::max(0, user_->findData(fs.currentUser())));
    if (!fs.resolve(s(cwd_)).ok()) cwd_ = "/";
    updating_ = false;
    refreshTree();
    refreshList();
    refreshDetails();
}

void ExplorerPage::refreshTree() {
    updating_ = true;
    const VirtualFs& fs = area_->fs();
    tree_->clear();
    QIcon dirIcon = style()->standardIcon(QStyle::SP_DirIcon);
    std::function<QTreeWidgetItem*(int, const QString&, const QString&)> add = [&](int id, const QString& name, const QString& path) {
        auto* it = new QTreeWidgetItem({name});
        it->setIcon(0, dirIcon);
        it->setData(0, Qt::UserRole, path);
        if (flash_.contains(path)) { QColor c = flash_[path].first; c.setAlpha(120); it->setBackground(0, c); }
        const Inode* d = fs.inode(id);
        if (d)
            for (auto& [n, child] : d->entries) {
                const Inode* c = fs.inode(child);
                if (c && c->type == FileType::Directory) it->addChild(add(child, q(n), joinPath(path, q(n))));
            }
        return it;
    };
    QTreeWidgetItem* root = add(0, "/", "/");
    tree_->addTopLevelItem(root);
    tree_->expandAll();
    QTreeWidgetItemIterator it(tree_);
    while (*it) { if ((*it)->data(0, Qt::UserRole).toString() == cwd_) tree_->setCurrentItem(*it); ++it; }
    updating_ = false;
}

void ExplorerPage::refreshList() {
    updating_ = true;
    const VirtualFs& fs = area_->fs();
    list_->clear();
    QStringList parts = cwd_.split('/', Qt::SkipEmptyParts);
    crumb_->setText("<b>Location:</b> / " + parts.join(" / "));
    FsResult r = fs.resolve(s(cwd_));
    const Inode* d = r.ok() ? fs.inode(r.value) : nullptr;
    struct E { QString name; const Inode* n; };
    std::vector<E> dirs, files;
    if (d)
        for (auto& [n, child] : d->entries) {
            const Inode* c = fs.inode(child);
            if (!c) continue;
            (c->type == FileType::Directory ? dirs : files).push_back({q(n), c});
        }
    auto addItem = [&](const QString& name, const Inode* n) {
        QString path = joinPath(cwd_, name);
        QStyle::StandardPixmap pm = n->type == FileType::Directory ? QStyle::SP_DirIcon : n->type == FileType::Symlink ? QStyle::SP_FileLinkIcon : QStyle::SP_FileIcon;
        auto* it = new QListWidgetItem(style()->standardIcon(pm), name);
        it->setData(Qt::UserRole, path);
        it->setToolTip(QString("%1\n%2, %3 bytes, %4").arg(path, n->type == FileType::Directory ? "folder" : fileTypeName(n->type))
                           .arg(n->size).arg(q(VirtualFs::modeString(n->mode, n->type))));
        if (flash_.contains(path)) {
            QColor c = flash_[path].first;
            c.setAlpha(60 + 12 * flash_[path].second);
            it->setBackground(c);
            it->setForeground(ui::darkInk());
        }
        list_->addItem(it);
        if (path == selected_) list_->setCurrentItem(it);
    };
    for (const E& e : dirs) addItem(e.name, e.n);
    for (const E& e : files) addItem(e.name, e.n);
    // deleted / moved items fade out (struck out)
    for (auto it = ghosts_.begin(); it != ghosts_.end(); ++it) {
        if (parentOf(it.key()) != cwd_) continue;
        bool moved = it->first != ui::semError();
        auto* g = new QListWidgetItem(style()->standardIcon(moved ? QStyle::SP_ArrowForward : QStyle::SP_TrashIcon), baseOf(it.key()));
        QFont f = g->font();
        f.setStrikeOut(true);
        g->setFont(f);
        QColor c = it->first;
        c.setAlpha(40 + 12 * it->second);
        g->setBackground(c);
        g->setForeground(ui::darkInk());
        g->setFlags(Qt::ItemIsEnabled);
        list_->addItem(g);
    }
    if (list_->count() == 0) status_->setText(status_->text().isEmpty() ? "This folder is empty." : status_->text());
    updating_ = false;
}

int ExplorerPage::itemCount() const {
    int n = 0;
    for (int i = 0; i < list_->count(); ++i) if (!list_->item(i)->data(Qt::UserRole).toString().isEmpty()) ++n;
    return n;
}

void ExplorerPage::refreshDetails() {
    props_->setRowCount(0);
    editor_->clear();
    editor_->setPlaceholderText("Select a file to see its content");
    saveBtn_->setEnabled(false);
    const VirtualFs& fs = area_->fs();
    if (selected_.isEmpty()) return;
    FsResult r = fs.resolve(s(selected_), false);
    if (!r.ok()) { selected_.clear(); return; }
    const Inode* n = fs.inode(r.value);
    int k = 0;
    putRow(props_, k++, "Name", baseOf(selected_));
    putRow(props_, k++, "Type", n->type == FileType::Directory ? "Folder" : n->type == FileType::Symlink ? "Shortcut (symbolic link) to " + q(n->target) : "File");
    putRow(props_, k++, "Size", n->type == FileType::Directory ? QString("%1 item(s)").arg(n->entries.size()) : QString("%1 bytes").arg(n->size));
    putRow(props_, k++, "Location", parentOf(selected_));
    putRow(props_, k++, "Permissions", QString("%1  (owner %2, group %3)").arg(q(VirtualFs::modeString(n->mode, n->type)), q(fs.userName(n->uid)), q(fs.groupName(n->gid))));
    props_->resizeRowsToContents();
    if (n->type == FileType::Regular) {
        FsResult c = area_->fs().readFile(s(selected_));
        if (c.ok()) { editor_->setPlainText(q(c.data)); saveBtn_->setEnabled(true); }
        else editor_->setPlaceholderText("Cannot read this file as " + q(fs.userName(fs.currentUser())) + ": " + q(c.message));
    } else editor_->setPlaceholderText(n->type == FileType::Directory ? "A folder - double-click it (or Open) to enter it." : "A shortcut.");
}

void ExplorerPage::flash(const QString& name, const QColor& c, const QString& change) {
    flash_[name] = {c, 14};
    lastChange_ = change;
    fade_->start();
}

// Shows the result of an operation (green / red status) and logs it.
void ExplorerPage::after(const FsResult& r, const QString& what) {
    QColor c = r.ok() ? ui::semRunning() : ui::semError();
    QString msg = r.ok() ? what : what + " failed: " + q(r.message);
    status_->setText(QString("<span style='color:%1'><b>%2</b></span>").arg(c.darker(120).name(), msg.toHtmlEscaped()));
    area_->report(r, what);
}

void ExplorerPage::setCwd(const QString& dir) {
    FsResult r = area_->fs().resolve(s(dir));
    if (!r.ok() || area_->fs().inode(r.value)->type != FileType::Directory) {
        status_->setText("Cannot open " + dir + ": " + q(r.message));
        return;
    }
    cwd_ = dir;
    selected_.clear();
    status_->clear();
    refreshTree();
    refreshList();
    refreshDetails();
}

void ExplorerPage::select(const QString& path) {
    selected_ = full(path);
    refreshList();
    refreshDetails();
}

void ExplorerPage::setUser(int uid) {
    area_->fs().setCurrentUser(uid);
    area_->notifyChanged();
}

FsResult ExplorerPage::newFile(const QString& name, const QString& content) {
    QString p = full(name);
    FsResult r = area_->fs().create(s(p), 0644, s(content));
    if (r.ok()) { selected_ = p; flash(p, ui::semRunning(), "created:" + baseOf(p)); }
    after(r, "New file " + p);
    return r;
}

FsResult ExplorerPage::newFolder(const QString& name) {
    QString p = full(name);
    FsResult r = area_->fs().mkdir(s(p), 0755);
    if (r.ok()) { selected_ = p; flash(p, ui::semRunning(), "folder:" + baseOf(p)); }
    after(r, "New folder " + p);
    return r;
}

FsResult ExplorerPage::open(const QString& path) {
    QString p = full(path);
    FsResult r = area_->fs().resolve(s(p));
    if (r.ok() && area_->fs().inode(r.value)->type == FileType::Directory) {
        setCwd(p);
        return r;
    }
    r = area_->fs().readFile(s(p));
    selected_ = p;
    if (r.ok()) flash(p, ui::semReady(), "opened:" + baseOf(p));
    after(r, "Open " + p);
    return r;
}

FsResult ExplorerPage::rename(const QString& path, const QString& newName) {
    QString from = full(path), to = joinPath(parentOf(from), newName);
    FsResult r = area_->fs().rename(s(from), s(to));
    if (r.ok()) { selected_ = to; flash(to, QColor("#edc948"), "renamed:" + newName); }
    after(r, "Rename " + from + " to " + newName);
    return r;
}

FsResult ExplorerPage::copyTo(const QString& path, const QString& folder) {
    QString from = full(path), to = joinPath(folder, baseOf(from));
    if (parentOf(from) == folder) {                       // same folder: a new, unused name
        to = joinPath(folder, "copy-of-" + baseOf(from));
        for (int k = 2; area_->fs().resolve(s(to), false).ok() && k < 100; ++k) to = joinPath(folder, QString("copy%1-of-").arg(k) + baseOf(from));
    }
    FsResult r = area_->fs().copy(s(from), s(to));
    if (r.ok()) flash(to, ui::semReady(), "copied:" + to);
    after(r, "Copy " + from + " to " + folder);
    return r;
}

FsResult ExplorerPage::moveTo(const QString& path, const QString& folder) {
    QString from = full(path), to = joinPath(folder, baseOf(from));
    FsResult r = area_->fs().rename(s(from), s(to));
    if (r.ok()) {
        ghosts_[from] = {ui::semWaiting(), 14};
        flash(to, ui::semReady(), "moved:" + to);
        if (selected_ == from) selected_.clear();
    }
    after(r, "Move " + from + " to " + folder);
    return r;
}

FsResult ExplorerPage::remove(const QString& path) {
    QString p = full(path);
    FsResult t = area_->fs().resolve(s(p), false);
    bool dir = t.ok() && area_->fs().inode(t.value)->type == FileType::Directory;
    FsResult r = dir ? area_->fs().rmdir(s(p)) : area_->fs().unlink(s(p));
    if (r.ok()) {
        ghosts_[p] = {ui::semError(), 14};
        lastChange_ = "deleted:" + baseOf(p);
        fade_->start();
        if (selected_ == p) selected_.clear();
    }
    after(r, "Delete " + p);
    return r;
}

FsResult ExplorerPage::save(const QString& path, const QString& text) {
    QString p = full(path);
    FsResult r = area_->fs().writeFile(s(p), s(text));
    if (r.ok()) flash(p, ui::semRunning(), "saved:" + baseOf(p));
    after(r, "Save " + p);
    return r;
}

QString ExplorerPage::preview() const { return editor_->toPlainText(); }

// ======================================================================= File Permissions

AccessPage::AccessPage(StorageArea* area) : area_(area) {
    header_ = new ModuleHeader("File Permissions",
        "Tick Read, Write and Execute for the owner, the group and everybody else, then see who may access the file. "
        "Exactly one class applies to a user: owner first, then group, then others. Folders on the way must allow entering (x).");
    file_ = new QComboBox;
    file_->setToolTip("A file or folder of the virtual disk");
    cls_ = new QComboBox;
    cls_->addItems({"Owner", "Group member", "Other user"});
    cls_->setToolTip("Which kind of user tries to access the file");
    auto* grid = new QGridLayout;
    QStringList cols = {"Read", "Write", "Execute"};
    for (int c = 0; c < 3; ++c) { auto* h = new QLabel("<b>" + cols[c] + "</b>"); h->setAlignment(Qt::AlignCenter); grid->addWidget(h, 0, c + 1); }
    for (int r = 0; r < 3; ++r) {
        rowLabel_[r] = new QLabel;
        rowLabel_[r]->setMargin(4);
        grid->addWidget(rowLabel_[r], r + 1, 0);
        for (int c = 0; c < 3; ++c) {
            bits_[r * 3 + c] = new QCheckBox;
            bits_[r * 3 + c]->setAccessibleName(QString("%1 %2").arg(QStringList{"Owner", "Group", "Others"}[r], cols[c]));
            grid->addWidget(bits_[r * 3 + c], r + 1, c + 1, Qt::AlignCenter);
        }
    }
    sym_ = new QLabel;
    oct_ = new QLabel;
    QFont big = font();
    big.setPointSizeF(big.pointSizeF() * 1.5);
    big.setBold(true);
    big.setFamily("Monospace");
    sym_->setFont(big);
    oct_->setFont(big);
    auto* cfgW = new QWidget;
    auto* cv = new QVBoxLayout(cfgW);
    cv->setContentsMargins(0, 0, 0, 0);
    auto* ff = new QFormLayout;
    ff->addRow("File:", file_);
    cv->addLayout(ff);
    cv->addWidget(new QLabel("<b>Permission bits</b>"));
    cv->addLayout(grid);
    auto* modes = new QFormLayout;
    modes->addRow("Symbolic:", sym_);
    modes->addRow("Octal:", oct_);
    cv->addLayout(modes);
    auto* cf = new QFormLayout;
    cf->addRow("Check access as:", cls_);
    cv->addLayout(cf);
    cv->addStretch(1);

    who_ = wrapLabel();
    who_->setTextFormat(Qt::RichText);
    auto* res = new QHBoxLayout;
    for (int i = 0; i < 3; ++i) {
        result_[i] = new QLabel;
        result_[i]->setAlignment(Qt::AlignCenter);
        result_[i]->setMinimumHeight(fontMetrics().height() * 4);
        result_[i]->setMinimumWidth(fontMetrics().averageCharWidth() * 10);
        result_[i]->setTextFormat(Qt::RichText);
        res->addWidget(result_[i], 1);
    }
    explain_ = wrapLabel();
    explain_->setTextFormat(Qt::RichText);
    auto* centerW = new QWidget;
    auto* ccl = new QVBoxLayout(centerW);
    ccl->addWidget(who_);
    ccl->addLayout(res);
    ccl->addWidget(explain_);
    ccl->addStretch(1);
    assembleModule(this, header_, cfgW, titledBox("Access result", centerW), nullptr, nullptr, nullptr, "File Permissions");

    pulse_ = new QTimer(this);
    pulse_->setInterval(90);
    connect(pulse_, &QTimer::timeout, this, [this] { if (--pulseTicks_ <= 0) pulse_->stop(); evaluate(); });
    connect(area_, &StorageArea::changed, this, [this] { refresh(); });
    connect(file_, &QComboBox::currentIndexChanged, this, [this] { if (!updating_) setPath(file_->currentText()); });
    connect(cls_, &QComboBox::currentIndexChanged, this, [this] { if (!updating_) { pulseTicks_ = 6; pulse_->start(); evaluate(); } });
    for (QCheckBox* b : bits_)
        connect(b, &QCheckBox::toggled, this, [this] {
            if (updating_) return;
            int m = 0;
            for (int i = 0; i < 9; ++i) if (bits_[i]->isChecked()) m |= 1 << (8 - i);
            setMode(m);
        });
    path_ = "/home/alice/todo.txt";
}

void AccessPage::refresh() {
    updating_ = true;
    const VirtualFs& fs = area_->fs();
    file_->clear();
    for (const QString& p : allPaths(fs)) {
        if (p == "/") continue;
        FsResult r = fs.resolve(s(p), false);
        if (r.ok() && fs.inode(r.value)->type != FileType::Symlink) file_->addItem(p);
    }
    if (file_->findText(path_) < 0) path_ = file_->count() ? file_->itemText(0) : QString();
    file_->setCurrentText(path_);
    updating_ = false;
    evaluate();
}

bool AccessPage::setPath(const QString& p) {
    if (!area_->fs().resolveAs(0, s(p), false).ok()) return false;
    path_ = p;
    updating_ = true;
    file_->setCurrentText(p);
    updating_ = false;
    pulseTicks_ = 6;
    pulse_->start();
    evaluate();
    return true;
}

int AccessPage::mode() const {
    FsResult r = area_->fs().resolveAs(0, s(path_), false);
    return r.ok() ? area_->fs().inode(r.value)->mode & 0777 : 0;
}

// chmod as the file's owner (the owner may always change the bits).
bool AccessPage::setMode(int m) {
    VirtualFs& fs = area_->fs();
    FsResult t = fs.resolveAs(0, s(path_), false);
    if (!t.ok()) return false;
    int keep = fs.currentUser();
    fs.setCurrentUser(fs.inode(t.value)->uid);
    FsResult r = fs.chmod(s(path_), m & 0777);
    fs.setCurrentUser(keep);
    pulseTicks_ = 6;
    pulse_->start();
    area_->report(r, QString("Permissions of %1 set to %2").arg(path_, QString::number(m & 0777, 8)));
    return r.ok();
}

QString AccessPage::symbolic() const { return q(VirtualFs::modeString(mode())).right(9); }
QString AccessPage::octal() const { return QString("%1").arg(mode(), 3, 8, QChar('0')); }
void AccessPage::setUserClass(int c) { cls_->setCurrentIndex(std::clamp(c, 0, 2)); }
int AccessPage::userClass() const { return cls_->currentIndex(); }
QString AccessPage::userName() const { return uid_ >= 0 ? q(area_->fs().userName(uid_)) : QString(); }
bool AccessPage::allowed(char op) const { return ok_[op == 'r' ? 0 : op == 'w' ? 1 : 2]; }
QString AccessPage::explanation() const { return explain_->text(); }

// Chooses the representative user of the class and evaluates r / w / x with the engine's rules.
void AccessPage::evaluate() {
    const VirtualFs& fs = area_->fs();
    FsResult t = fs.resolveAs(0, s(path_), false);
    for (bool& b : ok_) b = false;
    if (!t.ok()) { who_->setText("Choose a file."); return; }
    const Inode* n = fs.inode(t.value);
    QString owner = q(fs.userName(n->uid)), group = q(fs.groupName(n->gid));
    updating_ = true;
    for (int i = 0; i < 9; ++i) bits_[i]->setChecked(n->mode & (1 << (8 - i)));
    updating_ = false;
    rowLabel_[0]->setText(QString("Owner (%1)").arg(owner));
    rowLabel_[1]->setText(QString("Group (%1)").arg(group));
    rowLabel_[2]->setText("Others");
    sym_->setText(symbolic());
    oct_->setText(octal());
    // representative user of the selected class (never root: root bypasses the bits)
    int c = cls_->currentIndex();
    uid_ = -1;
    if (c == 0) uid_ = n->uid;
    for (const VUser& u : fs.users()) {
        if (uid_ >= 0 || u.uid == 0 || u.uid == n->uid) continue;
        bool member = fs.inGroup(u.uid, n->gid);
        if ((c == 1 && member) || (c == 2 && !member)) uid_ = u.uid;
    }
    QColor hl = palette().highlight().color();
    int applies = uid_ < 0 ? -1 : (uid_ == n->uid ? 0 : fs.inGroup(uid_, n->gid) ? 1 : 2);
    int pulseA = pulseTicks_ > 0 ? 70 + 20 * (pulseTicks_ % 2) : 60;
    for (int r = 0; r < 3; ++r)
        rowLabel_[r]->setStyleSheet(r == applies ? QString("background: rgba(%1,%2,%3,%4); border-radius: 4px; font-weight: bold;")
                                                      .arg(hl.red()).arg(hl.green()).arg(hl.blue()).arg(pulseA) : QString());
    QStringList names = {"Read", "Write", "Execute"};
    if (uid_ < 0) {
        who_->setText(QString("Nobody except the owner %1 is in group <b>%2</b>, so there is no group member to check.").arg(owner, group));
        for (int i = 0; i < 3; ++i) {
            result_[i]->setStyleSheet("border: 1px solid gray; border-radius: 6px;");
            result_[i]->setText(QString("<b>%1</b><br>-").arg(names[i]));
        }
        explain_->clear();
        return;
    }
    QString who = q(fs.userName(uid_));
    QString cls = q(fs.accessClass(uid_, *n));
    QString reason = cls == "owner" ? QString("%1 owns the file").arg(who)
                   : cls == "group" ? QString("%1 is not the owner but belongs to group %2").arg(who, group)
                                    : QString("%1 is neither the owner (%2) nor in group %3").arg(who, owner, group);
    QString clsName = cls == "owner" ? "Owner" : cls == "group" ? "Group" : "Others";
    who_->setText(QString("Checking as <b>%1</b>: %2, so the <b>%3</b> bits apply.").arg(who, reason, clsName));
    QStringList notes;
    const char ops[3][8] = {"read", "write", "execute"};
    for (int i = 0; i < 3; ++i) {
        FsResult r = fs.checkAccess(uid_, s(path_), ops[i]);
        ok_[i] = r.ok();
        int bit = (n->mode >> (applies == 0 ? 6 : applies == 1 ? 3 : 0)) & (4 >> i);
        QColor bg = ok_[i] ? ui::lightGreen() : ui::lightRed();
        int border = pulseTicks_ > 0 && pulseTicks_ % 2 ? 3 : 1;
        result_[i]->setStyleSheet(QString("background:%1; color:%2; border:%3px solid %4; border-radius:6px;")
                                      .arg(bg.name(), ui::darkInk().name()).arg(border).arg((ok_[i] ? ui::semRunning() : ui::semError()).name()));
        result_[i]->setText(QString("<b>%1</b><br><span style='font-size:large'>%2</span>").arg(names[i], ok_[i] ? "&#10004; Allowed" : "&#10008; Denied"));
        if (bit && !ok_[i]) notes << QString("%1 is denied although the %2 bit is set: %3").arg(names[i], clsName, q(r.message).toHtmlEscaped());
    }
    QString dirNote = n->type == FileType::Directory ? "For a folder: Read = list its names, Write = add or remove names (with Execute), Execute = enter it. " : "";
    explain_->setText(dirNote + (notes.isEmpty() ? QString("Each result follows from the %1 bits alone.").arg(clsName) : notes.join("<br>")));
}

// ======================================================================= File Allocation

BlockPage::BlockPage(StorageArea* area) : area_(area) {
    header_ = new ModuleHeader("File Allocation",
        "How a file gets disk blocks. Contiguous needs consecutive free blocks, Linked chains any free blocks with pointers, "
        "Indexed lists the blocks in an index block. Shown on a small demonstration disk (separate from your files).");
    algo_ = new QComboBox;
    for (AllocStrategy st : {AllocStrategy::Contiguous, AllocStrategy::Linked, AllocStrategy::Indexed})
        algo_->addItem(QString("%1 Allocation").arg(allocStrategyName(st)), (int)st);
    size_ = new QSpinBox;
    size_->setRange(1, 16);
    size_->setValue(3);
    size_->setSuffix(" blocks");
    size_->setToolTip("How many data blocks the new file needs (one block holds 64 bytes)");
    auto* cmpBtn = new QPushButton("Compare Algorithms");
    cmpBtn->setToolTip("Allocate the same file with all three algorithms and compare the results");
    auto* cfgW = new QWidget;
    auto* cv = new QVBoxLayout(cfgW);
    cv->setContentsMargins(0, 0, 0, 0);
    auto* f = new QFormLayout;
    f->addRow("Algorithm:", algo_);
    f->addRow("File size:", size_);
    cv->addLayout(f);
    cv->addWidget(cmpBtn);
    cv->addWidget(wrapLabel("<i>Demonstration disk: 32 blocks; blocks 0-3 hold metadata, files A, C, E, G and I are already stored "
                            "and the free space is split into runs of 2, 3, 4 and 2 blocks.</i>"));
    cv->addStretch(1);
    step_ = wrapLabel();
    step_->setTextFormat(Qt::RichText);
    step_->setMinimumHeight(fontMetrics().height() * 2 + 6);
    view_ = new BlockAnimView;
    view_->setLegend({Cell::Meta, Cell::Used, Cell::Free, Cell::Scan, Cell::Candidate, Cell::Allocated, Cell::Index, Cell::Failed});
    auto* centerW = new QWidget;
    auto* ccl = new QVBoxLayout(centerW);
    ccl->setContentsMargins(0, 0, 0, 0);
    ccl->addWidget(step_);
    ccl->addWidget(view_, 1);
    auto* insW = new QWidget;
    auto* ig = new QFormLayout(insW);
    QStringList names = {"Required blocks:", "Allocated blocks:", "Free blocks:", "Result:"};
    for (int i = 0; i < 4; ++i) { stats_[i] = wrapLabel(); ig->addRow(names[i], stats_[i]); }
    compare_ = wrapLabel();
    compare_->setTextFormat(Qt::RichText);
    ig->addRow(compare_);
    bar_ = new PlaybackBar;
    bar_->setStopVisible(false);
    assembleModule(this, header_, cfgW, titledBox("Disk blocks", centerW), titledBox("Result", insW), bar_, nullptr, "File Allocation");

    connect(algo_, &QComboBox::currentIndexChanged, this, [this] { if (!updating_) rebuild(); });
    connect(size_, &QSpinBox::valueChanged, this, [this] { if (!updating_) rebuild(); });
    connect(cmpBtn, &QPushButton::clicked, this, [this] { compare(); });
    connect(bar_, &PlaybackBar::positionChanged, this, [this](int p, bool fwd) { show(p, fwd); });
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { rebuild(); });
    rebuild();
}

void BlockPage::setAlgorithm(AllocStrategy st) { algo_->setCurrentIndex(algo_->findData((int)st)); }
AllocStrategy BlockPage::algorithm() const { return (AllocStrategy)algo_->currentData().toInt(); }
void BlockPage::setBlocks(int n) { size_->setValue(n); }
int BlockPage::blocks() const { return size_->value(); }

bool BlockPage::rebuild() {
    bar_->pause();
    anim_ = animateAllocation(algorithm(), size_->value());
    compare_->clear();
    shown_ = -1;
    bar_->setLength((int)anim_.steps.size() - 1);
    bar_->setPosition(0);
    header_->setStatus(QString("%1 allocation of %2 block(s): press Run").arg(allocStrategyName(anim_.strategy)).arg(anim_.required));
    return true;
}

void BlockPage::show(int pos, bool forward) {
    if (pos < 0 || pos >= (int)anim_.steps.size()) return;
    view_->setStep(&anim_.steps[pos], forward && pos == shown_ + 1, bar_->animMs());
    shown_ = pos;
    step_->setText(QString("<b>Step %1 / %2:</b> %3").arg(pos).arg(anim_.steps.size() - 1).arg(q(anim_.steps[pos].text).toHtmlEscaped()));
    bool end = pos == (int)anim_.steps.size() - 1;
    stats_[0]->setText(QString::number(anim_.required) + (anim_.strategy == AllocStrategy::Indexed ? " data + 1 index" : ""));
    stats_[1]->setText(end ? QString::number(anim_.allocatedBlocks) : "-");
    stats_[2]->setText(QString::number(end ? anim_.freeAfter : anim_.freeBefore));
    stats_[3]->setText(end ? QString("<b style='color:%1'>%2</b>").arg((anim_.ok ? ui::semRunning() : ui::semError()).darker(120).name(),
                                                                         anim_.ok ? "Success" : "Failed") : "running...");
    stats_[3]->setTextFormat(Qt::RichText);
    if (end) header_->setStatus(q(anim_.result), anim_.ok ? QColor() : ui::semError());
}

QString BlockPage::stepText() const { return step_->text(); }

std::vector<AllocAnimation> BlockPage::compare() {
    std::vector<AllocAnimation> v;
    QString t = QString("<b>Comparison for %1 block(s):</b><br>").arg(size_->value());
    for (AllocStrategy st : {AllocStrategy::Contiguous, AllocStrategy::Linked, AllocStrategy::Indexed}) {
        v.push_back(animateAllocation(st, size_->value()));
        const AllocAnimation& a = v.back();
        t += QString("%1: <b style='color:%2'>%3</b>%4<br>").arg(allocStrategyName(st))
                 .arg((a.ok ? ui::semRunning() : ui::semError()).darker(120).name(), a.ok ? "fits" : "fails")
                 .arg(a.ok ? QString(", %1 block(s) used, %2 free left").arg(a.allocatedBlocks).arg(a.freeAfter) : QString(" (not enough suitable free space)"));
    }
    compare_->setText(t);
    area_->logMessage("Storage: compared contiguous / linked / indexed allocation for " + QString::number(size_->value()) + " block(s)");
    return v;
}

QString BlockPage::comparisonText() const { return compare_->text(); }

// ======================================================================= File Recovery

RecoveryPage::RecoveryPage(StorageArea* area) : area_(area) {
    header_ = new ModuleHeader("File Recovery",
        "What happens to a deleted file: its blocks become free but keep the old bytes until another file reuses them. "
        "Choose a scenario and press Run. Shown on a separate simulation disk - your files are not changed.");
    scen_ = new QButtonGroup(this);
    auto* cfgW = new QWidget;
    auto* cv = new QVBoxLayout(cfgW);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->addWidget(new QLabel("<b>Scenario</b>"));
    for (RecoveryScenario sc : {RecoveryScenario::FullyRecoverable, RecoveryScenario::PartiallyRecoverable, RecoveryScenario::Unrecoverable}) {
        auto* b = new QPushButton(recoveryScenarioName(sc));
        b->setCheckable(true);
        b->setMinimumHeight(fontMetrics().height() * 2);
        scen_->addButton(b, (int)sc);
        cv->addWidget(b);
    }
    explain_ = wrapLabel();
    explain_->setTextFormat(Qt::RichText);
    cv->addWidget(explain_);
    cv->addStretch(1);
    step_ = wrapLabel();
    step_->setTextFormat(Qt::RichText);
    step_->setMinimumHeight(fontMetrics().height() * 2 + 6);
    view_ = new BlockAnimView;
    view_->setLegend({Cell::Original, Cell::Deleted, Cell::Recovered, Cell::Overwritten, Cell::Used, Cell::Free, Cell::Meta});
    auto* centerW = new QWidget;
    auto* ccl = new QVBoxLayout(centerW);
    ccl->setContentsMargins(0, 0, 0, 0);
    ccl->addWidget(step_);
    ccl->addWidget(view_, 1);
    auto* insW = new QWidget;
    auto* il = new QVBoxLayout(insW);
    il->setContentsMargins(0, 0, 0, 0);
    auto* f = new QFormLayout;
    QStringList names = {"Original file:", "Original size:", "Recoverable data:", "Recovery:", "Status:"};
    for (int i = 0; i < 5; ++i) { res_[i] = wrapLabel(); res_[i]->setTextFormat(Qt::RichText); f->addRow(names[i], res_[i]); }
    il->addLayout(f);
    restoreBtn_ = new QPushButton("Restore to /recovered");
    restoreBtn_->setToolTip("Write the recovered bytes into a NEW file in /recovered on the simulation disk");
    il->addWidget(restoreBtn_);
    il->addWidget(new QLabel("<b>Recovered content</b> (? = lost byte)"));
    preview_ = new QPlainTextEdit;
    preview_->setReadOnly(true);
    il->addWidget(preview_, 1);
    bar_ = new PlaybackBar;
    bar_->setStopVisible(false);
    assembleModule(this, header_, cfgW, titledBox("Disk blocks", centerW), titledBox("Recovery result", insW), bar_, nullptr, "File Recovery");

    connect(scen_, &QButtonGroup::idClicked, this, [this](int id) {
        if (loading_) return;
        RecoveryScenario sc = (RecoveryScenario)id;
        if (!(loader_ ? loader_(sc) : setScenario(sc)) && anim_) {
            loading_ = true;
            scen_->button((int)anim_->scenario)->setChecked(true);
            loading_ = false;
        }
    });
    connect(bar_, &PlaybackBar::positionChanged, this, [this](int p, bool fwd) { show(p, fwd); });
    connect(bar_, &PlaybackBar::resetRequested, this, [this] { if (anim_) setScenario(anim_->scenario); });
    connect(restoreBtn_, &QPushButton::clicked, this, [this] { restore(); });
    setScenario(RecoveryScenario::FullyRecoverable);
}

int RecoveryPage::scenarioButtonCount() const { return (int)scen_->buttons().size(); }

bool RecoveryPage::setScenario(RecoveryScenario sc) {
    bar_->pause();
    anim_ = std::make_unique<RecoveryAnimation>(animateRecovery(sc));
    loading_ = true;
    if (auto* b = scen_->button((int)sc)) b->setChecked(true);
    loading_ = false;
    QString what = sc == RecoveryScenario::FullyRecoverable ? "The file is deleted and nothing is written afterwards: every block still holds its data."
                 : sc == RecoveryScenario::PartiallyRecoverable ? "After the deletion a small new file reuses one of the freed blocks."
                                                                : "After the deletion a new file of the same size reuses every freed block.";
    explain_->setText(QString("<b>%1</b><br>%2").arg(recoveryScenarioName(sc), what));
    preview_->clear();
    shown_ = -1;
    bar_->setLength((int)anim_->steps.size() - 1);
    bar_->setPosition(0);
    header_->setStatus(QString("%1: press Run").arg(recoveryScenarioName(sc)));
    area_->logMessage(QString("Storage: recovery scenario %1").arg(recoveryScenarioName(sc)));
    return true;
}

void RecoveryPage::show(int pos, bool forward) {
    if (!anim_ || pos < 0 || pos >= (int)anim_->steps.size()) return;
    view_->setStep(&anim_->steps[pos], forward && pos == shown_ + 1, bar_->animMs());
    shown_ = pos;
    const RecoveryAnimation& a = *anim_;
    step_->setText(QString("<b>Step %1 / %2:</b> %3").arg(pos).arg(a.steps.size() - 1).arg(q(a.steps[pos].text).toHtmlEscaped()));
    bool end = pos == (int)a.steps.size() - 1;
    res_[0]->setText(q(a.fileName));
    res_[1]->setText(QString("%1 bytes in %2 blocks").arg(a.fileSize).arg(a.report.blocks.size()));
    if (end) {
        QColor c = a.report.cls == RecoveryClass::Full ? ui::semRunning() : a.report.cls == RecoveryClass::Partial ? ui::semWaiting() : ui::semError();
        QString st = a.report.cls == RecoveryClass::Full ? "Fully recoverable" : a.report.cls == RecoveryClass::Partial ? "Partially recoverable" : "Unrecoverable";
        res_[2]->setText(QString("%1 of %2 bytes").arg(a.report.recoverableBytes).arg(a.report.totalBytes));
        res_[3]->setText(QString("<b>%1 %</b>").arg(a.percent));
        res_[4]->setText(QString("<b style='color:%1'>%2</b>").arg(c.darker(115).name(), st));
        preview_->setPlainText(q(a.report.preview));
        header_->setStatus(q(a.steps.back().text), a.report.cls == RecoveryClass::Unrecoverable ? ui::semError() : QColor());
    } else {
        for (int i = 2; i < 5; ++i) res_[i]->setText("<i>after the scan</i>");
        preview_->clear();
    }
    restoreBtn_->setEnabled(end && a.report.recoverableBytes > 0);
}

FsResult RecoveryPage::restore() {
    if (!anim_) { FsResult r; r.err = FsErr::Inval; r.message = "no scenario"; return r; }
    FsResult r = restoreRecovered(*anim_);
    QString msg = r.ok() ? QString("Recovered data written to %1 on the simulation disk").arg(q(r.data)) : "Restore failed: " + q(r.message);
    header_->setStatus(msg, r.ok() ? QColor() : ui::semError());
    area_->logMessage("Storage: " + msg);
    return r;
}

QString RecoveryPage::resultText() const {
    QString t;
    for (int i = 0; i < 5; ++i) t += res_[i]->text() + "\n";
    return t;
}

QString RecoveryPage::stepText() const { return step_->text(); }
