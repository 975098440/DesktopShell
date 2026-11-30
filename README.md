# 桌面管理（DesktopShell）— Qt 桌面壳

一个用 C++ / Qt 6 写的 Windows 桌面壳：接管原生 Explorer 桌面，自己渲染和管理桌面图标，支持开机自启动。

## 已实现功能

- **完全接管桌面**：隐藏 Explorer 原生图标（`SysListView32`），自己的全屏透明窗口置底显示；壁纸继续用系统的（多显示器、壁纸切换都由系统处理）
- **图标显示**：读取「当前用户桌面 + 公共桌面」的文件/文件夹/快捷方式，系统图标 + 带描边文字，任意壁纸上看得清。图标采用**自绘 QWidget** 实现（不用 QListWidget，原因见下方说明）
- **自动分类整理（默认开启）**：按扩展名自动把图标归入「文件夹 / 文档 / 图片 / 视频 / 音乐 / 压缩包 / 程序 / 其他」8 个半透明分组面板。分组可点击标题折叠/展开，可把图标拖到别的分组改分类，右键也有「移动到分组」「恢复自动分类」「折叠/展开全部」。右键菜单的「自动分类整理」可随时切回自由摆放模式
- **分组自由拖动 + 图钉固定**：拖拽分组标题栏即可移动整个分组；右上角图钉按钮（或右键菜单）固定/取消固定。**固定后该分组位置锁定，不能再拖动**，需先取消固定才能移动。拖动后的位置和固定状态写入 `desktop_layout.ini` 的 `[groupLayout]`，下次启动按保存位置自动对齐；未固定分组自动排版并避开已固定分组
- **自由拖动摆放**（自由模式下）：位置保存在 `desktop_layout.ini`，下次启动恢复
- **仅在托盘运行**：主窗口清除 `WS_EX_APPWINDOW` **并加上 `WS_EX_TOOLWINDOW`**，不出现在任务栏；像 QQ / 向日葵一样只有托盘图标。仍保持置底、透明、不抢焦点。注意只清 `APPWINDOW` 不够——可见且无 owner 的顶层窗口仍会进任务栏，必须加 `TOOLWINDOW`
- **壁纸设置**：托盘右键 →「设置壁纸...」打开设置界面，可选图片、填充/适应/拉伸/平铺/居中，并勾选「启动时自动应用该壁纸」。配置写入 `desktop_layout.ini` 的 `[wallpaper]`，下次启动自动覆盖系统壁纸；图片会转成 BMP 缓存后通过 `SystemParametersInfoW` 应用
- **双击打开**：走 ShellExecute，和真桌面一样（支持 .lnk、文件夹、各类文件）
- **右键菜单**：打开 / 在资源管理器中显示 / 移动到分组 / 恢复自动分类 / 折叠·展开分组 / 自动分类整理开关 / 删除到回收站 / 刷新 / 开机自启动 / 退出桌面
- **Delete 删除到回收站**，**F5 刷新**
- **从资源管理器拖文件进来**：自动复制到用户桌面
- **文件变化监听**：桌面文件增删自动刷新（400ms 防抖）
- **explorer 重启自愈**：每 2 秒巡检，原生图标一旦恢复就再次隐藏
- **开机自启动**：写 HKCU Run 键，单实例互斥防止重复启动
- **系统托盘**：菜单标题「桌面管理」+ 刷新 / 设置壁纸 / 开机自启开关 / 退出。托盘提示文字也显示「桌面管理」；壁纸设置弹窗同样不进任务栏，最小化后只保留托盘图标（向日葵模式）
- **可插拔分组来源**：分类与搜索都是 `IGroupSource` 的实现，新增分组类型无需改视图代码（见下方「架构与扩展」）

## 编译

环境：Qt 6.9.1 (msvc2022_64) + VS 2022 + CMake。

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 \
      -DCMAKE_PREFIX_PATH="F:/Qt/6.9.1/msvc2022_64"
cmake --build build --config Debug
```

产物：`build/Debug/DesktopShell.exe`

## 运行与退出

- **直接双击 exe**：立即接管桌面（原生图标消失，出现自己的图标）
- **退出**：托盘图标右键 →「退出桌面」，或桌面空白处右键 →「退出桌面」。退出时会自动恢复原生桌面图标
- **开机自启**：托盘或右键菜单里勾选「开机自启动」即可；取消勾选会删除注册表项

> 注意：**不要强行结束进程**（任务管理器 End Task）。正常走退出菜单，否则原生图标可能不会立刻恢复（重启 explorer 也能恢复）。

## 关键技术说明（实测踩坑）

### 中文乱码的正确修法

Qt 中文字面量必须用 `QStringLiteral("中文")`，**不能**用 `QLatin1String("中文")`。`QLatin1String` 把 UTF-8 字节按 Latin-1 逐字节解释，菜单/弹窗就会出现乱码；而 `QStringLiteral` 在编译期生成正确的 UTF-16 字符串。本项目曾把所有中文误写成 `QLatin1String`，导致右键菜单乱码，已全部改为 `QStringLiteral`。

接管桌面时还有两个 Qt/Windows 陷阱，当前实现已规避：

1. **不要用 `SetParent` 把 Qt 窗口挂到 Progman/WorkerW**。这样挂上去后 Qt 窗口完全不产生绘制事件——`QListView` 的 delegate 不被调用，自绘 `paintEvent` 也不落屏，桌面一片空白。正确做法是让窗口保持普通顶层窗口，配合 `Qt::WindowStaysOnBottomHint` + `Qt::FramelessWindowHint` + `WA_TranslucentBackground`：Windows 上顶层窗口天然在壁纸之上、普通应用窗口之下，正好是桌面图标该在的层级。
2. **不要在窗口构造阶段调用 `winId()`**。提前创建原生句柄会导致后续加入的子控件（`DesktopView`）不绘制，桌面只剩透明/黑底。原生样式调整只在 `showEvent` 里做。
3. **隐藏任务栏必须同时清 `WS_EX_APPWINDOW` 并加 `WS_EX_TOOLWINDOW`**。只清 `APPWINDOW` 时，可见且无 owner 的顶层窗口仍会在任务栏留下按钮（实测在 Win11 上出现一个窗口缩略图样式的按钮）。之前误以为 `TOOLWINDOW` 会破坏绘制，其实是构造期提前调用 `winId()` 造成的；把样式调整放到 `showEvent` 后，加 `TOOLWINDOW` 不影响透明自绘，分组图标正常显示。
4. **图标用自绘 QWidget，不用 QListWidget**。置底透明窗口下 `QListWidget` 的视口不渲染条目；自绘直接控制 `paintEvent` 和命中测试，稳定可靠。图标位图在 `reload()` 时预缩放缓存，拖动时只局部重绘变化区域，避免全屏分层窗口每次鼠标移动都重绘整屏造成卡顿。
5. **透明窗口拖动残影的两个来源（都踩过）**：
   - 其一：`WA_TranslucentBackground` 分层窗口下 `update(rect)` 局部重绘时，Qt **不会**自动把脏矩形擦成透明，旧位置像素残留。`paintEvent` 开头必须用 `QPainter::CompositionMode_Clear` + `fillRect(event->rect(), Qt::transparent)` 把脏区清成全透明再重画。
   - 其二：即使清了脏区，抗锯齿的圆角边框会画到分组矩形外 1~2px，局部 `update(dirty)` 的脏区算不准这些边缘，每帧残留一点就累积成**阶梯状拖影**（只在按住拖动时出现、松开后消失）。最终修法是**拖动时整屏 `update()`**——图标 pixmap 已在 `reload()` 缓存，整屏重画只是贴图，不卡；非拖动操作仍可局部重绘。

另外，`reload()` 必须放在 `showEvent` 里（构造阶段布局尚未完成，视图只有默认 100×30，图标会被裁掉）。

**退出**：走托盘/右键菜单，或直接 Alt+F4 / WM_CLOSE，都会触发 `detach()` 恢复原生图标。

## 架构与扩展（分组不再局限于分类）

图标分组做了一次分层重构，目的是让「分组」不再写死为 8 个分类枚举，而是可以任意扩展（搜索组、标签组、最近使用等）。

分层结构：

```
group_model.h      通用模型：Item / Group / GroupSpec / Overrides（无 UI 依赖）
group_source.h     扩展点：IGroupSource 接口 + CategoryGroupSource / SearchGroupSource
group_registry.h   注册表：聚合多个来源，统一处理归属、覆盖与迁移
group_layout.h     纯布局引擎：固定/自动排布与图标定位（不依赖 QWidget）
desktop_view.h     视图：只依赖上述抽象，负责绘制、交互、菜单、持久化
```

新增一种分组展示方式，只需三步，视图/布局/持久化代码都不用动：

1. 新建一个 `IGroupSource` 实现，返回自己的 `GroupSpec` 列表并实现 `owns()` 归属规则
2. 在 `DesktopView` 构造函数里 `m_registry.addSource(&yourSource)`
3. （可选）如需按配置开关，参考 `SearchGroupSource` 从 ini 读取参数

注意来源注册顺序即优先级：一个图标只归属第一个命中它的来源。虚拟视图（如搜索组）应排在分类来源之前，才能把匹配项抽取出来。

### 内置的搜索分组（配置即用，无需改代码）

`SearchGroupSource` 已实现，默认关闭以免影响现有行为。在 `desktop_layout.ini` 中启用即可按文件名关键词自动聚合：

```ini
[searchGroups]
enabled=true
keywords=AI,序号
```

启动后会出现「搜索: AI」「搜索: 序号」等分组，多个关键词用逗号分隔。搜索组是只读虚拟视图（不接受拖入改归属）。

## 已知限制 / 后续可扩展

以下功能尚未实现：

- 搜索分组的可视化配置界面（当前通过 ini 配置关键词）
- 任务栏、开始菜单（完整 Shell 替换）
- 桌面图标的框选、重命名内联编辑
- 分组内按文件名/时间排序
- 强杀进程（任务管理器 End Task）后原生图标需重启 explorer 才能恢复——这是 Windows 机制所限，正常退出不受影响

## 关键文件

| 文件 | 职责 |
| --- | --- |
| `src/native_desktop.cpp` | 查找并隐藏 Explorer 图标、置底层级巡检自愈、退出时恢复 |
| `src/group_model.h` | 通用分组数据模型（Item / Group / GroupSpec / Overrides） |
| `src/group_source.cpp` | 可插拔分组来源：分类来源 + 搜索来源（扩展点） |
| `src/group_registry.cpp` | 来源注册表：聚合、归属判定、覆盖与旧配置迁移 |
| `src/group_layout.cpp` | 纯布局引擎：分组排布与图标定位 |
| `src/desktop_view.cpp` | 自绘图标视图：绘制、拖动、右键菜单、拖放、删除、持久化；只依赖上面的抽象层 |
| `src/desktop_delegate.cpp` | 图标绘制代理（预留，当前绘制已合并进 desktop_view 自绘路径） |
| `src/desktop_window.cpp` | 主窗口、系统托盘、文件监听、多显示器几何同步 |
| `src/autostart.cpp` | 注册表开机自启 |
| `src/shell_utils.cpp` | 桌面路径、ShellExecute 打开、删除到回收站 |
| `src/wallpaper_settings.cpp` | 壁纸设置弹窗、配置读写、BMP 缓存与 `SystemParametersInfoW` 应用 |
