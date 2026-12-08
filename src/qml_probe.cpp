// 隔离验证程序：QQuickWindow 在"置底透明 + 隐藏原生图标"窗口下能否创建
// RHI(D3D11) 上下文并正确渲染。完全独立于主程序，用于决策 Qt Quick 路线是否可行。
//
// 验证内容：
//  1) 强制 QSG_RHI_BACKEND=d3d11，确认 RHI 后端是 D3D11 而非软件
//  2) 复刻主程序窗口标志（置底 + 透明 + 不聚焦）
//  3) QML 画一张铺满壁纸 + 两个圆角压暗卡片
//  4) 挂到 WorkerW，截图确认层级和渲染

#include <windows.h>

#include <QApplication>
#include <QQuickView>
#include <QQuickWindow>
#include <QQuickItem>
#include <QUrl>
#include <QTimer>
#include <QDebug>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QColor>
#include <QQmlError>

#include "logger_adapter.h"

// 从 native_desktop.cpp 复用的层级查找：找含 SHELLDLL_DefView 的 WorkerW
static BOOL CALLBACK enumW(HWND hwnd, LPARAM lp) {
    if (::FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr)) {
        *reinterpret_cast<HWND*>(lp) = hwnd;
        return FALSE;
    }
    return TRUE;
}
static HWND findWorkerW() {
    HWND w = nullptr;
    ::EnumWindows(enumW, reinterpret_cast<LPARAM>(&w));
    return w ? w : ::FindWindowW(L"Progman", nullptr);
}

int runQmlProbe(int argc, char* argv[]) {
    // 强制 D3D11 RHI 后端（必须在 QApplication 构造前设置）
    qputenv("QSG_RHI_BACKEND", "d3d11");
    // 打开场景图日志，便于确认后端
    qputenv("QT_LOGGING_RULES", "qt.scenegraph.general=true;qt.rhi*=true");

    QApplication app(argc, argv);

    const std::string logPath =
        (QCoreApplication::applicationDirPath() + QLatin1String("/qml_probe.log"))
            .toStdString();
    Logger::getInstance().init(DESKTOP_SHELL_LOG_DEBUG, logPath);
    LOG_INFO << "===== QML/RHI 隔离验证启动 =====";

    QQuickView view;
    view.setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint |
                  Qt::WindowDoesNotAcceptFocus);
    view.setColor(QColor(Qt::transparent));
    view.setResizeMode(QQuickView::SizeRootObjectToView);

    // QML Image 用绝对正斜杠路径（Windows 反斜杠会被 QUrl 转义失败）
    const QString imgPath =
        QCoreApplication::applicationDirPath().replace(QLatin1Char('\\'), QLatin1Char('/')) +
        QStringLiteral("/videos/test_frame.png");
    // 性能验证模式：--qml-probe-load 生成 16 路动图 QML，模拟真实负载
    // --qml-probe-single 只播 1 路，用于区分"元素不兼容"还是"并发过多"
    bool loadTest = false;
    bool singleTest = false;
    bool videoTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--qml-probe-load") == 0) loadTest = true;
        if (std::strcmp(argv[i], "--qml-probe-single") == 0) singleTest = true;
        if (std::strcmp(argv[i], "--qml-probe-video") == 0) videoTest = true;
    }

    QString qml;
    if (videoTest) {
        // 商业常用路线对照：H.264 视频源 + MediaPlayer/VideoOutput。
        // VideoOutput 直接把视频帧交给 Qt Quick 场景图，不经过 QMovie/QImage。
        const QString videoDir =
            QCoreApplication::applicationDirPath()
                .replace(QLatin1Char('\\'), QLatin1Char('/')) +
            QStringLiteral("/videos");
        QString nodes;
        nodes += QStringLiteral(
            "  VideoOutput { id: wallOutput; anchors.fill: parent; "
            "fillMode: VideoOutput.PreserveAspectCrop }\n"
            "  MediaPlayer { id: wallPlayer; objectName: \"wallPlayer\"; "
            "videoOutput: wallOutput; source: \"file:///%1/asuna_wallpaper.mp4\"; "
            "loops: MediaPlayer.Infinite; autoPlay: true }\n").arg(videoDir);
        const int maxCards = singleTest ? 1 : 16;
        for (int i = 1; i <= maxCards; ++i) {
            nodes += QStringLiteral(
                "  Rectangle { x:%4; y:%5; width:560; height:300; radius:18; clip:true;\n"
                "    VideoOutput { id: output%1; anchors.fill:parent; "
                "fillMode:VideoOutput.PreserveAspectCrop }\n"
                "  }\n"
                "  MediaPlayer { id: player%1; objectName: \"player%1\"; "
                "videoOutput: output%1; source: \"file:///%2/asuna_group_%3.mp4\"; "
                "loops: MediaPlayer.Infinite; autoPlay: true }\n")
                .arg(i).arg(videoDir)
                .arg(i, 2, 10, QLatin1Char('0'))
                .arg(80 + ((i - 1) % 4) * 610)
                .arg(120 + ((i - 1) / 4) * 330);
        }
        qml = QStringLiteral(
                  "import QtQuick 2.15\nimport QtMultimedia\n"
                  "Rectangle {\n  color:\"transparent\"\n"
                  "  property var wallPlayerRef: wallPlayer\n"
                  "  property var firstPlayerRef: player1\n"
                  "  Timer { interval:3000; running:true; onTriggered: console.log("
                  "\"WALL_STATE_3S\", wallPlayer.playbackState, wallPlayer.mediaStatus, "
                  "wallPlayer.position, wallPlayer.errorString, player1.playbackState, "
                  "player1.position) }\n%1}\n")
                  .arg(nodes);
        LOG_INFO << "视频验证模式：16 路 H.264 分组视频 + 全屏壁纸视频";
    } else if (loadTest) {
        const QString gifDir = QCoreApplication::applicationDirPath()
                                   .replace(QLatin1Char('\\'), QLatin1Char('/')) +
                               QStringLiteral("/gifs/asuna/motion16");
        const QString wallGif = QCoreApplication::applicationDirPath()
                                    .replace(QLatin1Char('\\'), QLatin1Char('/')) +
                                QStringLiteral("/gifs/asuna/asuna_motion_wallpaper.gif");
        QString images;
        images += QStringLiteral(
            "  AnimatedImage { anchors.fill: parent; source: \"file:///%1\"; "
            "fillMode: Image.PreserveAspectCrop; cache: false }\n").arg(wallGif);
        // 4x4 布局的 16 个分组卡片，各播一个 GIF
        // singleTest 时只生成 1 个，区分元素兼容性与并发问题
        const int maxCards = singleTest ? 1 : 16;
        for (int i = 1; i <= maxCards; ++i) {
            const int col = (i - 1) % 4;
            const int row = (i - 1) / 4;
            const int x = 80 + col * 610;
            const int y = 120 + row * 330;
            const QString gif = gifDir + QStringLiteral("/asuna_motion_group_%1.gif")
                                            .arg(i, 2, 10, QLatin1Char('0'));
            images += QStringLiteral(
                "  Rectangle { x:%1; y:%2; width:560; height:300; radius:18; clip:true;\n"
                "    AnimatedImage { anchors.fill:parent; source:\"file:///%3\"; "
                "fillMode:Image.PreserveAspectCrop; cache:false }\n"
                "  }\n").arg(x).arg(y).arg(gif);
        }
        qml = QStringLiteral("import QtQuick 2.15\nRectangle {\n  color:\"transparent\"\n%1}\n")
                  .arg(images);
        LOG_INFO << "性能验证模式：16 路分组 GIF + 全屏壁纸 GIF 同时播放";
    } else {
        qml = QStringLiteral(
            "import QtQuick 2.15\n"
            "Rectangle {\n"
            "  color: \"transparent\"\n"
            "  Image {\n"
            "    anchors.fill: parent\n"
            "    source: \"file:///%1\"\n"
            "    fillMode: Image.PreserveAspectCrop\n"
            "  }\n"
            "  Rectangle { x:60; y:60; width:480; height:272; radius:18;\n"
            "    color:\"#33000000\"; border.color:\"#66ffffff\"; border.width:1 }\n"
            "  Rectangle { x:600; y:60; width:480; height:272; radius:18;\n"
            "    color:\"#33000000\"; border.color:\"#66ffffff\"; border.width:1 }\n"
            "}\n"
        ).arg(imgPath);
    }

    view.setSource(QUrl::fromLocalFile(
        QCoreApplication::applicationDirPath() + QStringLiteral("/qml_probe.qml")));
    // 直接写 QML 文件再加载，避免 QUrl 内联转义问题
    QFile f(QCoreApplication::applicationDirPath() + QStringLiteral("/qml_probe.qml"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        f.write(qml.toUtf8());
        f.close();
        view.setSource(QUrl::fromLocalFile(f.fileName()));
    }
    QObject::connect(&view, &QQuickView::statusChanged, &view,
                     [&view](QQuickView::Status s) {
        LOG_INFO << "QML status=" << static_cast<int>(s);
        if (s == QQuickView::Error) {
            for (const QQmlError& e : view.errors()) {
                LOG_ERROR << "QML 错误：" << e.toString().toStdString()
                          << " line=" << e.line();
            }
        }
    });

    view.showFullScreen();

    // 对照开关：默认挂 WorkerW；--qml-probe-noparent 则不挂，用于定位
    // 是 SetParent 导致不绘制，还是图片路径/QML 本身的问题。
    bool doSetParent = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--qml-probe-noparent") == 0 ||
            std::strcmp(argv[i], "--qml-probe-load") == 0 ||
            std::strcmp(argv[i], "--qml-probe-single") == 0 ||
            std::strcmp(argv[i], "--qml-probe-video") == 0) doSetParent = false;
    }
    HWND hwnd = reinterpret_cast<HWND>(view.winId());
    HWND workerW = findWorkerW();
    LOG_INFO << "QQuickWindow hwnd=" << hwnd << " workerW=" << workerW
             << " doSetParent=" << doSetParent;
    if (doSetParent && hwnd && workerW) {
        ::SetParent(hwnd, workerW);
        ::SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        LOG_INFO << "已 SetParent 到 WorkerW";
    } else {
        LOG_INFO << "未 SetParent（对照模式）";
    }

    // 记录 RHI 后端到日志
    QTimer::singleShot(1500, [&view] {
        if (view.rendererInterface()) {
            LOG_INFO << "RHI 后端已创建 (rendererInterface 非空)";
        } else {
            LOG_WARNING << "RHI 后端未创建 (rendererInterface 为空)";
        }
        LOG_INFO << "QML status=" << static_cast<int>(view.status());
        for (const QQmlError& e : view.errors()) {
            LOG_ERROR << "QML 延迟错误：" << e.toString().toStdString()
                      << " line=" << e.line();
        }
        LOG_INFO << "窗口可见=" << view.isVisible() << " 尺寸=" << view.size().width()
                 << "x" << view.size().height();
        QObject* wall = view.rootObject()->property("wallPlayerRef").value<QObject*>();
        if (wall) {
            LOG_INFO << "wallPlayer state=" << wall->property("playbackState").toInt()
                     << " media=" << wall->property("mediaStatus").toInt()
                     << " pos=" << wall->property("position").toLongLong()
                     << " err=" << wall->property("errorString").toString().toStdString();
        } else {
            LOG_WARNING << "未找到 wallPlayer";
        }
        QObject* first = view.rootObject()->property("firstPlayerRef").value<QObject*>();
        if (first) {
            LOG_INFO << "player1 state=" << first->property("playbackState").toInt()
                     << " media=" << first->property("mediaStatus").toInt()
                     << " pos=" << first->property("position").toLongLong();
        }
    });

    return app.exec();
}
