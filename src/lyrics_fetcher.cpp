#include "lyrics_fetcher.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QTimer>
#include <QCryptographicHash>
#include <QtConcurrent/QtConcurrent>
#include <QFutureWatcher>

#include <algorithm>

#include "logger_adapter.h"

namespace {

QString cacheDir() {
    return QCoreApplication::applicationDirPath() + QLatin1String("/lyrics_cache");
}

QString cachePath(const QString& query) {
    const QByteArray key = QCryptographicHash::hash(query.toUtf8(),
                                                    QCryptographicHash::Md5).toHex();
    return cacheDir() + QLatin1String("/") + QString::fromLatin1(key) + QLatin1String(".txt");
}

// 解析 LRC 文本：[mm:ss.xx]歌词  ... 支持一行多个时间戳
QVector<LyricLine> parseLrc(const QString& lrc) {
    static const QRegularExpression re(
        QStringLiteral("\\[(\\d{1,3}):(\\d{2}(?:\\.\\d{1,3})?)\\]"));
    QVector<LyricLine> out;
    const QStringList lines = lrc.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        QString text = line.trimmed();
        QRegularExpressionMatchIterator it = re.globalMatch(text);
        QVector<qint64> stamps;
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const int min = m.captured(1).toInt();
            const double sec = m.captured(2).toDouble();
            stamps.append(static_cast<qint64>(min * 60000 + sec * 1000));
            // 去掉所有时间戳标签，剩下的就是歌词正文
            text = text.left(m.capturedStart()) + text.mid(m.capturedEnd());
        }
        if (stamps.isEmpty()) continue;
        text = text.trimmed();
        for (qint64 t : stamps) {
            out.append(LyricLine{ t, text });
        }
    }
    std::sort(out.begin(), out.end(), [](const LyricLine& a, const LyricLine& b) {
        return a.timeMs < b.timeMs;
    });
    return out;
}

// 把查询串拆成 歌名 + 歌手，用于在线搜索
QString searchQuery(const QString& query) {
    return QString(query).replace(QLatin1String(" - "), QLatin1String(" ")).trimmed();
}

// 同步 HTTP GET（工作线程里调用）
QByteArray httpGet(const QString& urlStr) {
    QNetworkAccessManager mgr;
    QNetworkRequest req{QUrl(urlStr)};
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QVariant(QStringLiteral("Mozilla/5.0")));
    QNetworkReply* reply = mgr.get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const QByteArray data = reply->readAll();
    reply->deleteLater();
    return data;
}

LyricsData doFetch(const QString& query) {
    LyricsData result;
    result.title = query;

    // 1) 在线搜索拿 song id
    const QString sUrl = QStringLiteral(
        "https://music.163.com/api/search/get?type=1&limit=5&s=")
        + QString::fromUtf8(QUrl::toPercentEncoding(searchQuery(query)));
    const QByteArray sData = httpGet(sUrl);
    QJsonDocument sDoc = QJsonDocument::fromJson(sData);
    QJsonObject sObj = sDoc.object().value(QLatin1String("result")).toObject();
    QJsonArray songs = sObj.value(QLatin1String("songs")).toArray();
    if (songs.isEmpty()) {
        LOG_WARNING << "[Lyrics] 搜索无结果 query=" << query.toStdString();
        return result;
    }
    // 优先选歌名完全匹配、歌手名也出现在查询串里的那条
    int songId = 0;
    for (const QJsonValue& v : songs) {
        QJsonObject song = v.toObject();
        const QString name = song.value(QLatin1String("name")).toString();
        QStringList artists;
        for (const QJsonValue& a : song.value(QLatin1String("artists")).toArray())
            artists.append(a.toObject().value(QLatin1String("name")).toString());
        const bool nameOk = query.contains(name, Qt::CaseInsensitive);
        const bool artistOk = artists.isEmpty() ||
            std::any_of(artists.begin(), artists.end(), [&](const QString& a) {
                return query.contains(a, Qt::CaseInsensitive);
            });
        if (nameOk && artistOk) {
            songId = song.value(QLatin1String("id")).toInt();
            break;
        }
    }
    if (songId == 0) songId = songs.first().toObject().value(QLatin1String("id")).toInt();
    if (songId == 0) return result;

    // 2) 拉 LRC
    const QString lUrl = QStringLiteral(
        "https://music.163.com/api/song/lyric?os=pc&lv=1&kv=1&tv=-1&id=")
        + QString::number(songId);
    const QByteArray lData = httpGet(lUrl);
    QJsonDocument lDoc = QJsonDocument::fromJson(lData);
    const QString lrc = lDoc.object()
        .value(QLatin1String("lrc")).toObject()
        .value(QLatin1String("lyric")).toString();
    if (lrc.isEmpty() || lrc.contains(QLatin1String("暂无歌词"))) {
        LOG_WARNING << "[Lyrics] 无歌词 songId=" << songId;
        return result;
    }

    result.lines = parseLrc(lrc);
    if (!result.valid()) return result;

    // 3) 写本地缓存
    QDir().mkpath(cacheDir());
    QFile f(cachePath(query));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QByteArray out;
        for (const LyricLine& line : result.lines) {
            out += QStringLiteral("%1\t%2\n").arg(line.timeMs).arg(line.text).toUtf8();
        }
        f.write(out);
        f.close();
    }
    LOG_INFO << "[Lyrics] 抓取完成 query=" << query.toStdString()
             << " lines=" << result.lines.size();
    return result;
}

} // namespace

LyricsFetcher::LyricsFetcher(QObject* parent) : QObject(parent) {}

LyricsData LyricsFetcher::loadCache(const QString& query) const {
    LyricsData result;
    result.title = query;
    QFile f(cachePath(query));
    if (!f.open(QIODevice::ReadOnly)) return result;
    const QStringList lines = QString::fromUtf8(f.readAll())
        .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QStringList parts = line.split(QLatin1Char('\t'), Qt::KeepEmptyParts);
        if (parts.size() >= 2) {
            result.lines.append(LyricLine{ parts[0].toLongLong(), parts[1] });
        }
    }
    return result;
}

void LyricsFetcher::fetch(const QString& query) {
    if (query.isEmpty() || m_pending.contains(query)) return;
    m_pending.insert(query, true);

    auto* watcher = new QFutureWatcher<LyricsData>(this);
    connect(watcher, &QFutureWatcher<LyricsData>::finished, this,
            [this, watcher, query]() {
        const LyricsData data = watcher->result();
        m_pending.remove(query);
        watcher->deleteLater();
        emit lyricsReady(data);
    });
    watcher->setFuture(QtConcurrent::run(doFetch, query));
}
