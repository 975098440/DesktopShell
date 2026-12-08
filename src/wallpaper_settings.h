#pragma once

#include <QDialog>
#include <QString>

class QLineEdit;
class QComboBox;
class QCheckBox;
class QLabel;
class QMovie;
class QResizeEvent;
class QShowEvent;

/**
 * 壁纸设置弹窗 + 壁纸配置读写/校验。
 *
 * 配置保存在 desktop_layout.ini 的 [wallpaper] 段：
 *   path      原始图片路径
 *   style     填充方式索引（0 填充 / 1 适应 / 2 拉伸 / 3 平铺 / 4 居中）
 *   autoApply 启动时是否自动加载该壁纸（只作用于桌面壳自身）
 *
 * 重要：本程序是覆盖在 Windows 桌面之上的半透明壳层，壁纸完全由桌面壳
 * 自绘（DesktopView::drawWallpaper）。这里绝不会调用 SystemParametersInfo
 * 或写入 HKCU\Control Panel\Desktop，因此 Windows 原生桌面壁纸保持不变。
 */
class WallpaperManager {
public:
    struct Config {
        QString path;
        int     style = 0;        // 见 WallpaperSettingsDialog 中的顺序
        bool    autoApply = false;
    };

    static QString settingsFile();
    static Config loadConfig();
    static void saveConfig(const Config& cfg);

    // 仅校验图片是否可用（存在且能解码）。不修改系统壁纸、不写任何注册表。
    // 真正绘制由 DesktopView 读取配置后完成，静态图与 GIF 都在壳层内呈现。
    static bool apply(const QString& imagePath, int style);
};

class WallpaperSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit WallpaperSettingsDialog(QWidget* parent = nullptr);

signals:
    // 设置已保存并应用，通知桌面壳立即重读壁纸（GIF 需要开始播放）
    void wallpaperApplied();

protected:
    void accept() override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private slots:
    void chooseFile();
    void onApplyClicked();

private:
    void updatePreview();
    bool applyCurrent() const;

    QLineEdit* m_pathEdit = nullptr;
    QComboBox* m_styleCombo = nullptr;
    QCheckBox* m_autoApply = nullptr;
    QLabel*    m_preview = nullptr;
    QLabel*    m_tip = nullptr;
    QMovie*    m_previewMovie = nullptr;
};
