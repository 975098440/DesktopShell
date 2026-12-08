#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMovie;
class QResizeEvent;
class QShowEvent;
class QStackedWidget;
class QVBoxLayout;

/**
 * 统一设置窗口：左侧导航（壁纸 / 分组 / 热搜），右侧对应页面。
 *
 * - 壁纸页：复用 WallpaperManager 的配置读写与应用（支持 GIF）
 * - 分组页：复用 GroupSettings 的各来源开关
 * - 热搜页：复用 GroupSettings 的平台多选
 *
 * 点应用/确定后写出配置并发信号，由调用方让设置立即生效。
 */
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget* parent = nullptr);

signals:
    void applied();           // 分组/热搜开关变化，调用方 applySettings()
    void wallpaperApplied();  // 壁纸已保存并应用，调用方重读壁纸

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private slots:
    void chooseWallpaper();
    void onWallpaperTextChanged();
    void onHotToggled(bool checked);
    void onApply();
    void onAccepted();
    void onRejected();

private:
    void buildWallpaperPage();
    void buildGroupsPage();
    void buildHotPage();
    void loadAll();
    bool saveWallpaper();
    void saveGroups();
    void updatePreview();
    void reloadPreviewSize();

    // 左侧导航 + 右侧页面
    QListWidget*    m_nav = nullptr;
    QStackedWidget* m_pages = nullptr;

    // 壁纸页
    QLineEdit*  m_pathEdit = nullptr;
    QComboBox*  m_styleCombo = nullptr;
    QCheckBox*  m_autoApply = nullptr;
    QLabel*     m_preview = nullptr;
    QLabel*     m_tip = nullptr;
    QMovie*     m_previewMovie = nullptr;

    // 分组页
    QCheckBox* m_hot = nullptr;
    QCheckBox* m_recent = nullptr;
    QCheckBox* m_recentFiles = nullptr;
    QCheckBox* m_recentFolders = nullptr;
    QCheckBox* m_music = nullptr;
    QCheckBox* m_search = nullptr;
    QCheckBox* m_custom = nullptr;

    // 热搜页：平台 id -> 复选框
    QHash<QString, QCheckBox*> m_platformChecks;
};
