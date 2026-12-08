#include "group_settings.h"

#include <QCoreApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QGroupBox>
#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include "hot_search.h"

// ---------------------------------------------------------------- 配置读写
QString GroupSettings::settingsFile() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

bool GroupSettings::hotSearchEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("hotSearch/enabled"), true).toBool();
}

void GroupSettings::setHotSearchEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("hotSearch/enabled"), on);
    s.sync();
}

QStringList GroupSettings::hotPlatforms() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("hotSearch/platforms"),
                   QStringList{ QStringLiteral("weibo"), QStringLiteral("zhihu"),
                                QStringLiteral("toutiao") }).toStringList();
}

void GroupSettings::setHotPlatforms(const QStringList& ids) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("hotSearch/platforms"), ids);
    s.sync();
}

QStringList GroupSettings::availableHotPlatforms() {
    // 与 hot_search.cpp 中 API 支持的平台保持一致；新增平台只需在这里加 id，
    // 并在 HotSearchFetcher::platformTitle 里给中文名。
    return QStringList{ QStringLiteral("weibo"), QStringLiteral("zhihu"),
                        QStringLiteral("toutiao"), QStringLiteral("baidu"),
                        QStringLiteral("douyin"), QStringLiteral("bilibili") };
}

QString GroupSettings::hotPlatformTitle(const QString& id) {
    return HotSearchFetcher::platformTitle(id);
}

bool GroupSettings::recentEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("recentGroups/enabled"), true).toBool();
}

void GroupSettings::setRecentEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("recentGroups/enabled"), on);
    s.sync();
}

bool GroupSettings::recentFilesEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return recentEnabled()
        && s.value(QLatin1String("recentGroups/filesEnabled"), true).toBool();
}

void GroupSettings::setRecentFilesEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("recentGroups/filesEnabled"), on);
    s.sync();
}

bool GroupSettings::recentFoldersEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return recentEnabled()
        && s.value(QLatin1String("recentGroups/foldersEnabled"), true).toBool();
}

void GroupSettings::setRecentFoldersEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("recentGroups/foldersEnabled"), on);
    s.sync();
}

bool GroupSettings::musicEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("musicGroup/enabled"), true).toBool();
}

void GroupSettings::setMusicEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("musicGroup/enabled"), on);
    s.sync();
}

bool GroupSettings::searchGroupsEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("searchGroups/enabled"), false).toBool();
}

void GroupSettings::setSearchGroupsEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("searchGroups/enabled"), on);
    s.sync();
}

bool GroupSettings::customGroupsEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("customGroups/enabled"), true).toBool();
}

void GroupSettings::setCustomGroupsEnabled(bool on) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QLatin1String("customGroups/enabled"), on);
    s.sync();
}

// ---------------------------------------------------------------- 设置窗口
GroupSettingsDialog::GroupSettingsDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("分组设置"));
    setWindowModality(Qt::WindowModal);
    setMinimumWidth(460);

    auto* root = new QVBoxLayout(this);

    auto* hint = new QLabel(QStringLiteral(
        "勾选需要启用的分组类型，设置会立即生效并自动保存。"), this);
    hint->setWordWrap(true);
    root->addWidget(hint);

    // ---- 分组类型 ----
    auto* types = new QGroupBox(QStringLiteral("分组类型"), this);
    auto* typeLayout = new QVBoxLayout(types);
    m_hot     = new QCheckBox(QStringLiteral("网络热搜（微博 / 知乎 / 头条等）"), types);
    m_recent  = new QCheckBox(QStringLiteral("最近打开的记录"), types);
    m_recentFiles   = new QCheckBox(QStringLiteral("  ├ 最近打开的文件"), types);
    m_recentFolders = new QCheckBox(QStringLiteral("  └ 最近打开的文件夹"), types);
    m_music   = new QCheckBox(QStringLiteral("正在播放的音乐"), types);
    m_search  = new QCheckBox(QStringLiteral("关键词分组（配置在 ini 中的 searchGroups）"), types);
    m_custom  = new QCheckBox(QStringLiteral("自定义分组"), types);
    typeLayout->addWidget(m_hot);
    typeLayout->addWidget(m_recent);
    typeLayout->addWidget(m_recentFiles);
    typeLayout->addWidget(m_recentFolders);
    typeLayout->addWidget(m_music);
    typeLayout->addWidget(m_search);
    typeLayout->addWidget(m_custom);
    root->addWidget(types);

    // ---- 热搜平台 ----
    auto* platforms = new QGroupBox(QStringLiteral("热搜来源"), this);
    auto* platformLayout = new QVBoxLayout(platforms);
    platformLayout->addWidget(new QLabel(QStringLiteral(
        "从下面的来源抓取热搜，每个来源一个分组；可随时增删，后续新增来源会自动出现在这里。"),
        platforms));
    buildPlatformChecks(platformLayout);
    root->addWidget(platforms);

    // 最近记录子项随总开关联动
    connect(m_recent, &QCheckBox::toggled, this, [this](bool on) {
        m_recentFiles->setEnabled(on);
        m_recentFolders->setEnabled(on);
    });
    connect(m_hot, &QCheckBox::toggled, this, &GroupSettingsDialog::onHotToggled);

    auto* buttons = new QDialogButtonBox(this);
    auto* applyBtn = buttons->addButton(QStringLiteral("应用"), QDialogButtonBox::ApplyRole);
    buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
    buttons->addButton(QStringLiteral("确定"), QDialogButtonBox::AcceptRole);
    root->addWidget(buttons);
    connect(applyBtn, &QPushButton::clicked, this, &GroupSettingsDialog::onApply);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (save()) { emit applied(); accept(); }
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    load();
}

void GroupSettingsDialog::buildPlatformChecks(QVBoxLayout* layout) {
    const QStringList ids = GroupSettings::availableHotPlatforms();
    for (const QString& id : ids) {
        auto* cb = new QCheckBox(GroupSettings::hotPlatformTitle(id), this);
        m_platformChecks.insert(id, cb);
        layout->addWidget(cb);
    }
}

void GroupSettingsDialog::load() {
    m_hot->setChecked(GroupSettings::hotSearchEnabled());
    m_recent->setChecked(GroupSettings::recentEnabled());
    QSettings s(GroupSettings::settingsFile(), QSettings::IniFormat);
    m_recentFiles->setChecked(
        s.value(QLatin1String("recentGroups/filesEnabled"), true).toBool());
    m_recentFolders->setChecked(
        s.value(QLatin1String("recentGroups/foldersEnabled"), true).toBool());
    m_recentFiles->setEnabled(m_recent->isChecked());
    m_recentFolders->setEnabled(m_recent->isChecked());
    m_music->setChecked(GroupSettings::musicEnabled());
    m_search->setChecked(GroupSettings::searchGroupsEnabled());
    m_custom->setChecked(GroupSettings::customGroupsEnabled());

    const QStringList selected = GroupSettings::hotPlatforms();
    for (auto it = m_platformChecks.constBegin(); it != m_platformChecks.constEnd(); ++it)
        it.value()->setChecked(selected.contains(it.key()));

    onHotToggled(m_hot->isChecked());
}

void GroupSettingsDialog::onHotToggled(bool checked) {
    for (auto it = m_platformChecks.constBegin(); it != m_platformChecks.constEnd(); ++it)
        it.value()->setEnabled(checked);
    // 至少有一个来源：全不勾时自动勾回微博，避免出现空的热搜总开关
    if (checked) {
        bool any = false;
        for (auto it = m_platformChecks.constBegin(); it != m_platformChecks.constEnd(); ++it)
            any = any || it.value()->isChecked();
        if (!any && m_platformChecks.contains(QStringLiteral("weibo")))
            m_platformChecks.value(QStringLiteral("weibo"))->setChecked(true);
    }
}

bool GroupSettingsDialog::save() {
    const bool hot = m_hot->isChecked();
    GroupSettings::setHotSearchEnabled(hot);

    QStringList platforms;
    for (auto it = m_platformChecks.constBegin(); it != m_platformChecks.constEnd(); ++it) {
        if (it.value()->isChecked()) platforms.append(it.key());
    }
    if (hot && platforms.isEmpty()) platforms.append(QStringLiteral("weibo"));
    GroupSettings::setHotPlatforms(platforms);

    const bool recent = m_recent->isChecked();
    GroupSettings::setRecentEnabled(recent);
    GroupSettings::setRecentFilesEnabled(recent && m_recentFiles->isChecked());
    GroupSettings::setRecentFoldersEnabled(recent && m_recentFolders->isChecked());

    GroupSettings::setMusicEnabled(m_music->isChecked());
    GroupSettings::setSearchGroupsEnabled(m_search->isChecked());
    GroupSettings::setCustomGroupsEnabled(m_custom->isChecked());
    return true;
}

void GroupSettingsDialog::onApply() {
    if (save()) emit applied();
}
