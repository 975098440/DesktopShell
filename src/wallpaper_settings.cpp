#include "wallpaper_settings.h"

#include <windows.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMovie>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QSettings>
#include <QShowEvent>
#include <QVBoxLayout>

QString WallpaperManager::settingsFile() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

WallpaperManager::Config WallpaperManager::loadConfig() {
    Config cfg;
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.beginGroup(QLatin1String("wallpaper"));
    cfg.path = s.value(QLatin1String("path")).toString();
    cfg.style = s.value(QLatin1String("style"), 0).toInt();
    cfg.autoApply = s.value(QLatin1String("autoApply"),
                            !cfg.path.isEmpty()).toBool();
    s.endGroup();
    return cfg;
}

void WallpaperManager::saveConfig(const Config& cfg) {
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.beginGroup(QLatin1String("wallpaper"));
    s.setValue(QLatin1String("path"), cfg.path);
    s.setValue(QLatin1String("style"), cfg.style);
    s.setValue(QLatin1String("autoApply"), cfg.autoApply);
    s.endGroup();
    s.sync();
}

bool WallpaperManager::apply(const QString& imagePath, int style) {
    Q_UNUSED(style);
    if (imagePath.isEmpty()) return false;
    if (!QFileInfo::exists(imagePath)) return false;

    // 只做可解码校验；GIF 由 QMovie 解析，QImage 读首帧即可，静态图正常解码。
    // 关键：此处绝不调用 SystemParametersInfoW、不写 HKCU\Control Panel\Desktop。
    // Windows 原生桌面壁纸由用户自己控制，桌面壳只在自己的窗口里绘制背景。
    const QString suffix = QFileInfo(imagePath).suffix().toLower();
    if (suffix == QLatin1String("gif") || suffix == QLatin1String("apng")
        || suffix == QLatin1String("mng")) {
        QMovie probe(imagePath);
        return probe.isValid();
    }
    return !QImage(imagePath).isNull();
}

WallpaperSettingsDialog::WallpaperSettingsDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("壁纸设置"));
    setWindowModality(Qt::WindowModal);
    resize(500, 420);

    const WallpaperManager::Config cfg = WallpaperManager::loadConfig();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(12);

    auto* form = new QFormLayout();
    form->setLabelAlignment(Qt::AlignRight);

    auto* pathRow = new QWidget(this);
    auto* pathLayout = new QHBoxLayout(pathRow);
    pathLayout->setContentsMargins(0, 0, 0, 0);
    m_pathEdit = new QLineEdit(cfg.path, pathRow);
    m_pathEdit->setPlaceholderText(QStringLiteral("选择一张图片作为桌面背景"));
    auto* browse = new QPushButton(QStringLiteral("浏览..."), pathRow);
    pathLayout->addWidget(m_pathEdit, 1);
    pathLayout->addWidget(browse);
    form->addRow(QStringLiteral("壁纸图片:"), pathRow);

    m_styleCombo = new QComboBox(this);
    m_styleCombo->addItem(QStringLiteral("填充 (Fill)"));
    m_styleCombo->addItem(QStringLiteral("适应 (Fit)"));
    m_styleCombo->addItem(QStringLiteral("拉伸 (Stretch)"));
    m_styleCombo->addItem(QStringLiteral("平铺 (Tile)"));
    m_styleCombo->addItem(QStringLiteral("居中 (Center)"));
    m_styleCombo->setCurrentIndex(qBound(0, cfg.style, m_styleCombo->count() - 1));
    form->addRow(QStringLiteral("显示方式:"), m_styleCombo);

    m_autoApply = new QCheckBox(QStringLiteral("启动时自动加载该背景（不影响 Windows 壁纸）"), this);
    m_autoApply->setChecked(cfg.autoApply);
    form->addRow(QString(), m_autoApply);

    root->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setMinimumHeight(210);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    m_preview->setText(QStringLiteral("（未选择图片）"));
    root->addWidget(m_preview, 1);

    m_tip = new QLabel(this);
    m_tip->setWordWrap(true);
    root->addWidget(m_tip);
    updatePreview();

    auto* buttons = new QDialogButtonBox(this);
    auto* applyBtn = buttons->addButton(QStringLiteral("应用"), QDialogButtonBox::ApplyRole);
    auto* cancelBtn = buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
    auto* okBtn = buttons->addButton(QStringLiteral("确定"), QDialogButtonBox::AcceptRole);
    Q_UNUSED(cancelBtn);
    root->addWidget(buttons);

    connect(browse, &QPushButton::clicked, this, &WallpaperSettingsDialog::chooseFile);
    connect(m_pathEdit, &QLineEdit::textChanged, this,
            &WallpaperSettingsDialog::updatePreview);
    connect(applyBtn, &QPushButton::clicked, this,
            &WallpaperSettingsDialog::onApplyClicked);
    connect(buttons, &QDialogButtonBox::accepted, this, &WallpaperSettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &WallpaperSettingsDialog::reject);
    Q_UNUSED(okBtn);
}

void WallpaperSettingsDialog::chooseFile() {
    const QString start = QFileInfo(m_pathEdit->text()).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("选择壁纸图片"),
        start.isEmpty() ? QDir::homePath() : start,
        QStringLiteral("图片文件 (*.jpg *.jpeg *.png *.bmp *.gif);;所有文件 (*.*)"));
    if (!path.isEmpty()) m_pathEdit->setText(QDir::toNativeSeparators(path));
}

void WallpaperSettingsDialog::updatePreview() {
    // 切换路径时先停掉上一张 GIF，避免多个 QMovie 同时跑。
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

bool WallpaperSettingsDialog::applyCurrent() const {
    WallpaperManager::Config cfg;
    cfg.path = QDir::fromNativeSeparators(m_pathEdit->text().trimmed());
    cfg.style = m_styleCombo->currentIndex();
    cfg.autoApply = m_autoApply->isChecked();
    WallpaperManager::saveConfig(cfg);

    if (cfg.path.isEmpty()) return true;
    if (!QFileInfo::exists(cfg.path)) {
        QMessageBox::warning(const_cast<WallpaperSettingsDialog*>(this),
                             QStringLiteral("壁纸设置"),
                             QStringLiteral("图片文件不存在，请重新选择。"));
        return false;
    }
    if (!WallpaperManager::apply(cfg.path, cfg.style)) {
        QMessageBox::warning(const_cast<WallpaperSettingsDialog*>(this),
                             QStringLiteral("壁纸设置"),
                             QStringLiteral("设置壁纸失败，请换一张图片试试。"));
        return false;
    }
    // applyCurrent 是 const 成员函数，信号是非 const 的，这里显式去掉 const。
    emit const_cast<WallpaperSettingsDialog*>(this)->wallpaperApplied();
    return true;
}

void WallpaperSettingsDialog::onApplyClicked() {
    applyCurrent();
}

void WallpaperSettingsDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    if (m_previewMovie) {
        // 只改缩放尺寸，不重建 QMovie，避免动画从头播放。
        m_previewMovie->setScaledSize(m_preview->size() - QSize(8, 8));
    } else {
        updatePreview();
    }
}

void WallpaperSettingsDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    // 和主窗口一样不进任务栏： minimized 后只保留托盘图标（向日葵模式）
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex &= ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
}

void WallpaperSettingsDialog::accept() {
    if (applyCurrent()) QDialog::accept();
}
