// StorageTab.h - "Storage & Files" parent tab with four simple, visual pages:
//   File Management   a graphical file manager on the SHARED virtual disk (New File, New Folder,
//                     Open, Rename, Copy, Move, Delete) with highlighted changes
//   File Permissions  a 3x3 rwx matrix, symbolic and octal mode, access results for the owner, a
//                     group member and another user (shared disk; the engine's real rules, including
//                     search permission on every folder of the path)
//   File Allocation   contiguous / linked / indexed allocation animated block by block on a separate
//                     demonstration disk (core/fsanim.h: every step is derived from the engine)
//   File Recovery     three recovery scenarios animated on a separate simulation disk
// StorageArea owns the one shared VirtualFs (core/vfs.h); File Management and File Permissions
// operate on it and refresh from its changed() signal. Nothing here touches the host filesystem
// (except an explicitly chosen disk image file).
#pragma once
#include <QColor>
#include <QMap>
#include <QTabWidget>
#include <QWidget>
#include <functional>
#include <memory>
#include <vector>
#include "fsanim.h"
#include "vfs.h"

class QComboBox; class QSpinBox; class QTreeWidget; class QListWidget; class QPlainTextEdit; class QLabel; class QCheckBox;
class QPushButton; class QButtonGroup; class QTableWidget; class QTimer;
class ModuleHeader; class BlockAnimView; class PlaybackBar; class StorageArea;

class ExplorerPage : public QWidget {
    Q_OBJECT
public:
    explicit ExplorerPage(StorageArea* area);
    void refresh();
    void setCwd(const QString& dir);
    QString cwd() const { return cwd_; }
    void select(const QString& path);              // a file or folder in the current folder
    QString selected() const { return selected_; }
    void setUser(int uid);                         // the simulated user who performs the operations
    // The seven operations (the buttons ask for names / destinations with small dialogs and then
    // call these). Names are relative to the current folder; destinations are folders.
    FsResult newFile(const QString& name, const QString& content = QString());
    FsResult newFolder(const QString& name);
    FsResult open(const QString& path);            // folder: enter it; file: read it into the preview
    FsResult rename(const QString& path, const QString& newName);
    FsResult copyTo(const QString& path, const QString& folder);
    FsResult moveTo(const QString& path, const QString& folder);
    FsResult remove(const QString& path);
    FsResult save(const QString& path, const QString& text);   // the preview editor's Save
    QString preview() const;
    QString lastChange() const { return lastChange_; }          // "created:name", "deleted:name", ...
    int itemCount() const;                                      // items shown in the file list
private:
    void refreshTree();
    void refreshList();
    void refreshDetails();
    void flash(const QString& name, const QColor& c, const QString& change);
    void after(const FsResult& r, const QString& what);
    QString full(const QString& nameOrPath) const;
    StorageArea* area_;
    ModuleHeader* header_;
    QComboBox* user_;
    QTreeWidget* tree_;
    QListWidget* list_;
    QLabel *crumb_, *status_;
    QTableWidget* props_;
    QPlainTextEdit* editor_;
    QPushButton* saveBtn_;
    QTimer* fade_;
    QMap<QString, std::pair<QColor, int>> flash_;  // name -> colour, remaining fade ticks
    QMap<QString, std::pair<QColor, int>> ghosts_; // deleted (red) / moved-away (orange) names, shown briefly struck out
    QString cwd_ = "/", selected_, lastChange_;
    bool updating_ = false;
};

class AccessPage : public QWidget {
    Q_OBJECT
public:
    explicit AccessPage(StorageArea* area);
    void refresh();
    bool setPath(const QString& p);                // false if the file does not exist
    QString path() const { return path_; }
    bool setMode(int mode);                        // 9 rwx bits (changed as the file's owner)
    int mode() const;
    QString symbolic() const;
    QString octal() const;
    void setUserClass(int c);                      // 0 owner, 1 group member, 2 other user
    int userClass() const;
    QString userName() const;                      // the representative user of the class
    bool allowed(char op) const;                   // 'r', 'w', 'x' for the selected class
    QString explanation() const;
private:
    void evaluate();
    StorageArea* area_;
    ModuleHeader* header_;
    QComboBox *file_, *cls_;
    QCheckBox* bits_[9];
    QLabel *rowLabel_[3], *sym_, *oct_, *who_, *result_[3], *explain_;
    QTimer* pulse_;
    QString path_;
    bool ok_[3] = {false, false, false};
    int uid_ = -1, pulseTicks_ = 0;
    bool updating_ = false;
};

class BlockPage : public QWidget {
    Q_OBJECT
public:
    explicit BlockPage(StorageArea* area);
    void setAlgorithm(AllocStrategy s);
    AllocStrategy algorithm() const;
    void setBlocks(int n);                          // data blocks of the new file (1-16)
    int blocks() const;
    bool rebuild();                                 // prepares the animation at step 0
    const AllocAnimation& animation() const { return anim_; }
    std::vector<AllocAnimation> compare();          // the same file under the three algorithms
    QString comparisonText() const;
    PlaybackBar* playback() const { return bar_; }
    QString stepText() const;
private:
    void show(int pos, bool forward);
    StorageArea* area_;
    ModuleHeader* header_;
    QComboBox* algo_;
    QSpinBox* size_;
    BlockAnimView* view_;
    PlaybackBar* bar_;
    QLabel *step_, *stats_[4], *compare_;
    AllocAnimation anim_;
    int shown_ = -1;
    bool updating_ = false;
};

class RecoveryPage : public QWidget {
    Q_OBJECT
public:
    explicit RecoveryPage(StorageArea* area);
    bool setScenario(RecoveryScenario s);           // prepares the animation at step 0
    RecoveryScenario scenario() const { return anim_ ? anim_->scenario : RecoveryScenario::FullyRecoverable; }
    // The three scenario buttons load through this hook (the central sample registry).
    void setScenarioLoader(std::function<bool(RecoveryScenario)> f) { loader_ = std::move(f); }
    int scenarioButtonCount() const;
    const RecoveryAnimation* animation() const { return anim_.get(); }
    PlaybackBar* playback() const { return bar_; }
    FsResult restore();                             // into /recovered on the simulation disk
    QString resultText() const;
    QString stepText() const;
private:
    void show(int pos, bool forward);
    StorageArea* area_;
    ModuleHeader* header_;
    QButtonGroup* scen_;
    BlockAnimView* view_;
    PlaybackBar* bar_;
    QLabel *explain_, *step_, *res_[5];
    QPlainTextEdit* preview_;
    QPushButton* restoreBtn_;
    std::unique_ptr<RecoveryAnimation> anim_;
    std::function<bool(RecoveryScenario)> loader_;
    int shown_ = -1;
    bool loading_ = false;
};

class StorageArea : public QTabWidget {
    Q_OBJECT
public:
    explicit StorageArea(QWidget* parent = nullptr);
    VirtualFs& fs() { return fs_; }
    const VirtualFs& fs() const { return fs_; }
    bool newDisk(int blocks, int blockSize, AllocStrategy s, bool sample);
    void replaceFs(const VirtualFs& fs, const QString& why);
    bool saveImage(const QString& path, QString* err = nullptr) const;
    bool loadImage(const QString& path, QString* err = nullptr);
    ExplorerPage* explorer() const { return explorer_; }
    AccessPage* access() const { return access_; }
    BlockPage* blocks() const { return blocks_; }
    RecoveryPage* recovery() const { return recovery_; }
    void report(const FsResult& r, const QString& what);   // log line + changed()
    QString reportText() const;
    QString csvSection() const;
signals:
    void changed();
    void logMessage(const QString& line);
public slots:
    void notifyChanged();
private:
    VirtualFs fs_;
    ExplorerPage* explorer_;
    AccessPage* access_;
    BlockPage* blocks_;
    RecoveryPage* recovery_;
};
