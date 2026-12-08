import QtQuick 2.15

// 商业级桌面壳视觉层：全部由 Qt Quick Scene Graph / RHI(D3D11) 合成。
// C++ 侧只提供绘制快照（shell）并处理输入；GIF 由 AnimatedImage 解码为
// GPU 纹理，CPU 不再逐帧做 QPainter 缩放、圆角裁剪与半透明合成。

Item {
    id: root
    anchors.fill: parent
    clip: true

    property int wallpaperFill: shell.wallpaperStyle === 1 ? Image.PreserveAspectFit
                              : shell.wallpaperStyle === 2 ? Image.Stretch
                              : shell.wallpaperStyle === 3 ? Image.Tile
                              : Image.PreserveAspectCrop

    // AnimatedSprite 在 running=true 时每帧都会请求 update()，即使帧率只有 7fps。
    // 手动推进 currentFrame 可以把场景图重绘压到 7fps，纹理仍只上传一次。
    property int spriteFrame: 0
    property int wallSpriteFrame: 0
    Timer {
        interval: 143
        running: !shell.paused
        repeat: true
        onTriggered: {
            root.spriteFrame = (root.spriteFrame + 1) % 8
            root.wallSpriteFrame = (root.wallSpriteFrame + 1) % 12
        }
    }

    // ---------------------------------------------------------------- 壁纸
    // 商业级做法：优先播放预烘焙精灵图集，纹理一次性上传显存，逐帧只切换 UV。
    // 没有配套图集时回退到原来的 AnimatedImage（QMovie CPU 解码）。
    property bool wallpaperHasSprite: shell.hasSprite(shell.wallpaperPath)

    Loader {
        anchors.fill: parent
        sourceComponent: root.wallpaperHasSprite ? wallSpriteComponent : wallGifComponent
    }

    Component {
        id: wallSpriteComponent
        AnimatedSprite {
            anchors.fill: parent
            source: shell.spriteUrl(shell.wallpaperPath)
            frameWidth: 1280; frameHeight: 720
            frameCount: 12
            frameRate: 7
            running: false
            currentFrame: root.wallSpriteFrame
            smooth: true
        }
    }

    Component {
        id: wallGifComponent
        AnimatedImage {
            anchors.fill: parent
            source: shell.fileUrl(shell.wallpaperPath)
            fillMode: root.wallpaperFill
            playing: !shell.paused
            cache: false
            asynchronous: true
        }
    }

    // ---------------------------------------------------------------- 标题栏按钮
    component CardButton : Item {
        property rect buttonRect
        property string iconKey
        property point origin: Qt.point(0, 0)
        property bool active: false

        x: buttonRect.x - origin.x
        y: buttonRect.y - origin.y
        width: buttonRect.width
        height: buttonRect.height
        visible: width > 0 && height > 0

        Rectangle {
            anchors.fill: parent
            radius: 8
            color: parent.active ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.06)
            border.color: parent.active ? Qt.rgba(1, 1, 1, 0.28) : "transparent"
            border.width: 1
        }
        Image {
            anchors.fill: parent
            anchors.margins: 4
            source: shell.iconUrl(parent.iconKey)
            opacity: parent.active ? 1.0 : 0.72
            smooth: true
        }
    }

    // ---------------------------------------------------------------- 分组卡片
    Repeater {
        model: shell
        delegate: Item {
            // 柔和投影：两层低透明度扩散，克制浮起感
            Rectangle {
                x: groupRect.x - 8; y: groupRect.y - 8
                width: groupRect.width + 16; height: groupRect.height + 16
                radius: 24
                color: Qt.rgba(0, 0, 0, 0.22)
            }
            Rectangle {
                x: groupRect.x - 3; y: groupRect.y - 3
                width: groupRect.width + 6; height: groupRect.height + 6
                radius: 19
                color: Qt.rgba(0, 0, 0, 0.16)
            }

            Rectangle {
                id: card
                x: groupRect.x
                y: groupRect.y
                width: groupRect.width
                height: groupRect.height
                radius: model.radius
                clip: true
                border.color: Qt.rgba(1, 1, 1, 0.12)
                border.width: 1
                gradient: Gradient {
                    GradientStop { position: 0; color: "#26303d" }
                    GradientStop { position: 1; color: "#111622" }
                }

                property point origin: Qt.point(groupRect.x, groupRect.y)

                // 用户背景：优先精灵图集（零 CPU 解码），否则回退 AnimatedImage。
                Loader {
                    anchors.fill: parent
                    visible: backgroundPath !== ""
                    sourceComponent: shell.hasSprite(backgroundPath)
                                     ? cardSpriteComponent : cardGifComponent
                }

                Component {
                    id: cardSpriteComponent
                    AnimatedSprite {
                        anchors.fill: parent
                        source: shell.spriteUrl(backgroundPath)
                        frameWidth: 400; frameHeight: 225
                        frameCount: 8
                        frameRate: 7
                        running: false
                        currentFrame: collapsed ? 0 : root.spriteFrame
                        smooth: true
                        opacity: 0.72
                    }
                }

                Component {
                    id: cardGifComponent
                    AnimatedImage {
                        anchors.fill: parent
                        source: shell.fileUrl(backgroundPath)
                        fillMode: Image.PreserveAspectCrop
                        playing: !shell.paused && !collapsed
                        cache: false
                        asynchronous: true
                        opacity: 0.72
                    }
                }

                // 上浅下深压暗层，保证文字在任意 GIF/图片上可读
                Rectangle {
                    anchors.fill: parent
                    visible: backgroundPath !== ""
                    gradient: Gradient {
                        GradientStop { position: 0; color: Qt.rgba(8, 12, 20, 0.42) }
                        GradientStop { position: 1; color: Qt.rgba(8, 12, 20, 0.62) }
                    }
                }

                // 顶部高光
                Rectangle {
                    x: card.radius; y: 1
                    width: Math.max(0, card.width - 2 * card.radius)
                    height: 1
                    color: Qt.rgba(1, 1, 1, 0.21)
                }

                // ------------------------------------------------------------ 标题栏
                Rectangle {
                    x: 0; y: 0
                    width: parent.width
                    height: headerHeight
                    color: Qt.rgba(0, 0, 0, 0.26)
                    clip: true

                    Rectangle {
                        width: 6; height: 6; radius: 3
                        x: 14; y: parent.height / 2 - 3
                        color: Qt.lighter(groupColor, 1.25)
                    }
                    Text {
                        x: 28
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(40, parent.width - 190)
                        text: title
                        color: "#f6f9fe"
                        font.pixelSize: 14
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 1
                        color: Qt.rgba(1, 1, 1, 0.06)
                    }

                    CardButton {
                        origin: card.origin
                        buttonRect: foldRect
                        iconKey: collapsed ? "btn_fold_up" : "btn_fold_down"
                    }
                    CardButton {
                        origin: card.origin
                        buttonRect: backgroundRect
                        iconKey: "btn_image"
                    }
                    CardButton {
                        origin: card.origin
                        buttonRect: refreshRect
                        iconKey: "btn_refresh"
                        visible: refreshable && buttonRect.width > 0
                    }
                    Repeater {
                        model: mediaRects
                        delegate: CardButton {
                            origin: card.origin
                            buttonRect: modelData
                            iconKey: index === 0 ? "btn_prev"
                                   : index === 1 ? (mediaPlaying ? "btn_pause" : "btn_play")
                                   : "btn_next"
                            active: index === 1 && mediaPlaying
                        }
                    }
                    CardButton {
                        origin: card.origin
                        buttonRect: pinRect
                        iconKey: pinned ? "btn_pin_fill" : "btn_pin"
                        active: pinned
                    }
                }

                // ------------------------------------------------------------ 条目
                Repeater {
                    model: itemsModel
                    delegate: Item {
                        x: model.rect.x - groupRect.x
                        y: model.rect.y - groupRect.y
                        width: model.rect.width
                        height: model.rect.height
                        visible: width > 0 && height > 0 && !collapsed

                        // 行底：斑马纹 / hover / 选中
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 2
                            radius: 8
                            visible: model.rank > 0 || model.selected || model.hovered
                            color: model.selected ? Qt.rgba(1, 1, 1, 0.20)
                                 : model.hovered ? Qt.rgba(1, 1, 1, 0.10)
                                 : (model.rank % 2 === 0 ? Qt.rgba(1, 1, 1, 0.03) : "transparent")
                            border.color: model.selected ? Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.6) : "transparent"
                            border.width: 1
                        }

                        // 列表型条目（热搜 / 最近 / 播放 / 搜索）
                        Item {
                            anchors.fill: parent
                            visible: model.rank > 0
                            Rectangle {
                                id: rankBadge
                                x: 4; y: 6
                                width: 22; height: parent.height - 12
                                radius: 7
                                color: model.rank === 1 ? "#f5b942"
                                     : model.rank === 2 ? "#c7d1de"
                                     : model.rank === 3 ? "#c67e4c"
                                     : Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.55)
                                Text {
                                    anchors.centerIn: parent
                                    text: model.rank
                                    color: model.rank <= 2 ? "#261e0c" : "#ffffff"
                                    font.pixelSize: 11
                                    font.bold: true
                                }
                            }
                            Rectangle {
                                id: hotPill
                                anchors.right: parent.right
                                anchors.rightMargin: 4
                                anchors.verticalCenter: parent.verticalCenter
                                width: model.hotText ? Math.min(112, model.hotText.length * 11 + 16) : 0
                                height: 20
                                radius: 10
                                visible: width > 0
                                color: Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.24)
                                border.color: Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.45)
                                border.width: 1
                                Text {
                                    anchors.centerIn: parent
                                    text: model.hotText
                                    color: Qt.lighter(groupColor, 1.45)
                                    font.pixelSize: 10
                                    font.bold: true
                                }
                            }
                            Text {
                                x: rankBadge.width + 14
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.max(20, parent.width - rankBadge.width - hotPill.width - 22)
                                text: model.name
                                color: "#f6f9fe"
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: 10
                                anchors.bottom: parent.bottom
                                width: parent.width - 20
                                text: model.lyric
                                color: "#ec5c8c"
                                font.pixelSize: 11
                                elide: Text.ElideRight
                                visible: model.lyric !== ""
                            }
                        }

                        // 图标型条目（本地文件 / 分类 / 自定义分组）
                        Item {
                            anchors.fill: parent
                            visible: model.rank <= 0
                            Rectangle {
                                x: parent.width / 2 - 40
                                y: 6
                                width: 80; height: 80
                                radius: 14
                                color: model.selected ? Qt.rgba(1, 1, 1, 0.20)
                                     : model.hovered ? Qt.rgba(1, 1, 1, 0.10)
                                     : "transparent"
                            }
                            Image {
                                x: parent.width / 2 - 32
                                y: 6
                                width: 64; height: 64
                                source: shell.iconUrl(model.iconKey)
                                visible: model.iconKey !== ""
                                smooth: true
                            }
                            Rectangle {
                                x: 0; y: 70
                                width: parent.width
                                height: Math.min(40, parent.height - 70)
                                radius: 7
                                color: Qt.rgba(10, 14, 22, 0.46)
                            }
                            Text {
                                x: 3; y: 68
                                width: parent.width - 6
                                height: Math.min(36, parent.height - 68)
                                text: model.name
                                color: "#f6f9fe"
                                font.pixelSize: 12
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignTop
                                wrapMode: Text.WrapAnywhere
                                elide: Text.ElideRight
                            }
                            Rectangle {
                                x: 6; y: 58
                                width: Math.max(0, parent.width - 12)
                                height: 20
                                radius: 10
                                visible: model.hotText !== ""
                                color: Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.24)
                                border.color: Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.45)
                                border.width: 1
                                Text {
                                    anchors.centerIn: parent
                                    text: model.hotText
                                    color: Qt.lighter(groupColor, 1.5)
                                    font.pixelSize: 10
                                    font.bold: true
                                }
                            }
                        }
                    }
                }

                // 空分组投放提示
                Text {
                    anchors.centerIn: parent
                    text: "拖放文件到此处"
                    color: "#a8b3c6"
                    font.pixelSize: 12
                    visible: false
                }

                // 细滚动条
                Item {
                    anchors.fill: parent
                    visible: !collapsed && contentHeight > viewHeight && viewHeight > 0
                    property int trackTop: headerHeight + 6
                    property int trackH: Math.max(20, viewHeight - 12)
                    property int thumbH: Math.max(24, trackH * viewHeight / Math.max(1, contentHeight))
                    property int maxScroll: Math.max(1, contentHeight - viewHeight)
                    property int thumbY: trackTop + (trackH - thumbH) * scroll / maxScroll
                    Rectangle {
                        x: parent.width - 6; y: parent.trackTop
                        width: 4; height: parent.trackH
                        radius: 2
                        color: Qt.rgba(1, 1, 1, 0.06)
                    }
                    Rectangle {
                        x: parent.width - 6; y: parent.thumbY
                        width: 4; height: parent.thumbH
                        radius: 2
                        color: Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.75)
                    }
                }

                // 四角缩放抓手
                Repeater {
                    model: [
                        Qt.point(0, 0), Qt.point(card.width, 0),
                        Qt.point(0, card.height), Qt.point(card.width, card.height)
                    ]
                    delegate: Item {
                        x: model.x - 9; y: model.y - 9
                        width: 18; height: 18
                        visible: !collapsed
                        Rectangle {
                            x: 4; y: 4; width: 8; height: 1
                            color: Qt.rgba(1, 1, 1, 0.23)
                        }
                        Rectangle {
                            x: 4; y: 4; width: 1; height: 8
                            color: Qt.rgba(1, 1, 1, 0.23)
                        }
                    }
                }

                // 拖动目标高亮
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: card.radius
                    color: Qt.rgba(groupColor.r, groupColor.g, groupColor.b, 0.10)
                    border.color: groupColor
                    border.width: 2
                    visible: dropTarget
                }
            }
        }
    }

    // Windows 式拖拽框选
    Rectangle {
        visible: shell.rubberBandVisible
        x: shell.rubberBand.x
        y: shell.rubberBand.y
        width: shell.rubberBand.width
        height: shell.rubberBand.height
        radius: 6
        color: Qt.rgba(84, 142, 255, 0.18)
        border.color: Qt.rgba(158, 198, 255, 0.92)
        border.width: 1
    }
}
