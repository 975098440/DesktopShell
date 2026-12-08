#pragma once

#include <QOpenGLWidget>
#include <QOpenGLFunctions_3_3_Core>

#include <QHash>
#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>

class QOpenGLShaderProgram;
class QOpenGLTexture;

/**
 * GPU 背景合成层。
 *
 * 商业化渲染架构的核心：把桌面壁纸 + 16 路分组背景全部作为 GPU 纹理常驻显存，
 * 圆角裁剪、cover 缩放、压暗渐变统一在 GLSL 片元着色器里完成。
 *
 * 对比旧路径（QPainter 软件合成 17 路）：
 *  - 旧：GIF 帧 → QImage(CPU) → QPixmap → QPainter 圆角裁剪/半透明/抗锯齿 → 屏幕
 *  - 新：GIF 帧 → 纹理上传(glTexSubImage2D) → shader 一次合成 → 屏幕
 *
 * 每帧 CPU 只做一次纹理上传，合成由 GPU 并行完成，17 路动图不再线性吃 CPU。
 *
 * 纹理按稳定 key 索引（壁纸为 "__wallpaper__"，分组为 spec id）。
 * 帧更新只重传对应纹理；分组布局变化只改 uniform，不重传纹理。
 */
class GpuBackgroundLayer : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core {
    Q_OBJECT
public:
    explicit GpuBackgroundLayer(QWidget* parent = nullptr);
    ~GpuBackgroundLayer() override;

    // 壁纸：整屏 cover 绘制
    void setWallpaper(const QImage& frame);

    // 分组背景：圆角卡片内 cover 绘制 + 压暗
    void setGroupBackground(const QString& key, const QImage& frame,
                            const QRect& rect, int radius);
    void removeGroupBackground(const QString& key);
    void clearGroupBackgrounds();

    // 分组位置/尺寸变化时只更新几何，不重传纹理
    void setGroupRect(const QString& key, const QRect& rect, int radius);
    bool hasGroup(const QString& key) const { return m_layers.contains(key); }

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

private:
    struct Layer {
        QOpenGLTexture* texture = nullptr;
        QRect rect;
        int radius = 12;
        bool dirtyGeometry = true;
    };

    QOpenGLShaderProgram* m_program = nullptr;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;
    QHash<QString, Layer> m_layers;
    QImage m_wallpaper;
    bool m_wallpaperDirty = false;
    int  m_textureUnit = 0;
};
