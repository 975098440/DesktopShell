#include "group_source.h"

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
