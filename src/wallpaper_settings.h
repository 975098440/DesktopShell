#pragma once

#include <QDialog>
#include <QString>

class QLineEdit;
class QComboBox;
class QCheckBox;
class QLabel;
class QResizeEvent;
class QShowEvent;

/**
 * 壁纸设置弹窗 + 壁纸配置读写/应用。
 *
 * 配置保存在 desktop_layout.ini 的 [wallpaper] 段：
 *   path      原始图片路径
 *   style     填充方式索引（0 填充 / 1 适应 / 2 拉伸 / 3 平铺 / 4 居中）
 *   autoApply 启动时是否自动覆盖系统壁纸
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

    // 把图片转成 BMP 后调用 SystemParametersInfoW 设置壁纸；
    // 同时写入 HKCU\Control Panel\Desktop 的 WallpaperStyle / TileWallpaper。
    static bool apply(const QString& imagePath, int style);
};

class WallpaperSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit WallpaperSettingsDialog(QWidget* parent = nullptr);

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
};
