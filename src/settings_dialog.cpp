#include "settings_dialog.h"

#include <windows.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QIcon>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMovie>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QSettings>
#include <QShowEvent>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "group_settings.h"
#include "hot_search.h"
#include "wallpaper_settings.h"

SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("桌面管理 - 设置"));
    setWindowModality(Qt::WindowModal);
    resize(760, 540);
    setStyleSheet(QStringLiteral(R"(
        QDialog { background: #151b26; color: #eaf0fa;
                  font-family: "Microsoft YaHei UI", "Microsoft YaHei"; }
        QListWidget { background: #1b2230; border: 1px solid #2c3546;
                      border-radius: 10px; padding: 6px; outline: none; }
        QListWidget::item { height: 36px; border-radius: 8px; padding-left: 12px;
                            color: #b9c5d8; }
        QListWidget::item:hover { background: #232d40; color: #f2f6fd; }
        QListWidget::item:selected { background: #2f6fed; color: #ffffff; }
        QLabel { color: #d6deeb; }
        QGroupBox { border: 1px solid #2c3546; border-radius: 10px;
                    margin-top: 12px; padding: 10px 10px 8px 10px; }
        QGroupBox::title { subcontrol-origin: margin; left: 12px;
                           color: #9fb0cc; padding: 0 4px; }
        QCheckBox, QRadioButton { color: #e8edf6; spacing: 8px; }
        QLineEdit, QComboBox { background: #1e2635; border: 1px solid #333e52;
                               border-radius: 8px; padding: 6px 10px;
                               color: #f4f7fb; selection-background-color: #2f6fed; }
        QLineEdit:focus, QComboBox:focus { border: 1px solid #4c7de8; }
        QPushButton { background: #253046; border: 1px solid #36425a;
                      border-radius: 8px; padding: 7px 16px; color: #eaf0fa;
                      icon-size: 18px 18px; }
        QPushButton:disabled { color: #7c8799; }
        QPushButton:hover { background: #30405c; }
        QPushButton:pressed { background: #22314a; }
        QFrame { border-radius: 10px; }
    )"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(12);

    // 上半部分：左侧导航 + 右侧页面
    auto* top = new QHBoxLayout();
    top->setSpacing(18);

    // ---- 左侧导航 ----
    m_nav = new QListWidget(this);
    m_nav->setFixedWidth(148);
    m_nav->setAlternatingRowColors(false);
    m_nav->addItem(QStringLiteral("壁纸"));
    m_nav->addItem(QStringLiteral("分组"));
    m_nav->addItem(QStringLiteral("热搜"));
    m_nav->setCurrentRow(0);
    top->addWidget(m_nav);

    // ---- 右侧页面栈 ----
    m_pages = new QStackedWidget(this);
    buildWallpaperPage();
    buildGroupsPage();
    buildHotPage();
    top->addWidget(m_pages, 1);
    root->addLayout(top, 1);

    connect(m_nav, &QListWidget::currentRowChanged,
            m_pages, &QStackedWidget::setCurrentIndex);

    // ---- 底部按钮 ----
    const QString iconDir = QCoreApplication::applicationDirPath()
                          + QLatin1String("/icons/");
    auto iconOf = [&](const char* name) {
        return QIcon(iconDir + QLatin1String(name) + QLatin1String(".png"));
    };
    auto* buttons = new QDialogButtonBox(this);
    auto* applyBtn = buttons->addButton(QStringLiteral("应用"), QDialogButtonBox::ApplyRole);
    auto* cancelBtn = buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
    auto* okBtn = buttons->addButton(QStringLiteral("确定"), QDialogButtonBox::AcceptRole);
    applyBtn->setIcon(iconOf("apply"));
    cancelBtn->setIcon(iconOf("cancel"));
    okBtn->setIcon(iconOf("ok"));
    root->addWidget(buttons);

    connect(applyBtn, &QPushButton::clicked, this, &SettingsDialog::onApply);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::onAccepted);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::onRejected);

    loadAll();
}

void SettingsDialog::buildWallpaperPage() {
    auto* page = new QWidget(m_pages);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->setSpacing(10);

    auto* form = new QFormLayout();
    form->setLabelAlignment(Qt::AlignRight);

    auto* pathRow = new QWidget(page);
    auto* pathLayout = new QHBoxLayout(pathRow);
    pathLayout->setContentsMargins(0, 0, 0, 0);
    m_pathEdit = new QLineEdit(pathRow);
    m_pathEdit->setPlaceholderText(QStringLiteral("选择一张图片作为桌面背景"));
    auto* browse = new QPushButton(QStringLiteral("浏览..."), pathRow);
    browse->setIcon(QIcon(QCoreApplication::applicationDirPath()
                          + QLatin1String("/icons/folder.png")));
    pathLayout->addWidget(m_pathEdit, 1);
    pathLayout->addWidget(browse);
    form->addRow(QStringLiteral("壁纸图片:"), pathRow);

    m_styleCombo = new QComboBox(page);
    m_styleCombo->addItem(QStringLiteral("填充 (Fill)"));
    m_styleCombo->addItem(QStringLiteral("适应 (Fit)"));
    m_styleCombo->addItem(QStringLiteral("拉伸 (Stretch)"));
    m_styleCombo->addItem(QStringLiteral("平铺 (Tile)"));
    m_styleCombo->addItem(QStringLiteral("居中 (Center)"));
    form->addRow(QStringLiteral("显示方式:"), m_styleCombo);

    m_autoApply = new QCheckBox(QStringLiteral("启动时自动加载该背景（不影响 Windows 壁纸）"), page);
    form->addRow(QString(), m_autoApply);
    lay->addLayout(form);

    m_preview = new QLabel(page);
    m_preview->setMinimumHeight(230);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    m_preview->setText(QStringLiteral("（未选择图片）"));
    lay->addWidget(m_preview, 1);

    m_tip = new QLabel(page);
    m_tip->setWordWrap(true);
    lay->addWidget(m_tip);

    connect(browse, &QPushButton::clicked, this, &SettingsDialog::chooseWallpaper);
    connect(m_pathEdit, &QLineEdit::textChanged,
            this, &SettingsDialog::onWallpaperTextChanged);
    updatePreview();
    m_pages->addWidget(page);
}

void SettingsDialog::buildGroupsPage() {
    auto* page = new QWidget(m_pages);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(8);

    auto* hint = new QLabel(QStringLiteral(
        "勾选需要启用的分组类型，设置会立即生效并自动保存。"), page);
    hint->setWordWrap(true);
    lay->addWidget(hint);

    auto* types = new QGroupBox(QStringLiteral("分组类型"), page);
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
    lay->addWidget(types);
    lay->addStretch(1);

    connect(m_recent, &QCheckBox::toggled, this, [this](bool on) {
        m_recentFiles->setEnabled(on);
        m_recentFolders->setEnabled(on);
    });
    m_pages->addWidget(page);
}

void SettingsDialog::buildHotPage() {
    auto* page = new QWidget(m_pages);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(8);

    auto* hint = new QLabel(QStringLiteral(
        "从下面的来源抓取热搜，每个来源一个分组；可随时增删。"), page);
    hint->setWordWrap(true);
    lay->addWidget(hint);

    auto* box = new QGroupBox(QStringLiteral("热搜来源"), page);
    auto* boxLayout = new QVBoxLayout(box);
    const QStringList ids = GroupSettings::availableHotPlatforms();
    for (const QString& id : ids) {
        auto* cb = new QCheckBox(GroupSettings::hotPlatformTitle(id), box);
        m_platformChecks.insert(id, cb);
        boxLayout->addWidget(cb);
    }
    lay->addWidget(box);
    lay->addStretch(1);

    connect(m_hot, &QCheckBox::toggled, this, &SettingsDialog::onHotToggled);
    m_pages->addWidget(page);
}

void SettingsDialog::loadAll() {
    // 壁纸
    const WallpaperManager::Config cfg = WallpaperManager::loadConfig();
    m_pathEdit->setText(cfg.path);
    m_styleCombo->setCurrentIndex(qBound(0, cfg.style, m_styleCombo->count() - 1));
    m_autoApply->setChecked(cfg.autoApply);

    // 分组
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
    updatePreview();
}

void SettingsDialog::onHotToggled(bool checked) {
    for (auto it = m_platformChecks.constBegin(); it != m_platformChecks.constEnd(); ++it)
        it.value()->setEnabled(checked);
    if (checked) {
        bool any = false;
        for (auto it = m_platformChecks.constBegin(); it != m_platformChecks.constEnd(); ++it)
            any = any || it.value()->isChecked();
        if (!any && m_platformChecks.contains(QStringLiteral("weibo")))
            m_platformChecks.value(QStringLiteral("weibo"))->setChecked(true);
    }
}

void SettingsDialog::chooseWallpaper() {
    const QString start = QFileInfo(m_pathEdit->text()).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("选择壁纸图片"),
        start.isEmpty() ? QDir::homePath() : start,
        QStringLiteral("图片文件 (*.jpg *.jpeg *.png *.bmp *.gif);;所有文件 (*.*)"));
    if (!path.isEmpty()) m_pathEdit->setText(QDir::toNativeSeparators(path));
}

void SettingsDialog::onWallpaperTextChanged() {
    updatePreview();
}

void SettingsDialog::updatePreview() {
    if (m_previewMovie) {
        m_previewMovie->stop();
        m_preview->setMovie(nullptr);
        delete m_previewMovie;
        m_previewMovie = nullptr;
    }

    const QString path = m_pathEdit->text().trimmed();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        m_preview->setText(QStringLiteral("（未选择图片）"));
        m_tip->setText(QStringLiteral("支持静态图片与 GIF 动图。"));
        return;
    }

    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("gif") || suffix == QLatin1String("apng")
        || suffix == QLatin1String("mng")) {
        auto* movie = new QMovie(path, QByteArray(), this);
        if (movie->isValid()) {
            m_previewMovie = movie;
            m_previewMovie->setScaledSize(m_preview->size() - QSize(8, 8));
            m_preview->setMovie(m_previewMovie);
            m_previewMovie->start();
            m_tip->setText(QStringLiteral(
                "GIF 动图：仅在桌面壳内逐帧播放，不会修改 Windows 桌面壁纸。"));
            return;
        }
        delete movie;
    }

    QPixmap pm(path);
    if (pm.isNull()) {
        m_preview->setText(QStringLiteral("（无法预览该图片）"));
        m_tip->setText(QStringLiteral("不支持的图片格式，请换一张试试。"));
        return;
    }
    m_preview->setPixmap(pm.scaled(m_preview->size() - QSize(8, 8),
                                   Qt::KeepAspectRatio,
                                   Qt::SmoothTransformation));
    m_tip->setText(QStringLiteral("静态图片：仅作为桌面壳背景显示，不修改 Windows 桌面壁纸。"));
}

void SettingsDialog::reloadPreviewSize() {
    if (m_previewMovie) {
        m_previewMovie->setScaledSize(m_preview->size() - QSize(8, 8));
    } else {
        updatePreview();
    }
}

bool SettingsDialog::saveWallpaper() {
    WallpaperManager::Config cfg;
    cfg.path = QDir::fromNativeSeparators(m_pathEdit->text().trimmed());
    cfg.style = m_styleCombo->currentIndex();
    cfg.autoApply = m_autoApply->isChecked();
    WallpaperManager::saveConfig(cfg);

    if (cfg.path.isEmpty()) return true;
    if (!QFileInfo::exists(cfg.path)) {
        QMessageBox::warning(this, QStringLiteral("设置"),
                             QStringLiteral("壁纸图片文件不存在，请重新选择。"));
        return false;
    }
    if (!WallpaperManager::apply(cfg.path, cfg.style)) {
        QMessageBox::warning(this, QStringLiteral("设置"),
                             QStringLiteral("设置壁纸失败，请换一张图片试试。"));
        return false;
    }
    emit wallpaperApplied();
    return true;
}

void SettingsDialog::saveGroups() {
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
    emit applied();
}

void SettingsDialog::onApply() {
    saveWallpaper();
    saveGroups();
}

void SettingsDialog::onAccepted() {
    if (saveWallpaper()) {
        saveGroups();
        accept();
    }
}

void SettingsDialog::onRejected() {
    reject();
}

void SettingsDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    reloadPreviewSize();
}

void SettingsDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    // 不进任务栏：最小化后只保留托盘图标
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex &= ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
}
