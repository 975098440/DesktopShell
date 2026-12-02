#include "hot_search.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSettings>
#include <QStringList>
#include <QUrl>

#include <windows.h>
#include <winhttp.h>

// 必须在 windows.h 之后包含：解除 ERROR/DEBUG 宏冲突
#include "logger_adapter.h"

#include <algorithm>
#include <cstdlib>

namespace {

QString settingsFilePath() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

// 把热度数字/描述转成简短显示文本
QString formatHot(const QJsonObject& obj) {
    // 知乎直接给描述，如 "2439 万热度"
    const QJsonValue desc = obj.value(QLatin1String("hot_value_desc"));
    if (desc.isString() && !desc.toString().isEmpty()) return desc.toString();

    const QJsonValue v = obj.value(QLatin1String("hot_value"));
    if (v.isString() || v.isDouble()) {
        const QString s = v.isString() ? v.toString()
                                       : QString::number(v.toDouble(), 'f', 0);
        bool ok = false;
        const qlonglong n = s.toLongLong(&ok);
        if (ok && n > 0) {
            if (n >= 100000000) return QStringLiteral("%1亿").arg(n / 100000000.0, 0, 'f', 1);
            if (n >= 10000)     return QStringLiteral("%1万").arg(n / 10000.0, 0, 'f', 1);
            return QString::number(n);
        }
        return s;
    }

    const QJsonValue hot = obj.value(QLatin1String("hot"));
    if (hot.isString() && !hot.toString().isEmpty()) return hot.toString();
    if (hot.isDouble()) return QString::number(hot.toDouble(), 'f', 0);
    return QString();
}

QString fieldString(const QJsonObject& obj, const char* primary,
                    const char* fallback = nullptr) {
    const QJsonValue a = obj.value(QLatin1String(primary));
    if (a.isString() && !a.toString().isEmpty()) return a.toString();
    if (a.isDouble()) return QString::number(a.toDouble(), 'f', 0);
    if (fallback) {
        const QJsonValue b = obj.value(QLatin1String(fallback));
        if (b.isString() && !b.toString().isEmpty()) return b.toString();
    }
    return QString();
}

// WinHTTP 同步 GET；返回 false 时 errorText 给出失败原因
bool httpGet(const QString& urlString, QByteArray& out, QString& errorText) {
    const QUrl url(urlString);
    if (!url.isValid() || url.host().isEmpty()) {
        errorText = QStringLiteral("无效 URL");
        return false;
    }

    const bool https = url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;
    const INTERNET_PORT port = static_cast<INTERNET_PORT>(
        url.port(https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT));

    // 直连（网络已验证可用；避免依赖系统代理配置）
    HINTERNET hSession = ::WinHttpOpen(L"DesktopShell/1.0",
                                       WINHTTP_ACCESS_TYPE_NO_PROXY,
                                       WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        errorText = QStringLiteral("WinHttpOpen 失败 %1").arg(::GetLastError());
        return false;
    }
    ::WinHttpSetTimeouts(hSession, 5000, 5000, 10000, 15000);

    const std::wstring host = url.host().toStdWString();
    HINTERNET hConnect = ::WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        errorText = QStringLiteral("WinHttpConnect 失败 %1").arg(::GetLastError());
        ::WinHttpCloseHandle(hSession);
        return false;
    }

    QString path = url.path();
    if (!url.query().isEmpty()) path += QChar('?') + url.query();
    const std::wstring wpath = path.toStdWString();

    HINTERNET hRequest = ::WinHttpOpenRequest(
        hConnect, L"GET", wpath.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        https ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest) {
        errorText = QStringLiteral("WinHttpOpenRequest 失败 %1").arg(::GetLastError());
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return false;
    }

    // 部分节点对无 UA 请求限流，显式带上浏览器 UA
    ::WinHttpAddRequestHeaders(hRequest,
        L"User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64)\r\n",
        static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD_IF_NEW);
    ::WinHttpAddRequestHeaders(hRequest,
        L"Accept: application/json, text/plain, */*\r\n",
        static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD_IF_NEW);

    bool ok = ::WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) ok = ::WinHttpReceiveResponse(hRequest, nullptr);

    if (!ok) {
        errorText = QStringLiteral("WinHttpSendRequest 失败 %1").arg(::GetLastError());
        ::WinHttpCloseHandle(hRequest);
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD status = 0;
    DWORD size = sizeof(status);
    ::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_NO_HEADER_INDEX, &status, &size, nullptr);
    if (status < 200 || status >= 300) {
        errorText = QStringLiteral("HTTP 状态 %1").arg(status);
        ::WinHttpCloseHandle(hRequest);
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return false;
    }

    out.clear();
    DWORD bytesRead = 0;
    char buffer[8192];
    do {
        bytesRead = 0;
        if (!::WinHttpReadData(hRequest, buffer, sizeof(buffer), &bytesRead)) break;
        if (bytesRead > 0) out.append(buffer, static_cast<int>(bytesRead));
    } while (bytesRead > 0);

    ::WinHttpCloseHandle(hRequest);
    ::WinHttpCloseHandle(hConnect);
    ::WinHttpCloseHandle(hSession);
    return true;
}

} // namespace

// ---------------------------------------------------------------- 配置
QStringList HotSearchFetcher::configuredPlatforms() {
    QSettings s(settingsFilePath(), QSettings::IniFormat);
    const QStringList def { QStringLiteral("weibo"),
                            QStringLiteral("zhihu"),
                            QStringLiteral("toutiao") };
    const QStringList list =
        s.value(QLatin1String("hotSearch/platforms"), def).toStringList();
    QStringList out;
    for (const QString& p : list) {
        const QString id = p.trimmed().toLower();
        if (!id.isEmpty() && !out.contains(id)) out.append(id);
    }
    return out;
}

bool HotSearchFetcher::isEnabled() {
    QSettings s(settingsFilePath(), QSettings::IniFormat);
    return s.value(QLatin1String("hotSearch/enabled"), true).toBool();
}

int HotSearchFetcher::defaultLimit() {
    QSettings s(settingsFilePath(), QSettings::IniFormat);
    return std::clamp(s.value(QLatin1String("hotSearch/limit"), 8).toInt(), 1, 50);
}

int HotSearchFetcher::refreshMinutes() {
    QSettings s(settingsFilePath(), QSettings::IniFormat);
    return std::clamp(s.value(QLatin1String("hotSearch/refreshMinutes"), 30).toInt(), 1, 1440);
}

QString HotSearchFetcher::platformTitle(const QString& id) {
    if (id == QLatin1String("weibo"))   return QStringLiteral("微博热搜");
    if (id == QLatin1String("zhihu"))   return QStringLiteral("知乎热榜");
    if (id == QLatin1String("toutiao")) return QStringLiteral("头条热点");
    if (id == QLatin1String("douyin"))  return QStringLiteral("抖音热点");
    if (id == QLatin1String("bilibili"))return QStringLiteral("B站热门");
    if (id == QLatin1String("baidu"))   return QStringLiteral("百度热搜");
    return id;
}

QString HotSearchFetcher::platformColor(const QString& id) {
    if (id == QLatin1String("weibo"))   return QStringLiteral("#ef5350");
    if (id == QLatin1String("zhihu"))   return QStringLiteral("#42a5f5");
    if (id == QLatin1String("toutiao")) return QStringLiteral("#ffa726");
    if (id == QLatin1String("douyin"))  return QStringLiteral("#ab47bc");
    if (id == QLatin1String("bilibili"))return QStringLiteral("#29b6f6");
    if (id == QLatin1String("baidu"))   return QStringLiteral("#5c6bc0");
    return QStringLiteral("#78909c");
}

QString HotSearchFetcher::cacheFilePath() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/hotsearch_cache.json");
}

QVector<HotTopic> HotSearchFetcher::loadCache() const {
    QVector<HotTopic> out;
    QFile f(cacheFilePath());
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isArray()) return out;
    for (const QJsonValue& v : doc.array()) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        HotTopic t;
        t.platform = o.value(QLatin1String("platform")).toString();
        t.title    = o.value(QLatin1String("title")).toString();
        t.url      = o.value(QLatin1String("url")).toString();
        t.hotText  = o.value(QLatin1String("hotText")).toString();
        t.rank     = o.value(QLatin1String("rank")).toInt();
        if (!t.title.isEmpty()) out.append(t);
    }
    return out;
}

void HotSearchFetcher::saveCache(const QVector<HotTopic>& topics) const {
    QJsonArray arr;
    for (const HotTopic& t : topics) {
        QJsonObject o;
        o.insert(QLatin1String("platform"), t.platform);
        o.insert(QLatin1String("title"), t.title);
        o.insert(QLatin1String("url"), t.url);
        o.insert(QLatin1String("hotText"), t.hotText);
        o.insert(QLatin1String("rank"), t.rank);
        arr.append(o);
    }
    QFile f(cacheFilePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
        f.close();
    }
}

QVector<HotTopic> HotSearchFetcher::parseJson(const QString& platform,
                                               const QByteArray& bytes,
                                               int limit) {
    QVector<HotTopic> out;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) {
        LOG_WARNING << "热搜 JSON 解析失败 platform=" << platform.toStdString();
        return out;
    }
    const QJsonObject root = doc.object();
    const QJsonValue code = root.value(QLatin1String("code"));
    if (code.isDouble() && code.toInt() != 200) {
        LOG_WARNING << "热搜 API 返回错误 platform=" << platform.toStdString()
                    << " message=" << root.value(QLatin1String("message")).toString().toStdString();
        return out;
    }

    const QJsonValue dataValue = root.value(QLatin1String("data"));
    // 兼容 data 为数组或 { list: [...] }
    QJsonArray arr;
    if (dataValue.isArray()) arr = dataValue.toArray();
    else if (dataValue.isObject())
        arr = dataValue.toObject().value(QLatin1String("list")).toArray();

    int rank = 0;
    for (const QJsonValue& v : arr) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        HotTopic t;
        t.platform = platform;
        t.title = fieldString(o, "title", "word");
        if (t.title.isEmpty()) continue;
        t.url = fieldString(o, "link", "url");
        t.hotText = formatHot(o);
        t.rank = ++rank;
        out.append(t);
        if (out.size() >= limit) break;
    }
    return out;
}

QVector<HotTopic> HotSearchFetcher::fetchOne(const QString& platform, int limit) {
    const QString url = QStringLiteral("https://60s.viki.moe/v2/%1").arg(platform);
    LOG_INFO << "开始抓取热搜 platform=" << platform.toStdString()
             << " url=" << url.toStdString();

    QByteArray bytes;
    QString errorText;
    if (!httpGet(url, bytes, errorText)) {
        LOG_ERROR << "抓取失败 platform=" << platform.toStdString()
                  << " error=" << errorText.toStdString();
        return QVector<HotTopic>();
    }

    QVector<HotTopic> topics = parseJson(platform, bytes, limit);
    LOG_INFO << "抓取完成 platform=" << platform.toStdString()
             << " count=" << topics.size();
    return topics;
}

void HotSearchFetcher::workerRun(QStringList platforms) {
    const int limit = defaultLimit();
    QVector<QVector<HotTopic>> results(platforms.size());

    // 每个平台一个工作线程并发抓取
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(platforms.size()));
    for (int i = 0; i < platforms.size(); ++i) {
        const QString platform = platforms[i];
        workers.emplace_back([this, platform, limit, &results, i] {
            if (m_stop.load()) return;
            results[static_cast<size_t>(i)] = fetchOne(platform, limit);
        });
    }
    for (std::thread& t : workers) {
        if (t.joinable()) t.join();
    }

    QVector<HotTopic> merged;
    for (const QVector<HotTopic>& r : results) merged.append(r);

    if (!m_stop.load()) {
        // 跨线程投递到 UI 线程，避免直接跨线程改 UI 状态
        QMetaObject::invokeMethod(this, [this, merged] {
            emit finished(merged);
        }, Qt::QueuedConnection);
    }
    m_running.store(false);
}

HotSearchFetcher::HotSearchFetcher(QObject* parent) : QObject(parent) {}

HotSearchFetcher::~HotSearchFetcher() {
    stop();
}

void HotSearchFetcher::fetch() {
    if (!isEnabled()) {
        LOG_INFO << "热搜功能已在配置中关闭";
        return;
    }
    if (m_running.load()) {
        LOG_INFO << "上一轮热搜抓取尚未结束，跳过本次请求";
        return;
    }

    // 上一轮已跑完但线程对象仍未回收：必须先 join，否则给 joinable 的
    // std::thread 赋值会直接 std::terminate（连续点刷新按钮会崩）。
    if (m_worker.joinable()) m_worker.join();

    const QStringList platforms = configuredPlatforms();
    if (platforms.isEmpty()) {
        LOG_WARNING << "未配置任何热搜平台";
        return;
    }

    m_running.store(true);
    m_stop.store(false);
    LOG_INFO << "启动热搜抓取线程，平台数=" << platforms.size();
    m_worker = std::thread(&HotSearchFetcher::workerRun, this, platforms);
}

void HotSearchFetcher::stop() {
    m_stop.store(true);
    if (m_worker.joinable()) m_worker.join();
    m_running.store(false);
}
