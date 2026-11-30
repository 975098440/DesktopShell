#include "shell_utils.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj_core.h>

#include <QDir>
#include <QFileInfo>
#include <QDebug>

QString ShellUtils::userDesktopDir() {
    wchar_t path[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY,
                                     nullptr, SHGFP_TYPE_CURRENT, path))) {
        return QString::fromWCharArray(path);
    }
    return QDir::homePath() + QLatin1String("/Desktop");
}

QString ShellUtils::publicDesktopDir() {
    wchar_t path[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPathW(nullptr, CSIDL_COMMON_DESKTOPDIRECTORY,
                                     nullptr, SHGFP_TYPE_CURRENT, path))) {
        return QString::fromWCharArray(path);
    }
    return {};
}

QStringList ShellUtils::desktopEntries() {
    QStringList out;
    const QStringList dirs = { userDesktopDir(), publicDesktopDir() };

    for (const QString& d : dirs) {
        if (d.isEmpty()) continue;
        QDir dir(d);
        if (!dir.exists()) continue;
        const auto list = dir.entryInfoList(QDir::Files | QDir::Dirs |
                                            QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QFileInfo& fi : list) {
            const QString name = fi.fileName();
            if (name.compare(QLatin1String("desktop.ini"), Qt::CaseInsensitive) == 0) continue;
            out << fi.absoluteFilePath();
        }
    }
    return out;
}

void ShellUtils::openPath(const QString& path) {
    if (path.isEmpty()) return;
    const std::wstring w = path.toStdWString();
    ::ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ShellUtils::showInExplorer(const QString& path) {
    if (path.isEmpty()) return;
    const std::wstring p = path.toStdWString();
    std::wstring args = L"/select,\"" + p + L"\"";
    ::ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void ShellUtils::deleteToRecycleBin(const QString& path) {
    if (path.isEmpty()) return;

    // SHFileOperation 需要双 \0 结尾
    std::wstring w = path.toStdWString();
    w.push_back(L'\0');
    w.push_back(L'\0');

    SHFILEOPSTRUCTW op = {};
    op.hwnd = nullptr;
    op.wFunc = FO_DELETE;
    op.pFrom = w.c_str();
    op.pTo = nullptr;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;

    int r = ::SHFileOperationW(&op);
    if (r != 0) {
        qWarning() << "[ShellUtils] 删除到回收站失败, err=" << r << path;
    }
}

QString ShellUtils::displayName(const QString& path) {
    const QFileInfo fi(path);
    if (fi.suffix().compare(QLatin1String("lnk"), Qt::CaseInsensitive) == 0) {
        return fi.completeBaseName();   // 快捷方式去掉 .lnk
    }
    return fi.fileName();
}
