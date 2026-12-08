# 桌面管理（DesktopShell）— Qt 桌面壳

一个用 C++ / Qt 6 写的 Windows 桌面壳：接管原生 Explorer 桌面，自己渲染和管理桌面图标，支持开机自启动。

## 已实现功能

- **完全接管桌面**：隐藏 Explorer 原生图标（`SysListView32`），自己的全屏透明窗口置底显示；**壁纸完全由桌面壳自绘，绝不修改 Windows 系统原生壁纸**（用户可在系统设置里照常换壁纸，互不干扰）
- **图标显示**：读取「当前用户桌面 + 公共桌面」的文件/文件夹/快捷方式，系统图标 + 带描边文字，任意壁纸上看得清。图标采用**自绘 QWidget** 实现（不用 QListWidget，原因见下方说明）
- **自动分类整理（默认开启）**：按扩展名自动把图标归入「文件夹 / 文档 / 图片 / 视频 / 音乐 / 压缩包 / 程序 / 其他」8 个半透明分组面板。分组可点击标题折叠/展开，可把图标拖到别的分组改分类，右键也有「移动到分组」「恢复自动分类」「折叠/展开全部」。右键菜单的「自动分类整理」可随时切回自由摆放模式
- **分组自由拖动 + 图钉固定**：拖拽分组标题栏即可移动整个分组；右上角图钉按钮（或右键菜单）固定/取消固定。**固定后该分组位置锁定，不能再拖动**，需先取消固定才能移动。拖动后的位置和固定状态写入 `desktop_layout.ini` 的 `[groupLayout]`，下次启动按保存位置自动对齐；未固定分组自动排版并避开已固定分组
- **分组鼠标缩放**：把鼠标移到分组的左右边缘或底边（光标变成双向箭头）后拖拽即可调整宽高，右下角有缩放抓手。尺寸下限只保证「标题栏 + 一行可视内容」，可缩到比内容更小；按稳定 spec id 写入 `[groupLayout]` 的 `w`/`h`，重启后保持；网格分组会按新宽度自动重排列数
- **分组滚轮滚动**：分组条目较多时**不再强制撑高到装满**，网格分组自动高度封顶 3 行、列表分组封顶 6 条；超出的内容在分组内用鼠标滚轮滚动查看。滚动时只重排该分组的条目并裁剪到可视区，滚出去的图标不越界绘制、也不可点。滚动位置按 spec id 写入 `[groupLayout]` 的 `scroll`，重启后恢复
- **Bento 玻璃卡片视觉**：分组借鉴腾讯桌面整理的磨砂格子、Rainmeter 便当盒模块化卡片与 macOS 的柔和投影，采用圆角 12px 卡片 + 上浅下深的半透明渐变底板 + 顶部高光描边 + 分层软阴影；标题栏按来源主题色淡染，配「左侧渐变色条 + 标题 + 数量胶囊 + 圆形按钮（折叠/刷新/图钉）」；列表项用金/银/铜名次徽章、热度胶囊与行分隔线，网格项与按钮带悬停微光。内容溢出时右侧显示细滚动条，位置随滚动实时变化
- **自由拖动摆放**（自由模式下）：位置保存在 `desktop_layout.ini`，下次启动恢复
- **仅在托盘运行**：主窗口清除 `WS_EX_APPWINDOW` **并加上 `WS_EX_TOOLWINDOW`**，不出现在任务栏；像 QQ / 向日葵一样只有托盘图标。仍保持置底、透明、不抢焦点。注意只清 `APPWINDOW` 不够——可见且无 owner 的顶层窗口仍会进任务栏，必须加 `TOOLWINDOW`
- **壁纸设置**：托盘右键 →「设置...」→「壁纸」页，可选图片/ GIF、填充/适应/拉伸/平铺/居中，并勾选「启动时自动加载该背景」。配置写入 `desktop_layout.ini` 的 `[wallpaper]`。**只作用于桌面壳自身，不会写系统注册表、不调用 `SystemParametersInfoW`，Windows 桌面壁纸保持不变**
- **双击打开**：走 ShellExecute，和真桌面一样（支持 .lnk、文件夹、各类文件）
- **右键菜单**：桌面任意位置右键都有「新建分组...」「设置...」「搜索文件...」；条目上还有打开 / 在资源管理器中显示 / 移动到分组 / 恢复自动分类 / 删除到回收站；分组标题栏右键有折叠·展开 / **重命名该分组（所有分组）** / 固定 / 重置位置 / 删除（自定义分组）/ **设置分组背景...** / 清除分组背景
- **Delete 删除到回收站**，**F5 刷新**
- **从资源管理器拖文件进来**：自动复制到用户桌面
- **文件变化监听**：`ReadDirectoryChangesW` 条目级监控两个桌面目录，能拿到具体变更文件，250ms 防抖后**只增量更新变化的条目**（不全量 reload）；`QFileSystemWatcher` 的目录级信号作为兜底。类似"发送到桌面快捷方式"这类操作即时生效
- **explorer 重启自愈**：每 2 秒巡检，原生图标一旦恢复就再次隐藏
- **任务栏守护**：桌面壳只接管原生**图标层**（`SysListView32`），绝不隐藏系统任务栏。接管时主动枚举 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd` 确认可见，并在 2 秒巡检里持续守护；若被 explorer 重启或其他程序连带藏掉，1~2 秒内 `ShowWindow(SW_SHOW)` 恢复（主屏 + 副屏）。实测手动隐藏任务栏后约 1.5 秒自动恢复
- **开机自启动**：写 HKCU Run 键，单实例互斥防止重复启动
- **系统托盘**：菜单标题「桌面管理」+ 刷新 / 设置... / 新建分组... / 开机自启开关 / 退出。壁纸设置已合并进「设置...」窗口的「壁纸」页。托盘提示文字也显示「桌面管理」；设置弹窗同样不进任务栏，最小化后只保留托盘图标（向日葵模式）
- **最近打开的文件 / 最近打开的文件夹**：工作线程读取 Windows `Recent` 快捷方式（含隐藏项）并解析真实目标，按 `1. 2. 3.` 列表展示，单击直接打开。最近文件夹由有效文件记录所在目录聚合（`RecentDocs\Folder` 只存 Shell 显示名且常失效）。**事件驱动更新**：`QFileSystemWatcher` 监控 Recent 目录 + 工作线程 `RegNotifyChangeKeyValue` 监控 `RecentDocs\Folder` 注册表键，变更 350ms 防抖后立即采集；20 秒轮询仅作兜底。配置见 `[recentGroups]`
- **正在播放 + 歌词 + 播放控制**：定时检测网易云音乐 / QQ 音乐 / Spotify 等播放器窗口标题，自动生成「正在播放」分组，单击条目把播放器窗口置前。
  - **实时歌词**：曲目行下方显示当前歌词行（粉色高亮），按 LRC 时间戳自动滚动。歌词的来源是网易云在线接口：按「歌名 歌手」搜索拿歌曲 id → 拉取 LRC → 后台线程解析；结果缓存到 exe 目录下的 `lyrics_cache/`，同一首歌再次播放直接读缓存、无需联网。切歌时自动重新抓取，暂停时歌词停住。
  - **播放控制**：分组标题栏有 上一首 / 播放暂停 / 下一首 三个按钮，通过 Windows 全局媒体键（`VK_MEDIA_*`）控制当前播放器，实测网易云可用。
  - 说明：网易云不向 Windows 媒体会话上报播放进度，歌词按「检测到切歌时开始计时」估算，因此是**近似同步**，不是逐字精准同步。切歌检测间隔默认 500ms（旧版 3000ms 会让歌词慢 1~2 秒），并把计时起点回退半个检测间隔补偿检测滞后；实测切歌到识别约 0.3 秒，歌词基本跟得上。可在 `[musicGroup] intervalMs` 调整；播放器进程列表同样在该段配置
- **分组背景**：每个分组标题栏右键 →「设置分组背景...」，可选静态图片或 **GIF 动图**；动图逐帧播放且只重绘该卡片区域，背景会压暗一层保证文字可读。配置按稳定 spec id 存在 `[groupBackgrounds]`
- **GIF 动态壁纸**：「设置...」→「壁纸」页直接选 GIF，预览会播放动画；桌面壳按所选填充方式逐帧绘制。**静态图与 GIF 都只画在桌面壳窗口内，Windows 系统壁纸保持不变**（退出桌面壳后仍显示你原来的系统壁纸）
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

VS Code 停止调试是强杀进程，不会走 `aboutToQuit`。因此程序在接管桌面时会额外拉起一个**独立守护进程**（命令行带 `--restore-watchdog <主进程PID>`），它只等待主进程句柄变为有信号，然后重新枚举所有 `SHELLDLL_DefView` 并 `ShowWindow(SW_SHOW)` 恢复原生图标，随后自行退出。守护进程与主进程同名，但不会创建窗口、不进任务栏。两个启动配置仍保留 `postDebugTask`（`.vscode/restore_desktop.py`）作为第二道兜底。

> 调试/preLaunch 的 `stop-running` 任务只结束**主进程**，不要结束守护进程——否则守护进程来不及恢复图标，编译失败时桌面会空白。

## 运行与退出

- **直接双击 exe**：立即接管桌面（原生图标消失，出现自己的图标）
- **退出**：托盘图标右键 →「退出桌面」，或桌面空白处右键 →「退出桌面」。退出时会自动恢复原生桌面图标
- **开机自启**：托盘或右键菜单里勾选「开机自启动」即可；取消勾选会删除注册表项
- **强杀也安全**：任务管理器 End Task / 调试器强停 / 崩溃时，守护进程会在 1~2 秒内自动恢复原生图标，无需重启 explorer。若守护进程也被一并杀掉，可手动运行 `.vscode/restore_desktop.py` 或重启 explorer。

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
8. **条目级监控不要用 `SHChangeNotifyRegister`**。实测它把通知以 `WM_APP` 消息投递到窗口，但 Qt 的 `QWidget::nativeEvent` 和 `QAbstractNativeEventFilter` 都收不到（消息被 Qt 窗口过程过滤），导致 watcher 完全静默。`ReadDirectoryChangesW` 更可靠：直接从文件系统拿变更流，能给出具体文件名与动作。
9. **`ReadDirectoryChangesW` 在桌面目录上不要用 `FILE_FLAG_OVERLAPPED`**。本机实测重叠 I/O 会同步返回成功（`ok=1`）但无数据、事件永不触发；改用同步阻塞调用（工作线程里直接阻塞），退出时用 `CancelSynchronousIo(工作线程句柄)` 唤醒即可。
10. **注册表用 `RegNotifyChangeKeyValue` 必须放工作线程**。它是阻塞 API，且一次性注册——每次等待前都要重新调用。`REG_NOTIFY_CHANGE_SIZE` 在新 SDK 已移除，用 `REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET`。变更信号用 `QMetaObject::invokeMethod(..., Qt::QueuedConnection)` 队列回 UI 线程。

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
intervalMs=500    # 切歌检测间隔（毫秒），250~60000。越小歌词起步越准，默认 500
```

- 最近文件/文件夹在工作线程读取 `%APPDATA%\Microsoft\Windows\Recent` 下的隐藏 `.lnk`，解析真实目标；只保留仍存在的路径。文件夹条目由有效文件记录的所在目录聚合而成。
- 正在播放通过枚举可见窗口（进程名 + 标题）识别，窗口标题尾部的播放器品牌会被去掉；未检测到播放器时不显示该分组。单击曲目会激活对应播放器窗口。
- 动态分组标题栏同样有刷新按钮，点击会触发对应后台来源重新采集，不阻塞 UI。

## 分组设置窗口

托盘右键或桌面右键 →「设置...」打开。勾选后点「应用」或「确定」立即生效，无需重启：

- **分组类型**：网络热搜、最近记录（可分别控制文件 / 文件夹）、正在播放、关键词分组、自定义分组
- **热搜来源**：微博、知乎、头条、百度、抖音、B 站，可任意多选，每个来源生成一个独立分组；关闭热搜总开关后所有来源都不再抓取
- 新增平台只需在 `GroupSettings::availableHotPlatforms()` 加 id，并在 `HotSearchFetcher::platformTitle()` / `platformColor()` 里补名字和颜色，设置窗口会自动出现勾选项，其余代码不用改

对应配置项：

```ini
[hotSearch]
enabled=true
platforms=weibo,zhihu,toutiao
[recentGroups]
enabled=true
filesEnabled=true
foldersEnabled=true
[musicGroup]
enabled=true
[searchGroups]
enabled=false
[customGroups]
enabled=true
```

新建的自定义分组即使为空也会显示（带标题的占位卡片），可以直接把文件拖进去。

## 分组背景与 GIF 壁纸

**分组背景**：在某个分组标题栏上右键 →「设置分组背景...」，选择图片或 GIF；再次右键可「清除分组背景」。配置示例：

```ini
[groupBackgrounds]
custom\797b61582e056f157cb3f88ce060f918=C:/path/to/bg.gif
category\1=C:/path/to/card.png
```

key 是 `GroupSpec::id`（`custom/...`、`category/N`、`hot/weibo` 等），QSettings 会把 `/` 写成 `\`。背景图按卡片尺寸居中裁切，叠一层半透明暗色保证标题和条目文字清晰。GIF/APNG/MNG 由 `QMovie` 逐帧解码，每帧只重绘对应卡片区域。

**GIF 壁纸**：托盘 →「设置...」→「壁纸」页选择 `.gif`，预览会动；点应用/确定后桌面壳立即开始播放。**静态图与 GIF 都只在桌面壳窗口内绘制，绝不修改 Windows 桌面壁纸**（`WallpaperManager::apply()` 只做可解码校验，不碰 `SystemParametersInfoW` / 不写 `HKCU\Control Panel\Desktop`）。`style` 的 5 种取值：填充 / 适应 / 拉伸 / 平铺 / 居中。全屏帧重绘做了 ~12fps 节流。

**高清 GIF 素材**：`test_gifs/hd/` 下的背景来自 1920×1080 动图源，已用 Pillow 统一压到 960×540 / 24 帧 / 128 色（单张 1~3MB），兼顾高清画质与 UI 流畅度。每张对应一个分组，配置在 `[groupBackgrounds]`。

**动图性能**：`BackgroundImage` 做了三层优化，避免 GIF 拖慢 UI：
1. 帧通知用 80ms 单次定时器节流到 ~12fps（QMovie 解码 60~176 帧的 GIF 不会每帧都触发重绘）；
2. `scaledFrame()` 按「帧号 + 目标尺寸」缓存缩放结果——同一帧被重复绘制（拖动时整屏重绘）不再反复做 Smooth 缩放；全屏壁纸用 Fast 缩放（GIF 放大视觉差异小，Smooth 整屏代价高）；
3. 拖动/缩放分组期间 `setPaused(true)` 冻结所有动图、用最后一帧绘制，松手恢复——拖动不再叠加逐帧解码与重绘。

实测（3 个 GIF 同时播放、2560×1440）：空闲 CPU 从约 1.7 核降到 0.72 核；拖动分组期间降到约 1.25 核。

**根因修复：定时器 interval 缺失导致空转吃满一核**。之前即使不播放 GIF，程序也常驻约 1 核。定位发现：`DesktopView` 构造函数里创建了 `m_musicTimer` / `m_hotTimer`，但 `setInterval()` 写在 `applySettings()` 的 `if (!m_timer)` 分支里——定时器已存在，分支永不执行，interval 停在 `QTimer` 默认的 **0**（每次事件循环都触发）。于是 `onMusicTick()` 中的 `EnumWindows` + `OpenProcess` 被每秒调用成百上千次。修复：在构造函数创建定时器时立即 `setInterval()`（音乐 3000ms、热搜 30 分钟）。修复后空闲 CPU 从 **1.01 核降到 0.02 核（-98%）**。

> 排障记录：曾尝试把 `DesktopView` 换成 `QOpenGLWidget` 走 GPU 绘制，实测 CPU 占用几乎不变（无 GIF 0.96 vs 0.97 核），证明瓶颈在空转定时器而非光栅化；GPU 方案已回退，避免额外 DLL 依赖与黑底风险。教训：先定位 CPU 热点，再决定是否换渲染架构。

## Qt Quick / QML Scene Graph 渲染层（当前默认）

项目已按商业软件路线把**视觉层**迁移到 Qt Quick：`QQuickWidget` + `resources/DesktopView.qml` 负责壁纸、分组卡片、背景动图、标题栏、条目、滚动条与框选矩形，全部由 Scene Graph 走 **RHI(D3D11)** 合成；`DesktopView` 这个 QWidget 退化为输入层、数据源与命中测试，不再逐帧 `QPainter` 光栅化动图。

- 启动时强制 `QSG_RHI_BACKEND=d3d11`，可用环境变量 `DESKTOP_SHELL_RHI` 覆盖。
- `DESKTOP_SHELL_RENDERER=qpainter` 可临时退回旧的 QPainter 路径；QML 加载失败时也会自动回退，避免空桌面。
- `src/qml_group_model.h/.cpp` 把分组/条目数据拍成 QML 快照，`DesktopIconProvider` 通过 `image://desktopicon/...` 提供图标贴图。
- 窗口层级不变：仍然是普通置底透明窗口，`SetParent` 到 WorkerW 会导致 QQuickWindow 不绘制，不要再改回去。

**性能边界**：QML/RHI 解决的是合成开销（圆角裁剪、半透明叠层、整屏贴图），但 `AnimatedImage` 底层仍是 `QMovie` 在 CPU 解码 GIF，所以 16 路 960×540 + 1920×1080 壁纸同时播放时进程仍约 102% 单核。对照测试证明直接换成 `MediaPlayer + VideoOutput` 并不能解决：Qt 的 FFmpeg 后端 16 路实测 **147% CPU / 1.6GB 内存**（软件解码 + QVideoFrame→纹理拷贝），Windows 原生后端同样约 **225% CPU**；两条路都比 GIF 更差。

**当前默认：LOD 资源模式**。按卡片实际显示尺寸做分级：分组 GIF 960×540→400×225、20 帧→7 帧，壁纸 1920×1080→1280×720、22 帧→11 帧。画面在 560×300 卡片上观感基本不变，进程 CPU 从约 102% 降到 **36%**，内存约 246MB。资源在 `gifs/asuna/motion16_lod2/` 与 `gifs/asuna/asuna_motion_wallpaper_lod.gif`，`desktop_layout.ini` 已指向它们；原配置备份为 `desktop_layout.ini.lodbak`，可随时切回高清版。

**精灵图集模式（当前已启用，真正的内存换 CPU）**：把 LOD2 的每一帧烘焙成 PNG 图集（`*_sheet.png`），QML 用 `AnimatedSprite` 播放。纹理启动时一次性上传显存，之后只切换 UV，不再有 `QMovie` 每帧解码。关键点：`AnimatedSprite` 在 `running=true` 时每帧都会请求 `update()`，即使帧率只有 7fps；改为 `running:false` + 定时器手动推进 `currentFrame`，把场景图重绘也压到 7fps。实测 CPU 从 LOD2 的 36% 降到约 **8%**，内存从 246MB 增到 **313MB**（多出约 67MB 是预烘焙纹理）。没有配套图集的自定义 GIF 会自动回退到 `AnimatedImage`，不会显示空白。

要再降到接近 0 的硬解路线，可以用 Media Foundation / D3D11VA 硬件解码，输出 D3D11 纹理，通过 `QRhiTexture::createFrom()` 零拷贝导入 Qt RHI；但精灵图集已经用很小的内存代价拿到了绝大部分收益。

**UI 线程长任务排查（已修复）**：拖动明显延迟并非场景图本身，而是三个主线程长任务：

1. 鼠标移动每次都 `beginResetModel()` 重建 16 个卡片 + 全部条目 delegate，单次快照 580~880ms；
2. 鼠标松手同步 `QSettings::sync()`，单次 200~300ms；
3. 拖动前批量 `paused=true`、松手批量恢复，16 路 `AnimatedImage` 的 QMovie 同时重启，松手再卡约 200ms。

修复方式：分组模型改为**细粒度 `dataChanged`**，只有分组数量变化才重建卡片；每个分组独立条目模型，数量不变时只通知变化行；布局/归属保存在 800ms 合并定时器中执行；QML 模式不再批量暂停/恢复动图。实测（2560×1440、16 路 GIF）：

| 场景 | 修复前 | 修复后 |
| --- | --- | --- |
| 拖动后快照 | 582ms | 5ms |
| 热搜/最近更新快照 | 726~884ms | 79~89ms |
| 鼠标松手事件 | 297ms | <4ms（诊断阈值内无日志） |

诊断开关：`DESKTOP_SHELL_PROFILE=1` 输出 UI 事件与快照耗时；`DESKTOP_SHELL_NO_BACKGROUNDS=1` 关闭壁纸与分组背景用于 A/B 对比。

## 分组重命名

所有分组都能在标题栏右键 →「重命名该分组...」改名：
- **自定义分组**：改真实名称（会迁移归属、布局、背景等状态，`[customGroups] names` 同步更新）；
- **其他分组**（分类 / 热搜 / 最近 / 音乐 / 搜索）：改显示名，用 `[groupTitles]` 覆盖，不改 `spec id`，来源与归属逻辑完全不受影响。

```ini
[groupTitles]
hot\weibo=我的热搜台
category\6=效率工具箱
```

重命名后标题立即刷新，重启保留。

> 注意：Windows SDK / Qt 的 `ERROR`、`DEBUG` 宏与 Logger 的 `LogLevel` 枚举冲突，统一通过 `src/logger_adapter.h` 包含 Logger 头文件（`G:\shared\include\Tools\Logger.h`，实现用 `G:\leetcode1\Tools\src\Logger.cpp`）。新增使用日志的源文件时请包含该适配头，而非直接包含 `Tools/Logger.h`。

## 已知限制 / 后续可扩展

以下功能尚未实现：

- 热搜条目的封面图显示（当前为序号列表：序号 + 标题 + 热度）
- 任务栏、开始菜单（完整 Shell 替换）
- 桌面图标的重命名内联编辑（分组本身已支持右键重命名）
- 分组内按文件名/时间排序

## 自由布局与框选

- 分组布局是**无序自由摆放**：只要保存过位置就原样还原，缩放某个分组不会触发其他分组重排。
- 首次出现、从没保存过位置的分组才会自动找一个空闲网格；之后位置写入 `desktop_layout.ini` 的 `[groupLayout]` 并固定下来。
- 跨分组拖动图标时只更新涉及的两个分组，并只重写 `[groupOverrides]`，不再全量重建分组/重写全部图标坐标。
- 空白处按住鼠标左键拖出半透明蓝色虚线框，可像 Windows 一样框选图标；`Ctrl` 反向选择、`Shift` 追加选择，`Esc` 取消当前框选。
- 分组的**四个角**都带缩放抓手，可从任意角拉伸；拉伸时固定对角，最小尺寸和屏幕边界只约束被拖动的边。上边缘仅两个角可缩放，标题栏中部仍用于拖动分组。

## 关键文件

| 文件 | 职责 |
| --- | --- |
| `src/native_desktop.cpp` | 查找并隐藏 Explorer 图标、置底层级巡检自愈、退出时恢复；提供供守护进程调用的 `restoreNativeIconsFromAnyProcess()` |
| `src/media_controller.cpp` | 播放控制：发送 Windows 全局媒体键（上一首/播放暂停/下一首） |
| `src/lyrics_fetcher.cpp` | 歌词抓取：后台线程搜索网易云歌曲、拉取并解析 LRC、本地缓存 |
| `src/group_model.h` | 通用分组数据模型（Item / Group / GroupSpec / Overrides） |
| `src/group_source.cpp` | 可插拔分组来源：分类 / 搜索 / 热搜 / 最近记录 / 正在播放（扩展点） |
| `src/group_registry.cpp` | 来源注册表：聚合、归属判定、覆盖与旧配置迁移 |
| `src/group_layout.cpp` | 纯布局引擎：分组排布、图标定位、按钮与缩放手柄命中 |
| `src/hot_search.cpp` | 多线程热搜抓取（WinHTTP）、JSON 解析、缓存、平台配置 |
| `src/recent_items.cpp` | 工作线程采集最近文件 / 文件夹 |
| `src/desktop_dir_watcher.cpp` | `ReadDirectoryChangesW` 条目级监控桌面目录，驱动增量更新 |
| `src/recent_registry_watcher.cpp` | 工作线程监控 `RecentDocs\Folder` 注册表 MRU 变更 |
| `src/music_watcher.cpp` | 播放器窗口检测与置前 |
| `src/group_settings.cpp` | 分组设置窗口与开关配置读写（托盘 / 桌面右键打开） |
| `src/background_image.cpp` | 静态图 / GIF 动图统一封装，分组背景与动态壁纸共用（QPainter 回退路径） |
| `src/qml_group_model.cpp` | QML 绘制快照模型 + `image://desktopicon` 图标提供者 |
| `resources/DesktopView.qml` | Qt Quick 视觉层：壁纸、分组卡片、动图背景、条目、按钮与框选 |
| `src/qml_probe.cpp` | QML/RHI 隔离验证程序（`--qml-probe*` 分支） |
| `src/logger_adapter.h` | Logger 适配头：解除 Windows/Qt 宏与 LogLevel 枚举冲突 |
| `src/desktop_view.cpp` | 自绘图标视图：绘制、拖动、右键菜单、拖放、删除、持久化；只依赖上面的抽象层 |
| `src/desktop_delegate.cpp` | 图标绘制代理（预留，当前绘制已合并进 desktop_view 自绘路径） |
| `src/desktop_window.cpp` | 主窗口、系统托盘、文件监听、多显示器几何同步 |
| `src/autostart.cpp` | 注册表开机自启 |
| `src/shell_utils.cpp` | 桌面路径、ShellExecute 打开、删除到回收站 |
| `src/wallpaper_settings.cpp` | 壁纸设置弹窗、配置读写、可解码校验（不修改系统壁纸） |
