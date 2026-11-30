#pragma once

#include <QString>
#include <QStringList>

class ShellUtils {
public:
    // 当前用户桌面目录
    static QString userDesktopDir();
    // 公共桌面目录（C:\Users\Public\Desktop）
    static QString publicDesktopDir();
    // 两个桌面目录下所有需要显示的条目绝对路径
    static QStringList desktopEntries();

    // ShellExecute 打开文件或文件夹
    static void openPath(const QString& path);
    // 在资源管理器中选中该文件
    static void showInExplorer(const QString& path);
    // 删除到回收站（可恢复）
    static void deleteToRecycleBin(const QString& path);
    // .lnk 去掉后缀作为显示名
    static QString displayName(const QString& path);
};
