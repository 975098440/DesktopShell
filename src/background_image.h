#pragma once

#include <QObject>
#include <QPixmap>
#include <QSize>
#include <QString>

class QMovie;
class QTimer;
class QMediaPlayer;
class QVideoSink;

/**
 * 静态图片 / 动图（GIF、APNG、MNG）的统一背景源。
 *
 * - 静态图：解码一次并缓存 QPixmap。
 * - 动图（GIF/APNG/MNG）：用 QMovie 解码；frameChanged 经 QTimer 节流后发 changed()。
 * - 视频（MP4/WebM）：用 QMediaPlayer + QVideoSink，走系统 Media Foundation
 *   硬解；videoFrameChanged 经同一节流器发 changed()。相比 QMovie 的 CPU
 *   软解，这是商业化渲染的核心：解码在 GPU，UI 线程只拿解码后的帧。
 * - 缩放缓存：scaledFrame(size, mode) 按「目标尺寸 + 当前帧号」缓存缩放结果，
 *   同一帧被重复绘制（拖动分组时全屏 update）时不再反复做 Smooth 缩放。
 * - 暂停：setPaused() 用于拖动/缩放期间冻结动画，最后一帧保持可见。
 *
 * 分组背景与动态壁纸共用这个类，避免两处各自管理 QMovie 生命周期。
 */
class BackgroundImage : public QObject {
    Q_OBJECT
public:
    explicit BackgroundImage(QObject* parent = nullptr);
    ~BackgroundImage() override;

    void    setPath(const QString& path);
    QString path() const { return m_path; }
    bool    isNull() const;
    bool    isAnimated() const { return m_movie != nullptr; }
    QPixmap currentPixmap() const;

    // 当前帧按 size + mode 缩放后的结果，带缓存；拖动/静止时复用。
    QPixmap scaledFrame(const QSize& size, Qt::AspectRatioMode mode);

    // 拖动/缩放分组期间冻结动画。暂停时用最后一帧绘制，并临时切到
    // FastTransformation 缩放（尺寸每帧都在变，Smooth 会卡）；恢复后清缓存。
    void setPaused(bool paused);
    bool isPaused() const { return m_paused; }

    // 全屏壁纸缩放：Smooth 对 2560x1440 每帧代价很高，GIF 放大视觉差异小，
    // 可切到 Fast 显著降低 CPU。分组卡片小图保持 Smooth。
    void setPreferFastScale(bool fast) { m_preferFast = fast; clearScaleCache(); }

    // 帧通知间隔：壁纸体积大，降到 8fps 可显著省力；分组小图保持 12fps。
    // 必须在 setPath() 之前调用。
    void setNotifyInterval(int ms);

    // QMovie 播放速度百分比（100=正常）。壁纸降到 70 可让解码本身也变慢。
    // 必须在 setPath() 之前调用。
    void setPlaybackSpeed(int percent) { m_speed = percent; }

signals:
    void changed();

private:
    QString m_path;
    QPixmap m_still;
    QMovie* m_movie = nullptr;

    // 视频硬解路径（Qt Multimedia；Windows 上由 Media Foundation 解码）
    QMediaPlayer* m_player = nullptr;
    QVideoSink*   m_videoSink = nullptr;
    QPixmap       m_videoFrame;          // 当前视频帧缓存（供 QPainter 直接绘制）
    int           m_videoFrameId = 0;    // 帧序号，用于缩放缓存失效判断

    QTimer* m_changedTimer = nullptr;   // 帧通知节流（壁纸 8fps / 分组 12fps）
    int     m_notifyIntervalMs = 80;
    int     m_speed = 100;
    bool    m_paused = false;
    bool    m_fastScale = false;
    bool    m_preferFast = false;

    // 缩放缓存
    QSize              m_cacheSize;
    Qt::AspectRatioMode m_cacheMode = Qt::KeepAspectRatio;
    int                m_cacheFrame = -1;
    QPixmap            m_cacheScaled;

    int currentFrameNumber() const;
    void clearScaleCache();
    void releaseMovie();
    void releaseVideo();
};
