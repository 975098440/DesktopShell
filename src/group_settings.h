#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QCheckBox;
class QVBoxLayout;

/**
 * 分组开关配置（统一读写 desktop_layout.ini）。
 *
 * 配置键：
 *   [hotSearch]        enabled, platforms=weibo,zhihu,toutiao,...
 *   [recentGroups]     enabled, filesEnabled, foldersEnabled
 *   [musicGroup]       enabled
 *   [searchGroups]     enabled
 *   [customGroups]     enabled
 *
 * 新增一个可开关的来源时：在这里加一对静态读写函数，并在设置窗口里加一个复选框，
 * 对应来源的 specs() 里读一下开关即可，其余视图/布局/持久化代码不用动。
 */
class GroupSettings {
public:
    static QString settingsFile();

    // 热搜：总开关 + 平台列表
    static bool        hotSearchEnabled();
    static void        setHotSearchEnabled(bool on);
    static QStringList hotPlatforms();                 // 当前勾选的平台 id
    static void        setHotPlatforms(const QStringList& ids);
    static QStringList availableHotPlatforms();        // 全部可选平台 id
    static QString     hotPlatformTitle(const QString& id);

    // 最近记录：总开关 + 文件 / 文件夹分别控制
    static bool recentEnabled();
    static void setRecentEnabled(bool on);
    static bool recentFilesEnabled();
    static void setRecentFilesEnabled(bool on);
    static bool recentFoldersEnabled();
    static void setRecentFoldersEnabled(bool on);

    // 音乐 / 搜索分组 / 自定义分组
    static bool musicEnabled();
    static void setMusicEnabled(bool on);
    static bool searchGroupsEnabled();
    static void setSearchGroupsEnabled(bool on);
    static bool customGroupsEnabled();
    static void setCustomGroupsEnabled(bool on);
};

/**
 * 分组设置窗口。托盘右键「设置...」打开。
 * 点确定/应用后写出配置并发 applied() 信号，由窗口调用 DesktopView::applySettings()
 * 让开关立即生效（无需重启）。
 */
class GroupSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit GroupSettingsDialog(QWidget* parent = nullptr);

signals:
    void applied();

private slots:
    void onApply();
    void onHotToggled(bool checked);

private:
    void buildPlatformChecks(QVBoxLayout* layout);
    void load();
    bool save();

    QCheckBox* m_hot = nullptr;
    QCheckBox* m_recent = nullptr;
    QCheckBox* m_recentFiles = nullptr;
    QCheckBox* m_recentFolders = nullptr;
    QCheckBox* m_music = nullptr;
    QCheckBox* m_search = nullptr;
    QCheckBox* m_custom = nullptr;
    // 平台 id -> 复选框
    QHash<QString, QCheckBox*> m_platformChecks;
};
