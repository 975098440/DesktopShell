#include "group_source.h"
#include "hot_search.h"
#include "recent_items.h"
#include "music_watcher.h"
#include "group_settings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSettings>
#include <QStringList>

namespace {
QString settingsFile() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

QString lowerSuffix(const QString& path) {
    return QFileInfo(path).suffix().toLower();
}

QString searchSpecId(const QString& keyword) {
    const QByteArray hash = QCryptographicHash::hash(
        keyword.toUtf8(), QCryptographicHash::Md5);
    return QStringLiteral("search/") + QString::fromLatin1(hash.toHex());
}
} // namespace

// ================================================================ 分类来源
QString CategoryGroupSource::id() const {
    return QStringLiteral("category");
}

QString CategoryGroupSource::specIdFor(int cat) {
    return QStringLiteral("category/%1").arg(cat);
}

QStringList categoryExtensions(int cat) {
    static const char* const docs[] = {
        "doc","docx","xls","xlsx","ppt","pptx","pdf","txt","md","rtf",
        "csv","odt","ods","odp","wps","et","dps","tex","epub","mobi"
    };
    static const char* const imgs[] = {
        "jpg","jpeg","png","gif","bmp","tif","tiff","webp","svg","psd",
        "ico","heic","raw","cr2","ai"
    };
    static const char* const vids[] = {
        "mp4","avi","mkv","mov","wmv","flv","webm","m4v","mpg","mpeg",
        "3gp","ts","rmvb","rm"
    };
    static const char* const musics[] = {
        "mp3","wav","flac","aac","m4a","ogg","wma","ape","mid","midi"
    };
    static const char* const archives[] = {
        "zip","rar","7z","tar","gz","bz2","xz","iso","cab","jar"
    };
    static const char* const progs[] = {
        "exe","msi","lnk","bat","cmd","com","scr","app","msix","appx"
    };

    static QHash<int, QStringList> table;
    if (table.isEmpty()) {
        auto fill = [](const char* const* arr, int n) {
            QStringList l;
            for (int i = 0; i < n; ++i) l << QLatin1String(arr[i]);
            return l;
        };
        table[1] = fill(docs,     sizeof(docs)/sizeof(docs[0]));
        table[2] = fill(imgs,     sizeof(imgs)/sizeof(imgs[0]));
        table[3] = fill(vids,     sizeof(vids)/sizeof(vids[0]));
        table[4] = fill(musics,   sizeof(musics)/sizeof(musics[0]));
        table[5] = fill(archives, sizeof(archives)/sizeof(archives[0]));
        table[6] = fill(progs,    sizeof(progs)/sizeof(progs[0]));
    }
    return table.value(cat);
}

QString CategoryGroupSource::categoryName(int cat) {
    switch (cat) {
    case 0: return QStringLiteral("文件夹");
    case 1: return QStringLiteral("文档");
    case 2: return QStringLiteral("图片");
    case 3: return QStringLiteral("视频");
    case 4: return QStringLiteral("音乐");
    case 5: return QStringLiteral("压缩包");
    case 6: return QStringLiteral("程序");
    default: return QStringLiteral("其他");
    }
}

QColor CategoryGroupSource::categoryColor(int cat) {
    switch (cat) {
    case 0: return QColor(255, 183, 77);
    case 1: return QColor(66, 165, 245);
    case 2: return QColor(102, 187, 106);
    case 3: return QColor(171, 71, 188);
    case 4: return QColor(236, 64, 122);
    case 5: return QColor(38, 166, 154);
    case 6: return QColor(239, 83, 80);
    default: return QColor(144, 164, 174);
    }
}

int CategoryGroupSource::categoryFor(const QString& path) {
    if (QFileInfo(path).isDir()) return 0;
    const QString ext = lowerSuffix(path);
    for (int c = 1; c <= 6; ++c) {
        if (categoryExtensions(c).contains(ext)) return c;
    }
    return 7;
}

QVector<desktop::GroupSpec> CategoryGroupSource::specs() const {
    QVector<desktop::GroupSpec> out;
    out.reserve(kCount);
    for (int c = 0; c < kCount; ++c) {
        desktop::GroupSpec s;
        s.id = specIdFor(c);
        s.sourceId = id();
        s.title = categoryName(c);
        s.color = categoryColor(c);
        s.payload = c;
        out.append(s);
    }
    return out;
}

bool CategoryGroupSource::owns(const desktop::GroupSpec& spec,
                               const desktop::Item& item) const {
    const int cat = spec.payload.toInt();
    return categoryFor(item.path) == cat;
}

bool CategoryGroupSource::acceptsDrop() const {
    return true;
}

void CategoryGroupSource::assign(const QString& path, const QString& specId,
                                 desktop::Overrides& overrides) const {
    overrides.insert(path, specId);
}

void CategoryGroupSource::reset(const QString& path,
                                desktop::Overrides& overrides) const {
    overrides.remove(path);
}

// ================================================================ 搜索来源
QString SearchGroupSource::id() const {
    return QStringLiteral("search");
}

bool SearchGroupSource::hasConfiguredKeywords() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QStringLiteral("searchGroups/enabled"), false).toBool()
        && !s.value(QStringLiteral("searchGroups/keywords"), QStringList())
               .toStringList().isEmpty();
}

QVector<desktop::GroupSpec> SearchGroupSource::specs() const {
    QVector<desktop::GroupSpec> out;
    QSettings s(settingsFile(), QSettings::IniFormat);
    if (!s.value(QStringLiteral("searchGroups/enabled"), false).toBool())
        return out;

    const QStringList keywords =
        s.value(QStringLiteral("searchGroups/keywords"), QStringList())
         .toStringList();
    static const QColor palette[] = {
        QColor(124, 179, 255), QColor(255, 202, 40),
        QColor(129, 212, 250), QColor(206, 147, 216)
    };
    int i = 0;
    for (const QString& kw : keywords) {
        if (kw.trimmed().isEmpty()) continue;
        desktop::GroupSpec spec;
        spec.id = searchSpecId(kw);
        spec.sourceId = id();
        spec.title = QStringLiteral("搜索: %1").arg(kw);
        spec.color = palette[i % (sizeof(palette)/sizeof(palette[0]))];
        spec.payload = kw;
        out.append(spec);
        ++i;
    }
    return out;
}

bool SearchGroupSource::owns(const desktop::GroupSpec& spec,
                             const desktop::Item& item) const {
    const QString kw = spec.payload.toString();
    return item.name.contains(kw, Qt::CaseInsensitive)
        || item.path.contains(kw, Qt::CaseInsensitive);
}

bool SearchGroupSource::acceptsDrop() const {
    return false;   // 搜索组是自动聚合的虚拟视图，不接受手动改归属
}

void SearchGroupSource::assign(const QString&, const QString&,
                               desktop::Overrides&) const {
}

void SearchGroupSource::reset(const QString&,
                              desktop::Overrides&) const {
}

// ================================================================ 热搜来源
QString HotSearchGroupSource::id() const {
    return QStringLiteral("hotsearch");
}

QString HotSearchGroupSource::specIdFor(const QString& platform) {
    return QStringLiteral("hot/%1").arg(platform);
}

QString HotSearchGroupSource::itemPath(const QString& platform, int rank) {
    return QStringLiteral("hot://%1/%2").arg(platform).arg(rank);
}

QString HotSearchGroupSource::platformFromItemPath(const QString& path) {
    if (!path.startsWith(QLatin1String("hot://"))) return QString();
    const QString rest = path.mid(6);
    return rest.section(QLatin1Char('/'), 0, 0);
}

QVector<desktop::GroupSpec> HotSearchGroupSource::specs() const {
    QVector<desktop::GroupSpec> out;
    if (!HotSearchFetcher::isEnabled()) return out;

    const QStringList platforms = HotSearchFetcher::configuredPlatforms();
    out.reserve(platforms.size());
    for (const QString& p : platforms) {
        desktop::GroupSpec s;
        s.id = specIdFor(p);
        s.sourceId = id();
        s.title = HotSearchFetcher::platformTitle(p);
        s.color = QColor(HotSearchFetcher::platformColor(p));
        s.payload = p;
        out.append(s);
    }
    return out;
}

bool HotSearchGroupSource::owns(const desktop::GroupSpec& spec,
                                const desktop::Item& item) const {
    const QString platform = spec.payload.toString();
    return platformFromItemPath(item.path) == platform;
}

bool HotSearchGroupSource::acceptsDrop() const {
    return false;   // 热搜是网络只读数据，不接受本地图标归类
}

void HotSearchGroupSource::assign(const QString&, const QString&,
                                  desktop::Overrides&) const {
}

void HotSearchGroupSource::reset(const QString&, desktop::Overrides&) const {
}

// ================================================================ 最近记录来源
QString RecentGroupSource::id() const {
    return QStringLiteral("recent");
}

QString RecentGroupSource::specIdFor(const QString& kind) {
    return QStringLiteral("recent/%1").arg(kind);
}

QString RecentGroupSource::itemPath(const QString& kind, const QString& target) {
    const QByteArray hash = QCryptographicHash::hash(
        target.toUtf8(), QCryptographicHash::Md5);
    return QStringLiteral("recent://%1/%2")
        .arg(kind, QString::fromLatin1(hash.toHex()));
}

QString RecentGroupSource::kindFromItemPath(const QString& path) {
    if (!path.startsWith(QLatin1String("recent://"))) return QString();
    return path.mid(9).section(QLatin1Char('/'), 0, 0);
}

QVector<desktop::GroupSpec> RecentGroupSource::specs() const {
    QVector<desktop::GroupSpec> out;
    const bool filesOn = GroupSettings::recentFilesEnabled();
    const bool foldersOn = GroupSettings::recentFoldersEnabled();
    if (!filesOn && !foldersOn) return out;

    struct Def { const char* kind; const char* title; QColor color; bool enabled; };
    const Def defs[] = {
        { "files",   "最近打开的文件", QColor(124, 179, 255), filesOn },
        { "folders", "最近打开的文件夹", QColor(255, 183, 77), foldersOn }
    };
    for (const Def& d : defs) {
        if (!d.enabled) continue;
        const QString kind = QString::fromLatin1(d.kind);
        desktop::GroupSpec s;
        s.id = specIdFor(kind);
        s.sourceId = id();
        s.title = QString::fromUtf8(d.title);
        s.color = d.color;
        s.payload = kind;
        out.append(s);
    }
    return out;
}

bool RecentGroupSource::owns(const desktop::GroupSpec& spec,
                             const desktop::Item& item) const {
    return kindFromItemPath(item.path) == spec.payload.toString();
}

bool RecentGroupSource::acceptsDrop() const {
    return false;   // 最近记录是系统维护的只读视图
}

void RecentGroupSource::assign(const QString&, const QString&,
                               desktop::Overrides&) const {
}

void RecentGroupSource::reset(const QString&, desktop::Overrides&) const {
}

// ================================================================ 音乐来源
QString MusicGroupSource::id() const {
    return QStringLiteral("music");
}

QString MusicGroupSource::specId() {
    return QStringLiteral("music/nowplaying");
}

QString MusicGroupSource::itemPath() {
    return QStringLiteral("music://nowplaying");
}

QVector<desktop::GroupSpec> MusicGroupSource::specs() const {
    QVector<desktop::GroupSpec> out;
    if (!MusicWatcher::isEnabled()) return out;

    desktop::GroupSpec s;
    s.id = specId();
    s.sourceId = id();
    s.title = QStringLiteral("正在播放");
    s.color = QColor(236, 64, 122);
    s.payload = QStringLiteral("nowplaying");
    out.append(s);
    return out;
}

bool MusicGroupSource::owns(const desktop::GroupSpec& spec,
                            const desktop::Item& item) const {
    return spec.id == specId() && item.path == itemPath();
}

bool MusicGroupSource::acceptsDrop() const {
    return false;
}

void MusicGroupSource::assign(const QString&, const QString&,
                              desktop::Overrides&) const {
}

void MusicGroupSource::reset(const QString&, desktop::Overrides&) const {
}

// ================================================================ 交互式搜索来源
QString InteractiveSearchSource::id() const {
    return QStringLiteral("query");
}

QString InteractiveSearchSource::specId() {
    return QStringLiteral("query/result");
}

QString InteractiveSearchSource::itemPath(int rank) {
    return QStringLiteral("query://result/%1").arg(rank);
}

QVector<desktop::GroupSpec> InteractiveSearchSource::specs() const {
    QVector<desktop::GroupSpec> out;
    if (m_keyword.trimmed().isEmpty()) return out;

    desktop::GroupSpec s;
    s.id = specId();
    s.sourceId = id();
    s.title = QStringLiteral("搜索: %1").arg(m_keyword.trimmed());
    s.color = QColor(102, 187, 106);
    s.payload = m_keyword.trimmed();
    out.append(s);
    return out;
}

bool InteractiveSearchSource::owns(const desktop::GroupSpec& spec,
                                    const desktop::Item& item) const {
    return spec.id == specId()
        && item.path.startsWith(QLatin1String("query://"));
}

bool InteractiveSearchSource::acceptsDrop() const {
    return false;   // 搜索结果随关键词实时变化，不接受手动改归属
}

void InteractiveSearchSource::assign(const QString&, const QString&,
                                     desktop::Overrides&) const {
}

void InteractiveSearchSource::reset(const QString&, desktop::Overrides&) const {
}

// ================================================================ 自定义分组来源
QString CustomGroupSource::id() const {
    return QStringLiteral("custom");
}

QString CustomGroupSource::specIdFor(const QString& name) {
    const QByteArray hash = QCryptographicHash::hash(
        name.toUtf8(), QCryptographicHash::Md5);
    return QStringLiteral("custom/") + QString::fromLatin1(hash.toHex());
}

bool CustomGroupSource::isCustomSpec(const QString& specId) {
    return specId.startsWith(QLatin1String("custom/"));
}

QStringList CustomGroupSource::names() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QStringLiteral("customGroups/names"), QStringList())
            .toStringList();
}

QVector<desktop::GroupSpec> CustomGroupSource::specs() const {
    QVector<desktop::GroupSpec> out;
    if (!GroupSettings::customGroupsEnabled()) return out;
    static const QColor palette[] = {
        QColor(124, 179, 255), QColor(255, 202, 40),
        QColor(129, 212, 250), QColor(206, 147, 216),
        QColor(102, 187, 106), QColor(255, 138, 128)
    };
    int i = 0;
    for (const QString& name : names()) {
        if (name.trimmed().isEmpty()) continue;
        desktop::GroupSpec s;
        s.id = specIdFor(name);
        s.sourceId = id();
        s.title = name;
        s.color = palette[i % (sizeof(palette) / sizeof(palette[0]))];
        s.payload = name;
        s.showEmpty = true;   // 空分组也必须可见，否则新建后看不到
        out.append(s);
        ++i;
    }
    return out;
}

bool CustomGroupSource::owns(const desktop::GroupSpec&,
                             const desktop::Item&) const {
    return false;   // 自定义分组的初始成员为空，只靠用户拖入的覆盖归属
}

bool CustomGroupSource::acceptsDrop() const {
    return true;    // 与分类分组同类：允许拖入、右键"移动到分组"
}

void CustomGroupSource::assign(const QString& path, const QString& specId,
                               desktop::Overrides& overrides) const {
    overrides.insert(path, specId);
}

void CustomGroupSource::reset(const QString& path,
                              desktop::Overrides& overrides) const {
    overrides.remove(path);
}

bool CustomGroupSource::add(const QString& name) {
    const QString clean = name.trimmed();
    if (clean.isEmpty()) return false;
    QStringList list = names();
    if (list.contains(clean)) return false;
    list.append(clean);
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QStringLiteral("customGroups/names"), list);
    s.sync();
    return true;
}

bool CustomGroupSource::rename(const QString& specId, const QString& newName) {
    const QString clean = newName.trimmed();
    if (clean.isEmpty() || specIdFor(clean) == specId) return false;

    QStringList list = names();
    int index = -1;
    for (int i = 0; i < list.size(); ++i) {
        if (specIdFor(list[i]) == specId) { index = i; break; }
    }
    if (index < 0 || list.contains(clean)) return false;

    list[index] = clean;
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QStringLiteral("customGroups/names"), list);
    s.sync();
    return true;
}

void CustomGroupSource::remove(const QString& specId) {
    QStringList list;
    for (const QString& name : names()) {
        if (specIdFor(name) != specId) list.append(name);
    }
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.setValue(QStringLiteral("customGroups/names"), list);
    s.sync();
}
