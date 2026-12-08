#include "background_image.h"

#include <QFileInfo>
#include <QMovie>
#include <QTimer>
#include <QUrl>

#include <QMediaPlayer>
#include <QVideoFrame>
#include <QVideoSink>

#include "logger_adapter.h"

namespace {
// 动态背景的刷新上限：12fps 对壁纸/卡片背景足够，且明显降低 UI 线程压力。
constexpr int kChangedIntervalMs = 80;
}

BackgroundImage::BackgroundImage(QObject* parent) : QObject(parent) {
    m_changedTimer = new QTimer(this);
    m_changedTimer->setSingleShot(true);
    m_changedTimer->setInterval(m_notifyIntervalMs);
    connect(m_changedTimer, &QTimer::timeout, this, [this] { emit changed(); });
}

void BackgroundImage::setNotifyInterval(int ms) {
    m_notifyIntervalMs = ms;
    if (m_changedTimer) m_changedTimer->setInterval(ms);
}

BackgroundImage::~BackgroundImage() {
    releaseMovie();
    releaseVideo();
}

void BackgroundImage::releaseMovie() {
    if (m_movie) {
        m_movie->stop();
        m_movie->deleteLater();
        m_movie = nullptr;
    }
}

void BackgroundImage::releaseVideo() {
    if (m_player) {
        m_player->stop();
        m_player->deleteLater();
        m_player = nullptr;
    }
    if (m_videoSink) {
        m_videoSink->deleteLater();
        m_videoSink = nullptr;
    }
    m_videoFrame = QPixmap();
    m_videoFrameId = 0;
}

void BackgroundImage::clearScaleCache() {
    m_cacheScaled = QPixmap();
    m_cacheFrame = -1;
    m_cacheSize = QSize();
}

int BackgroundImage::currentFrameNumber() const {
    if (m_movie) return m_movie->currentFrameNumber();
    if (m_player) return m_videoFrameId;
    return 0;
}

void BackgroundImage::setPath(const QString& path) {
    if (m_path == path) return;

    releaseMovie();
    releaseVideo();
    m_changedTimer->stop();
    clearScaleCache();
    m_still = QPixmap();
    m_path = path;

    if (path.isEmpty() || !QFileInfo::exists(path)) {
        emit changed();
        return;
    }

    const QString suffix = QFileInfo(path).suffix().toLower();

    // 视频路径：QMediaPlayer 走系统 Media Foundation 硬解，UI 线程只做一次
    // QImage→QPixmap 转换（GPU 解码帧到 CPU 的一次拷贝），不再有 QMovie 的
    // 逐帧 LZW 软解 + 全尺寸 BGRA 位图。这是 16 路动图卡顿的根治方案。
    if (suffix == QLatin1String("mp4") || suffix == QLatin1String("webm")
        || suffix == QLatin1String("mkv")) {
        auto* player = new QMediaPlayer(this);
        auto* sink = new QVideoSink(this);
        player->setVideoSink(sink);

        connect(sink, &QVideoSink::videoFrameChanged, this,
                [this](const QVideoFrame& frame) {
            if (!frame.isValid()) {
                LOG_WARNING << "视频帧无效";
                return;
            }
            const QImage img = frame.toImage();
            if (img.isNull()) {
                LOG_WARNING << "视频帧转 QImage 失败";
                return;
            }
            if (m_videoFrameId == 0) {
                LOG_INFO << "视频首帧到达 size=" << img.width() << "x" << img.height();
            }
            m_videoFrame = QPixmap::fromImage(img);
            ++m_videoFrameId;
            if (!m_changedTimer->isActive()) m_changedTimer->start();
        });
        connect(player, &QMediaPlayer::errorOccurred, this,
                [this](QMediaPlayer::Error err, const QString& msg) {
            LOG_WARNING << "视频背景解码失败 err=" << (int)err
                        << " msg=" << msg.toStdString();
        });
        connect(player, &QMediaPlayer::playbackStateChanged, this,
                [this](QMediaPlayer::PlaybackState st) {
            LOG_INFO << "视频播放状态变化 state=" << (int)st
                     << " path=" << m_path.toStdString();
        });
        connect(player, &QMediaPlayer::mediaStatusChanged, this,
                [this](QMediaPlayer::MediaStatus st) {
            LOG_INFO << "视频媒体状态变化 status=" << (int)st
                     << " path=" << m_path.toStdString();
        });

        player->setSource(QUrl::fromLocalFile(path));
        player->setLoops(QMediaPlayer::Infinite);
        m_player = player;
        m_videoSink = sink;
        player->play();

        LOG_INFO << "视频背景已加载（硬解） path=" << path.toStdString();
        emit changed();
        return;
    }

    // 只有动图格式才走 QMovie，静态图直接缓存 QPixmap，避免无谓的定时器。
    if (suffix == QLatin1String("gif") || suffix == QLatin1String("apng")
        || suffix == QLatin1String("mng")) {
        auto* movie = new QMovie(path, QByteArray(), this);
        if (movie->isValid()) {
            m_movie = movie;
            // Qt 6 的 QMovie 内部已缓存帧，循环播放无需重复解码。
            // frameChanged 每帧只触发一次；updated 在解码过程中可能多次触发。
            // 再用单次定时器把通知压到 ~12fps，避免高频 GIF 打满 UI 线程。
            connect(m_movie, &QMovie::frameChanged, this, [this] {
                if (!m_changedTimer->isActive()) m_changedTimer->start();
            });
            m_still = m_movie->currentPixmap();
            if (m_speed != 100) m_movie->setSpeed(m_speed);
            m_movie->start();
            LOG_INFO << "动图背景已加载 path=" << path.toStdString();
            emit changed();
            return;
        }
        LOG_WARNING << "动图解码失败，按静态图处理 path=" << path.toStdString();
        movie->deleteLater();
    }

    m_still = QPixmap(path);
    emit changed();
}

bool BackgroundImage::isNull() const {
    if (m_player) return m_videoFrame.isNull();
    return m_movie ? m_movie->currentPixmap().isNull() : m_still.isNull();
}

QPixmap BackgroundImage::currentPixmap() const {
    if (m_player) {
        if (!m_videoFrame.isNull()) return m_videoFrame;
        return m_still;
    }
    if (m_movie && m_movie->state() != QMovie::NotRunning) {
        const QPixmap pm = m_movie->currentPixmap();
        if (!pm.isNull()) return pm;
    }
    return m_still;
}

QPixmap BackgroundImage::scaledFrame(const QSize& size,
                                     Qt::AspectRatioMode mode) {
    if (size.isEmpty()) return QPixmap();

    const int frame = currentFrameNumber();
    // 帧未变、尺寸未变、模式未变 → 复用上次缩放结果。
    // 暂停期间只画冻结帧，这个缓存几乎每次都命中。
    if (!m_cacheScaled.isNull() && m_cacheFrame == frame
        && m_cacheSize == size && m_cacheMode == mode) {
        return m_cacheScaled;
    }

    const QPixmap src = currentPixmap();
    if (src.isNull()) return QPixmap();

    m_cacheScaled = src.scaled(
        size, mode,
        (m_fastScale || m_preferFast)
            ? Qt::FastTransformation : Qt::SmoothTransformation);
    m_cacheFrame = frame;
    m_cacheSize = size;
    m_cacheMode = mode;
    return m_cacheScaled;
}

void BackgroundImage::setPaused(bool paused) {
    if (m_paused == paused) return;
    m_paused = paused;
    m_fastScale = paused;

    if (m_player) {
        if (paused) {
            m_player->pause();
            m_changedTimer->stop();
        } else {
            m_player->play();
            clearScaleCache();
        }
    }
    if (m_movie) {
        if (paused) {
            m_movie->setPaused(true);
            m_changedTimer->stop();
        } else {
            m_movie->setPaused(false);
            clearScaleCache();   // 恢复后回到 Smooth 缩放
        }
    }
}
