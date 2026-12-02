# 桌面管理（DesktopShell）— Qt 桌面壳

一个用 C++ / Qt 6 写的 Windows 桌面壳：接管原生 Explorer 桌面，自己渲染和管理桌面图标，支持开机自启动。

## 已实现功能

- **完全接管桌面**：隐藏 Explorer 原生图标（`SysListView32`），自己的全屏透明窗口置底显示；壁纸继续用系统的（多显示器、壁纸切换都由系统处理）
- **图标显示**：读取「当前用户桌面 + 公共桌面」的文件/文件夹/快捷方式，系统图标 + 带描边文字，任意壁纸上看得清。图标采用**自绘 QWidget** 实现（不用 QListWidget，原因见下方说明）
- **自动分类整理（默认开启）**：按扩展名自动把图标归入「文件夹 / 文档 / 图片 / 视频 / 音乐 / 压缩包 / 程序 / 其他」8 个半透明分组面板。分组可点击标题折叠/展开，可把图标拖到别的分组改分类，右键也有「移动到分组」「恢复自动分类」「折叠/展开全部」。右键菜单的「自动分类整理」可随时切回自由摆放模式
- **分组自由拖动 + 图钉固定**：拖拽分组标题栏即可移动整个分组；右上角图钉按钮（或右键菜单）固定/取消固定。**固定后该分组位置锁定，不能再拖动**，需先取消固定才能移动。拖动后的位置和固定状态写入 `desktop_layout.ini` 的 `[groupLayout]`，下次启动按保存位置自动对齐；未固定分组自动排版并避开已固定分组
- **分组鼠标缩放**：把鼠标移到分组的左右边缘或底边（光标变成双向箭头）后拖拽即可调整宽高，右下角有缩放抓手。尺寸下限只保证「标题栏 + 一行可视内容」，可缩到比内容更小；按稳定 spec id 写入 `[groupLayout]` 的 `w`/`h`，重启后保持；网格分组会按新宽度自动重排列数
- **分组滚轮滚动**：分组条目较多时**不再强制撑高到装满**，网格分组自动高度封顶 3 行、列表分组封顶 6 条；超出的内容在分组内用鼠标滚轮滚动查看。滚动时只重排该分组的条目并裁剪到可视区，滚出去的图标不越界绘制、也不可点。滚动位置按 spec id 写入 `[groupLayout]` 的 `scroll`，重启后恢复
- **Bento 玻璃卡片视觉**：分组借鉴腾讯桌面整理的磨砂格子、Rainmeter 便当盒模块化卡片与 macOS 的柔和投影，采用圆角 12px 卡片 + 上浅下深的半透明渐变底板 + 顶部高光描边 + 分层软阴影；标题栏按来源主题色淡染，配「左侧渐变色条 + 标题 + 数量胶囊 + 圆形按钮（折叠/刷新/图钉）」；列表项用金/银/铜名次徽章、热度胶囊与行分隔线，网格项与按钮带悬停微光。内容溢出时右侧显示细滚动条，位置随滚动实时变化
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
- **最近打开的文件 / 最近打开的文件夹**：工作线程读取 Windows `Recent` 快捷方式（含隐藏项）并解析真实目标，按 `1. 2. 3.` 列表展示，单击直接打开。最近文件夹由有效文件记录所在目录聚合（`RecentDocs\Folder` 只存 Shell 显示名且常失效）。配置见 `[recentGroups]`
- **正在播放**：定时检测网易云音乐 / QQ 音乐 / Spotify 等播放器窗口标题，自动生成「正在播放」分组，单击条目把播放器窗口置前。播放器进程列表可扩展，配置见 `[musicGroup]`
- **可插拔分组来源**：分类、搜索、热搜、最近记录、正在播放都是 `IGroupSource` 的实现，新增分组类型无需改视图代码（见下方「架构与扩展」）

## 编译

环境：Qt 6.9.1 (msvc2022_64) + VS 2022 + CMake。

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 \
      -DCMAKE_PREFIX_PATH="F:/Qt/6.9.1/msvc2022_64"
cmake --build build --config Debug
```

产物：`build/Debug/DesktopShell.exe`

### VS Code 调试

`.vscode/` 已配好，打开项目根目录后按 F5 即可（需安装 C/C++ 与 CMake Tools 扩展）：

- **桌面管理：编译并调试 (F5)**：自动结束旧实例 → 编译 Debug → 启动调试
- **桌面管理：直接调试（不重新编译）**：只结束旧实例并启动已有 exe，改完代码想快速复现时用
- **桌面管理：附加到已运行进程**：调试已跑起来的实例（适合排查定时刷新、托盘交互）

两个启动配置都带 `postDebugTask`：VS Code 停止调试是强杀进程，不会走 `aboutToQuit` 恢复原生图标，结束时会自动运行 `.vscode/restore_desktop.py` 把 `SysListView32` 显示回来。若手动强杀后图标没恢复，也可单独运行该脚本。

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

6. **QSettings 的 key 里 spec id 含 `/`（如 `category/6`）时，不能用 `section('/',0,0)` 取 id**。那只会拿到 `category` 、`6`，属性名与 id 全部错位，导致 `pinned/x/y/w/h/scroll` 都读不回来。正确做法是用 `lastIndexOf('/')` 拆分：最后一个 `/` 之前整体是 spec id，之后才是属性名。
7. **玻璃卡片效果不要依赖 `QGraphicsDropShadowEffect` / QSS `:hover`**。置底透明分层窗口上特效类不生效，且自绘条目没有原生 hover 状态。投影用多层半透明圆角矩形手工叠加；按钮和条目的悬停高亮由视图保存 `m_hoverPos`，在 `mouseMoveEvent` 位置变化时重绘；按下期间清空 hover 位置，避免拖动时底色跟随干扰判断。

另外，`reload()` 必须放在 `showEvent` 里（构造阶段布局尚未完成，视图只有默认 100×30，图标会被裁掉）。

**退出**：走托盘/右键菜单，或直接 Alt+F4 / WM_CLOSE，都会触发 `detach()` 恢复原生图标。

## 架构与扩展（分组不再局限于分类）

图标分组做了一次分层重构，目的是让「分组」不再写死为 8 个分类枚举，而是可以任意扩展（搜索组、标签组、最近使用等）。

分层结构：

```
group_model.h      通用模型：Item(含 rank/url/window) / Group(含 customSize/scroll/contentHeight/viewHeight/refreshable/numbered) / GroupSpec / Overrides
group_source.h     扩展点：IGroupSource 接口 + Category / Search / HotSearch / Recent / Music 五种来源
group_registry.h   注册表：聚合多个来源，统一处理归属、覆盖与迁移
group_layout.h     纯布局引擎：网格 / 序号列表两种排布，按钮与缩放手柄命中矩形（不依赖 QWidget）
hot_search.h       多线程热搜抓取器 + 数据模型（网络数据，与本地文件解耦）
recent_items.h     工作线程采集 Windows 最近文件 / 文件夹
music_watcher.h    播放器窗口标题检测（正在播放）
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

## 网络热搜（多线程抓取 + 日志）

热搜作为虚拟分组接入 `IGroupSource` 架构，和本地文件分类完全解耦：

- **多线程抓取**：`HotSearchFetcher` 为每个平台起一个 `std::thread`，用 WinHTTP 并发请求，解析 JSON 后经 `Qt::QueuedConnection` 把结果投递回 UI 线程，不阻塞界面。
- **多平台聚合**：默认微博 / 知乎 / 头条，每个平台一个分组。条目按 `1. 2. 3.` 序号列表排布（序号徽标 + 标题 + 右侧热度，过长标题自动省略），**单击条目即可打开原文网页**；本地文件仍保持双击打开。
- **分组刷新按钮**：热搜分组标题栏右侧有圆形箭头刷新按钮（折叠箭头与图钉左侧），点击立即在后台抓取；抓取中按钮变暗，重复点击会自动跳过，不会阻塞界面也不会因重入崩溃。
- **缓存与刷新**：抓取结果写入 `hotsearch_cache.json`，启动时先显示缓存再后台刷新；默认每 30 分钟自动刷新，右键「刷新网络热搜」也可手动触发。
- **日志输出**：使用 `G:\shared\include\Tools` 的 `Logger` 库（自带后台日志线程），全程记录抓取开始/完成/失败、条数等，写入程序目录下 `desktopshell.log`。

配置项（`desktop_layout.ini`）：

```ini
[hotSearch]
enabled=true
platforms=weibo,zhihu,toutiao   # 可增删：douyin/bilibili/baidu 等 60s API 平台
limit=8                          # 每个平台显示条数 1~50
refreshMinutes=30                # 自动刷新间隔（分钟）1~1440
```

数据来源为开源接口 `https://60s.viki.moe/v2/{platform}`（无需鉴权）。若某平台限流或返回错误，日志会记录 WARNING，其他平台不受影响。

## 最近记录与正在播放

两组配置都在 `desktop_layout.ini`：

```ini
[recentGroups]
enabled=true
limit=12       # 每组最多显示条数 1~50

[musicGroup]
enabled=true
players=cloudmusic.exe,qqmusic.exe,spotify.exe,kugou.exe,kuwo.exe,itunes.exe
intervalMs=3000   # 检测间隔 1~60 秒
```

- 最近文件/文件夹在工作线程读取 `%APPDATA%\Microsoft\Windows\Recent` 下的隐藏 `.lnk`，解析真实目标；只保留仍存在的路径。文件夹条目由有效文件记录的所在目录聚合而成。
- 正在播放通过枚举可见窗口（进程名 + 标题）识别，窗口标题尾部的播放器品牌会被去掉；未检测到播放器时不显示该分组。单击曲目会激活对应播放器窗口。
- 动态分组标题栏同样有刷新按钮，点击会触发对应后台来源重新采集，不阻塞 UI。

> 注意：Windows SDK / Qt 的 `ERROR`、`DEBUG` 宏与 Logger 的 `LogLevel` 枚举冲突，统一通过 `src/logger_adapter.h` 包含 Logger 头文件（`G:\shared\include\Tools\Logger.h`，实现用 `G:\leetcode1\Tools\src\Logger.cpp`）。新增使用日志的源文件时请包含该适配头，而非直接包含 `Tools/Logger.h`。

## 已知限制 / 后续可扩展

以下功能尚未实现：

- 搜索 / 热搜 / 最近记录 / 音乐分组的可视化配置界面（当前通过 ini 配置）
- 热搜条目的封面图显示（当前为序号列表：序号 + 标题 + 热度）
- 任务栏、开始菜单（完整 Shell 替换）
- 桌面图标的框选、重命名内联编辑
- 分组内按文件名/时间排序
- 强杀进程（任务管理器 End Task）后原生图标需重启 explorer 才能恢复——这是 Windows 机制所限，正常退出不受影响

## 关键文件

| 文件 | 职责 |
| --- | --- |
| `src/native_desktop.cpp` | 查找并隐藏 Explorer 图标、置底层级巡检自愈、退出时恢复 |
| `src/group_model.h` | 通用分组数据模型（Item / Group / GroupSpec / Overrides） |
| `src/group_source.cpp` | 可插拔分组来源：分类 / 搜索 / 热搜 / 最近记录 / 正在播放（扩展点） |
| `src/group_registry.cpp` | 来源注册表：聚合、归属判定、覆盖与旧配置迁移 |
| `src/group_layout.cpp` | 纯布局引擎：分组排布、图标定位、按钮与缩放手柄命中 |
| `src/hot_search.cpp` | 多线程热搜抓取（WinHTTP）、JSON 解析、缓存、平台配置 |
| `src/recent_items.cpp` | 工作线程采集最近文件 / 文件夹 |
| `src/music_watcher.cpp` | 播放器窗口检测与置前 |
| `src/logger_adapter.h` | Logger 适配头：解除 Windows/Qt 宏与 LogLevel 枚举冲突 |
| `src/desktop_view.cpp` | 自绘图标视图：绘制、拖动、右键菜单、拖放、删除、持久化；只依赖上面的抽象层 |
| `src/desktop_delegate.cpp` | 图标绘制代理（预留，当前绘制已合并进 desktop_view 自绘路径） |
| `src/desktop_window.cpp` | 主窗口、系统托盘、文件监听、多显示器几何同步 |
| `src/autostart.cpp` | 注册表开机自启 |
| `src/shell_utils.cpp` | 桌面路径、ShellExecute 打开、删除到回收站 |
| `src/wallpaper_settings.cpp` | 壁纸设置弹窗、配置读写、BMP 缓存与 `SystemParametersInfoW` 应用 |
