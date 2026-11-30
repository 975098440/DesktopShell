#pragma once

class AutoStart {
public:
    // 注册表项名称（HKCU\Software\Microsoft\Windows\CurrentVersion\Run 下）
    static constexpr const wchar_t* kEntryName = L"桌面管理";

    static bool isEnabled();
    // enable=true 写入当前进程 exe 路径；false 删除键值
    static bool setEnabled(bool enable);
};
