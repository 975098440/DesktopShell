#include "autostart.h"

#include <windows.h>

#include <QCoreApplication>

namespace {
const wchar_t* kRunKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
}

bool AutoStart::isEnabled() {
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key)
        != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = REG_SZ;
    DWORD size = 0;
    LONG r = ::RegQueryValueExW(key, kEntryName, nullptr, &type, nullptr, &size);
    ::RegCloseKey(key);
    return (r == ERROR_SUCCESS && size > 0);
}

bool AutoStart::setEnabled(bool enable) {
    HKEY key = nullptr;
    LONG r = ::RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0,
                             KEY_SET_VALUE | KEY_QUERY_VALUE, &key);
    if (r != ERROR_SUCCESS) return false;

    // 清理旧版本遗留的自启项名称，避免改名后开机重复拉起
    ::RegDeleteValueW(key, L"DesktopShell");

    bool ok = false;
    if (enable) {
        wchar_t exe[MAX_PATH] = {};
        DWORD n = ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (n > 0) {
            // 加引号，兼容带空格的安装路径
            std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
            r = ::RegSetValueExW(key, kEntryName, 0, REG_SZ,
                reinterpret_cast<const BYTE*>(cmd.c_str()),
                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
            ok = (r == ERROR_SUCCESS);
        }
    } else {
        r = ::RegDeleteValueW(key, kEntryName);
        ok = (r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND);
    }

    ::RegCloseKey(key);
    return ok;
}
