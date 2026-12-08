#include "gpu_background.h"

#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLContext>
#include <QFileInfo>
#include <QScreen>
#include <QGuiApplication>

#include "logger_adapter.h"

namespace {

// 顶点着色器：把归一化的矩形 [-1,1] 映射到目标区域，输出局部 uv 供 cover 采样。
const char* kVertexShader = R"(
#version 330 core
layout(location = 0) in vec2 aPos;      // 0..1 单位矩形
uniform vec2 uTargetPos;                 // 目标左上角（像素，GL 坐标系原点在左下）
uniform vec2 uTargetSize;                // 目标宽高（像素）
uniform vec2 uViewport;                  // 画布宽高（像素）
out vec2 vUv;
void main() {
    vUv = aPos;
    vec2 px = uTargetPos + aPos * uTargetSize;
    vec2 ndc = (px / uViewport) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)";

// 片元着色器：cover 缩放 + 圆角 SDF 裁剪 + 压暗渐变，全部 GPU 完成。
const char* kFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uTexture;
uniform vec2 uTexSize;
uniform vec2 uTargetSize;
uniform float uRadius;
uniform float uOpacity;
uniform float uScrimTop;
uniform float uScrimBottom;
uniform int uRoundClip;
out vec4 fragColor;

void main() {
    // cover：按目标/纹理宽高的较大缩放比裁切，居中采样
    float scale = max(uTargetSize.x / uTexSize.x, uTargetSize.y / uTexSize.y);
    vec2 shown = uTexSize * scale;
    vec2 uv = (vUv * uTargetSize - (uTargetSize - shown) * 0.5) / shown;
    uv = clamp(uv, 0.0, 1.0);
    vec4 color = texture(uTexture, uv);

    // 圆角矩形 SDF：区域内 alpha=1，边缘 1px 抗锯齿
    if (uRoundClip == 1) {
        vec2 half = uTargetSize * 0.5;
        vec2 q = abs((vUv - 0.5) * uTargetSize) - half + uRadius;
        float dist = min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - uRadius;
        float aa = 1.0 - smoothstep(-1.0, 1.0, dist);
        color.a *= aa;
    }

    color.a *= uOpacity;
    // 上浅下深的压暗，保证标题/条目文字可读
    float scrim = mix(uScrimBottom, uScrimTop, vUv.y);
    color.rgb = mix(color.rgb, vec3(0.03, 0.05, 0.08), scrim);
    fragColor = color;
}
)";

} // namespace

GpuBackgroundLayer::GpuBackgroundLayer(QWidget* parent) : QOpenGLWidget(parent) {
    // 透明分层：未覆盖区域完全透出系统壁纸 / 原生桌面。
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    // 背景层不接收鼠标，事件全部交给上层 DesktopView。
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

GpuBackgroundLayer::~GpuBackgroundLayer() {
    makeCurrent();
    for (Layer& layer : m_layers) {
        delete layer.texture;
        layer.texture = nullptr;
    }
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    delete m_program;
    m_program = nullptr;
    doneCurrent();
}

void GpuBackgroundLayer::initializeGL() {
    if (!initializeOpenGLFunctions()) {
        LOG_WARNING << "GPU 背景层初始化失败：OpenGL 3.3 Core 不可用";
        return;
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);

    m_program = new QOpenGLShaderProgram(this);
    if (!m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader)
        || !m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader)
        || !m_program->link()) {
        LOG_WARNING << "GPU 背景层着色器编译失败 log="
                    << m_program->log().toStdString();
        return;
    }
    // 单位矩形 VAO/VBO 一次创建，之后每帧复用，避免反复 glGen/glDelete。
    static const GLfloat verts[] = {
        0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,
        0.0f, 1.0f,  1.0f, 0.0f,  1.0f, 1.0f,
    };
    glGenVertexArrays(1, &m_vao);
    glBindVertexArray(m_vao);
    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);

    LOG_INFO << "GPU 背景层已初始化（着色器链接成功）";
}

void GpuBackgroundLayer::resizeGL(int w, int h) {
    glViewport(0, 0, w, h);
    update();
}

void GpuBackgroundLayer::setWallpaper(const QImage& frame) {
    m_wallpaper = frame;
    m_wallpaperDirty = true;
    update();
}

void GpuBackgroundLayer::setGroupBackground(const QString& key, const QImage& frame,
                                            const QRect& rect, int radius) {
    makeCurrent();
    Layer& layer = m_layers[key];
    if (!layer.texture) {
        layer.texture = new QOpenGLTexture(QOpenGLTexture::Target2D);
        layer.texture->setMinificationFilter(QOpenGLTexture::Linear);
        layer.texture->setMagnificationFilter(QOpenGLTexture::Linear);
        layer.texture->setWrapMode(QOpenGLTexture::ClampToEdge);
    }
    if (!frame.isNull()) {
        layer.texture->setData(frame, QOpenGLTexture::DontGenerateMipMaps);
    }
    layer.rect = rect;
    layer.radius = radius;
    layer.dirtyGeometry = true;
    doneCurrent();
    update();
}

void GpuBackgroundLayer::removeGroupBackground(const QString& key) {
    auto it = m_layers.find(key);
    if (it == m_layers.end()) return;
    makeCurrent();
    delete it.value().texture;
    doneCurrent();
    m_layers.erase(it);
    update();
}

void GpuBackgroundLayer::clearGroupBackgrounds() {
    makeCurrent();
    for (Layer& layer : m_layers) delete layer.texture;
    doneCurrent();
    m_layers.clear();
    update();
}

void GpuBackgroundLayer::setGroupRect(const QString& key, const QRect& rect, int radius) {
    auto it = m_layers.find(key);
    if (it == m_layers.end()) return;
    Layer& layer = it.value();
    // 几何未变就不 update，避免 paintEvent 同步几何时触发无限重绘。
    if (layer.rect == rect && layer.radius == radius) return;
    layer.rect = rect;
    layer.radius = radius;
    update();
}

void GpuBackgroundLayer::paintGL() {
    if (!m_program || !m_program->isLinked()) return;

    // 清成全透明：系统壁纸与原生桌面从空洞透出。
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    const QSize vp = size();
    if (vp.isEmpty()) return;

    m_program->bind();

    glBindVertexArray(m_vao);

    m_program->setUniformValue("uViewport", QVector2D(vp.width(), vp.height()));

    // 壁纸：整屏，无圆角、不压暗。
    if (!m_wallpaper.isNull()) {
        if (m_wallpaperDirty && m_layers.contains(QStringLiteral("__wallpaper__"))) {
            m_layers[QStringLiteral("__wallpaper__")].texture->setData(
                m_wallpaper, QOpenGLTexture::DontGenerateMipMaps);
            m_wallpaperDirty = false;
        }
        Layer& layer = m_layers[QStringLiteral("__wallpaper__")];
        if (!layer.texture) {
            layer.texture = new QOpenGLTexture(QOpenGLTexture::Target2D);
            layer.texture->setMinificationFilter(QOpenGLTexture::Linear);
            layer.texture->setMagnificationFilter(QOpenGLTexture::Linear);
            layer.texture->setWrapMode(QOpenGLTexture::ClampToEdge);
            layer.texture->setData(m_wallpaper, QOpenGLTexture::DontGenerateMipMaps);
            m_wallpaperDirty = false;
        }
        QRect full(0, 0, vp.width(), vp.height());
        m_program->setUniformValue("uTargetPos", QVector2D(0.0f, 0.0f));
        m_program->setUniformValue("uTargetSize", QVector2D(full.width(), full.height()));
        m_program->setUniformValue("uTexSize", QVector2D(m_wallpaper.width(), m_wallpaper.height()));
        m_program->setUniformValue("uRadius", 0.0f);
        m_program->setUniformValue("uOpacity", 1.0f);
        m_program->setUniformValue("uScrimTop", 0.0f);
        m_program->setUniformValue("uScrimBottom", 0.0f);
        m_program->setUniformValue("uRoundClip", 0);
        layer.texture->bind(m_textureUnit);
        m_program->setUniformValue("uTexture", m_textureUnit);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    // 分组背景：圆角 + 压暗。
    for (auto it = m_layers.constBegin(); it != m_layers.constEnd(); ++it) {
        const QString key = it.key();
        if (key == QStringLiteral("__wallpaper__")) continue;
        const Layer& layer = it.value();
        if (!layer.texture || layer.rect.isEmpty()) continue;

        // Qt 坐标原点左上 → GL 坐标原点左下
        const float y = vp.height() - layer.rect.bottom();
        m_program->setUniformValue("uTargetPos", QVector2D(layer.rect.left(), y));
        m_program->setUniformValue("uTargetSize", QVector2D(layer.rect.width(), layer.rect.height()));
        const int texW = layer.texture->width();
        const int texH = layer.texture->height();
        m_program->setUniformValue("uTexSize", QVector2D(texW, texH));
        m_program->setUniformValue("uRadius", static_cast<float>(layer.radius));
        m_program->setUniformValue("uOpacity", 0.72f);
        m_program->setUniformValue("uScrimTop", 0.18f);
        m_program->setUniformValue("uScrimBottom", 0.42f);
        m_program->setUniformValue("uRoundClip", 1);
        layer.texture->bind(m_textureUnit);
        m_program->setUniformValue("uTexture", m_textureUnit);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    glBindVertexArray(0);
    m_program->release();
}
