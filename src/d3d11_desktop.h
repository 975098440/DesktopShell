#pragma once

// 原生 Win32 + D3D11 桌面背景合成层。
//
// 设计要点（商业化桌面壁纸的核心）：
//  - 不用 QOpenGLWidget / QPainter：它们依赖 Qt 窗口上下文，在"置底透明 +
//    隐藏原生图标"的窗口上要么建不出 GL 上下文，要么逐帧 CPU 光栅化。
//  - 自己 CreateWindowEx 一个原生 HWND，SetParent 到 Explorer 的 WorkerW，
//    让窗口真正位于桌面层（和 Wallpaper Engine 同一层级做法）。
//  - D3D11CreateDevice + DXGI 交换链；GIF/视频帧作为纹理常驻显存，
//    HLSL 一次 draw call 合成壁纸 + 全部分组圆角背景，CPU 不再逐帧画大图。
//
// 线程模型：所有 D3D11 调用都在 ownHwnd 所在线程（GUI 线程）的 render() 里，
// 外部只通过 setWallpaper/setGroup 传 QImage（拷贝到纹理），不跨线程碰设备。

#include <windows.h>
#include <d3d11.h>

#include <QImage>
#include <QMap>
#include <QRect>
#include <QString>

class D3D11Desktop {
public:
    D3D11Desktop();
    ~D3D11Desktop();

    // 创建原生桌面层窗口并挂到 WorkerW。返回是否成功。
    bool initialize(HWND workerW, int width, int height);
    void shutdown();

    // 全屏壁纸（cover 铺满，无黑边）。传入 QImage 会上传为纹理。
    void setWallpaper(const QImage& image);

    // 分组背景：image + 目标矩形 + 圆角半径。同 key 覆盖更新。
    void setGroup(const QString& key, const QImage& image,
                  const QRect& rect, int radius, int dimAlpha = 30);
    void setGroupRect(const QString& key, const QRect& rect, int radius);
    void removeGroup(const QString& key);
    bool hasGroup(const QString& key) const;
    void clearGroups();

    // 尺寸变化（多显示器/分辨率）
    void resize(int width, int height);

    // 合成一帧（由外部 QTimer 驱动，例如 24fps）。
    void render();

    // 窗口句柄（供调试/层级验证）
    HWND hwnd() const { return m_hwnd; }
    bool isInitialized() const { return m_initialized; }

private:
    struct Layer {
        QImage image;
        ID3D11Texture2D* texture = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        QRect rect;
        int radius = 18;
        int dimAlpha = 30;   // 背景压暗 0..255
        bool textureDirty = true;
    };

    bool createDeviceSwapChain(int width, int height);
    bool compileShaders();
    bool createQuadBuffers();
    void releaseLayer(Layer& layer);
    void uploadLayer(Layer& layer);
    void drawLayer(Layer& layer, bool isWallpaper);
    void updateViewportConst(int width, int height);

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    HWND m_hwnd = nullptr;
    HWND m_parent = nullptr;
    bool m_initialized = false;
    int m_width = 0;
    int m_height = 0;

    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_context = nullptr;
    IDXGISwapChain* m_swapChain = nullptr;
    ID3D11RenderTargetView* m_rtv = nullptr;

    ID3D11VertexShader* m_vs = nullptr;
    ID3D11PixelShader* m_ps = nullptr;
    ID3D11InputLayout* m_inputLayout = nullptr;

    ID3D11Buffer* m_vb = nullptr;
    ID3D11Buffer* m_ib = nullptr;
    ID3D11SamplerState* m_sampler = nullptr;

    // 常量缓冲：每个 draw 前更新（目标矩形、圆角、压暗、纹理尺寸等）
    ID3D11Buffer* m_cbPerLayer = nullptr;
    struct CBPerLayer {
        float dstRect[4];     // x, y, w, h（像素，相对 render target）
        float texSize[2];     // 纹理像素尺寸
        float viewport[2];    // render target 尺寸
        float radius;         // 圆角半径（像素）
        float dimAlpha;       // 压暗 0..1
        float isWallpaper;    // 壁纸层跳过圆角
        float pad;
    };
    ID3D11Buffer* m_cbViewport = nullptr;
    struct CBViewport {
        float viewport[2];
        float pad[2];
    };

    Layer m_wallpaper;
    QMap<QString, Layer> m_groups;
};
