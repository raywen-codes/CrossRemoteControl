#include "remote_view_widget.h"
#include "theme.h"
#include "../video/ffmpeg_decoder.h"
#include "rtc_core_api.h"
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QCloseEvent>
#include <QPainter>
#include <QOpenGLFunctions>
#include <spdlog/spdlog.h>
#include <cstdint>
#include <cstring>
#include <cmath>

// Simple binary input event structs for control channel (role 1)
// x, y are normalized [0.0, 1.0] for mouse events
#pragma pack(push, 1)
struct RCMouseEvent {
    uint8_t type;      // 0=down, 1=up, 2=move, 3=wheel
    uint8_t button;    // 0=left, 1=middle, 2=right
    float norm_x;      // normalized [0.0, 1.0]
    float norm_y;      // normalized [0.0, 1.0]
    int32_t wheel_delta;
};

struct RCKeyEvent {
    uint8_t action;    // 0=down, 1=up
    uint32_t key_code;
    uint8_t modifiers; // bit0=ctrl, bit1=alt, bit2=shift, bit3=meta
};
#pragma pack(pop)

extern "C" {
#include <libavutil/frame.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

// ============================================================================
// RemoteViewWidget — 控制端远程桌面显示组件
//
// 基于 QOpenGLWidget 实现硬件加速渲染。
// 保持视频原始比例，比例不一致时填充黑边。
// 鼠标坐标按归一化 [0,1] 发送，适配不同分辨率。
//
// 线程模型：
//   主线程:    paintGL (OpenGL 渲染), 输入事件, initDecoder
//   解码线程:  等待数据包 → decode → push 到解码器内部队列
//   刷新:     30fps QTimer → update() → paintGL → tryGetFrame (非阻塞)
// ============================================================================

RemoteViewWidget::RemoteViewWidget(const QString& sessionId, QWidget* parent)
    : QOpenGLWidget(parent), session_id_(sessionId)
{
    setProperty("class", "remote-view");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);

    // 解码器不再从构造函数自动初始化 — 由 MainWindow 在编解码协商完成后调用 initDecoder(format)
}

RemoteViewWidget::~RemoteViewWidget()
{
    makeCurrent();
    stopDecodeThread();

    // 清理残余数据包
    {
        QMutexLocker lock(&packet_mutex_);
        while (!packet_queue_.empty())
            packet_queue_.pop();
    }
    packet_cond_.wakeAll();

    if (sws_ctx_) sws_freeContext(sws_ctx_);
    if (rgb_buf_) av_free(rgb_buf_);
    doneCurrent();
}

// ============================================================================
// OpenGL 初始化
// ============================================================================

void RemoteViewWidget::initializeGL()
{
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    f->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
}

void RemoteViewWidget::resizeGL(int w, int h)
{
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    f->glViewport(0, 0, w, h);
}

// ============================================================================
// 解码器延迟初始化
// ============================================================================

void RemoteViewWidget::initDecoder(CodecFormat format)
{
    decoder_ = std::make_unique<FFmpegDecoder>(format);
    if (!decoder_->init()) {
        SPDLOG_ERROR("[RemoteViewWidget] 解码器初始化失败 (format={})",
                      static_cast<int>(format));
        return;
    }

    if (!decoder_->isReady()) {
        SPDLOG_ERROR("[RemoteViewWidget] 解码器不可用");
        return;
    }

    startDecodeThread();

    // 30fps 刷新定时器: 非阻塞驱动 paintGL
    refresh_timer_ = new QTimer(this);
    refresh_timer_->setTimerType(Qt::PreciseTimer);
    connect(refresh_timer_, &QTimer::timeout, this, [this]() {
        update();
    });
    refresh_timer_->start(1000 / 30);

    // 视频超时检测: 连接后若长时间无视频数据则提示用户
    video_timeout_timer_ = new QTimer(this);
    video_timeout_timer_->setSingleShot(true);
    connect(video_timeout_timer_, &QTimer::timeout, this, [this]() {
        update(); // 触发 paintGL 绘制警告
    });
    video_timeout_timer_->start(kVideoTimeoutMs);

    SPDLOG_INFO("[RemoteViewWidget] 解码器就绪, 等待视频数据... sid={}",
                session_id_.toStdString());
}

// ============================================================================
// 视频数据到达 (主线程, 来自 RTC on_data → QueuedConnection)
// ============================================================================

void RemoteViewWidget::onVideoData(const uint8_t* data, size_t len)
{
    if (!decoder_ || !decoder_->isReady()) return;

    // 首帧到达 → 停止超时警告
    if (!first_frame_received_) {
        first_frame_received_ = true;
        if (video_timeout_timer_) {
            video_timeout_timer_->stop();
        }
        SPDLOG_INFO("[RemoteViewWidget] 首帧视频数据到达 sid={}", session_id_.toStdString());
    }

    {
        QMutexLocker lock(&packet_mutex_);
        packet_queue_.emplace(data, data + len);
    }
    packet_cond_.wakeOne();
}

// ============================================================================
// 解码线程 (std::thread)
// ============================================================================

void RemoteViewWidget::startDecodeThread()
{
    decode_running_ = true;
    decode_thread_ = std::make_unique<std::thread>(&RemoteViewWidget::decodeLoop, this);
}

void RemoteViewWidget::stopDecodeThread()
{
    decode_running_ = false;
    packet_cond_.wakeAll();
    if (decode_thread_ && decode_thread_->joinable())
        decode_thread_->join();
}

void RemoteViewWidget::decodeLoop()
{
    while (decode_running_) {
        std::vector<uint8_t> pkt_data;
        {
            QMutexLocker lock(&packet_mutex_);
            if (packet_queue_.empty()) {
                packet_cond_.wait(&packet_mutex_, 100);
                continue;
            }
            pkt_data = std::move(packet_queue_.front());
            packet_queue_.pop();
        }

        if (!pkt_data.empty() && decoder_ && decoder_->isReady()) {
            decoder_->decode(pkt_data.data(), pkt_data.size());
        }
    }
}

// ============================================================================
// paintGL — OpenGL 硬件加速渲染 (主线程, 非阻塞)
// ============================================================================

void RemoteViewWidget::paintGL()
{
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    f->glClear(GL_COLOR_BUFFER_BIT);

    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);

    if (!decoder_ || !decoder_->isReady()) {
        painter.setPen(Qt::gray);
        painter.setFont(QFont("sans-serif", 12));
        painter.drawText(rect(), Qt::AlignCenter,
                         QString::fromUtf8("正在初始化解码器..."));
        return;
    }

    // 视频超时检测：连接建立但长时间无视频数据
    if (!first_frame_received_ && video_timeout_timer_ && !video_timeout_timer_->isActive()) {
        painter.setPen(QColor(255, 180, 60)); // 橙色警告
        painter.setFont(QFont("sans-serif", 13));
        QFontMetrics fm(painter.font());
        QString line1 = QString::fromUtf8("等待远程画面...");
        QString line2 = QString::fromUtf8("连接已建立，但尚未收到视频流");
        QString line3 = QString::fromUtf8("对端编码器可能初始化失败");
        int th = fm.height();
        int y = (height() - th * 4) / 2;
        painter.drawText(0, y, width(), th, Qt::AlignHCenter, line1);
        painter.setPen(QColor(180, 180, 180));
        painter.setFont(QFont("sans-serif", 10));
        QFontMetrics fm2(painter.font());
        int th2 = fm2.height();
        painter.drawText(0, y + th + 8, width(), th2, Qt::AlignHCenter, line2);
        painter.drawText(0, y + th + th2 + 16, width(), th2, Qt::AlignHCenter, line3);
        return;
    }

    // 非阻塞取帧 — 无帧时复用最后一帧，避免闪烁黑屏
    AVFrame* frame = nullptr;
    if (decoder_->tryGetFrame(frame) && frame) {
        int fw = frame->width;
        int fh = frame->height;

        // YUV → RGB conversion via sws_scale for QPainter rendering
        if (!sws_ctx_ || last_fw_ != fw || last_fh_ != fh) {
            if (sws_ctx_) sws_freeContext(sws_ctx_);
            sws_ctx_ = sws_getContext(fw, fh, (AVPixelFormat)frame->format,
                                      fw, fh, AV_PIX_FMT_RGB32,
                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (rgb_buf_) av_free(rgb_buf_);
            rgb_buf_ = (uint8_t*)av_malloc(av_image_get_buffer_size(AV_PIX_FMT_RGB32, fw, fh, 1));
            last_fw_ = fw;
            last_fh_ = fh;

            // Notify first rendered frame
            if (first_frame_drawn_ == 0) {
                first_frame_drawn_ = 1;
                SPDLOG_INFO("[RemoteViewWidget] 首帧渲染: {}x{} fmt={}", fw, fh, frame->format);
            }
        }

        if (sws_ctx_ && rgb_buf_) {
            uint8_t* dst[4] = { rgb_buf_, nullptr, nullptr, nullptr };
            int dst_stride[4] = { fw * 4, 0, 0, 0 };
            sws_scale(sws_ctx_, frame->data, frame->linesize, 0, fh, dst, dst_stride);

            QImage img(rgb_buf_, fw, fh, QImage::Format_RGB32);

            // 保持原始比例，填充黑边
            QRect target = rect();
            float scale = ((std::min)((float)target.width() / fw, (float)target.height() / fh));
            int dw = (int)(fw * scale), dh = (int)(fh * scale);
            int dx = (target.width() - dw) / 2, dy = (target.height() - dh) / 2;
            video_rect_ = QRect(dx, dy, dw, dh);  // 记录视频绘制区域用于坐标映射
            painter.drawImage(video_rect_, img);

            // 缓存当前帧，供后续无帧时复用 (深拷贝，rgb_buf_ 会被后续帧覆盖)
            last_frame_image_ = img.copy();
            last_frame_fw_ = fw;
            last_frame_fh_ = fh;
            has_last_frame_ = true;
        }
        av_frame_free(&frame);
    } else if (has_last_frame_) {
        // 无新解码帧 → 复用上一帧，避免闪烁黑屏
        QRect target = rect();
        float scale = ((std::min)((float)target.width() / last_frame_fw_,
                                  (float)target.height() / last_frame_fh_));
        int dw = (int)(last_frame_fw_ * scale), dh = (int)(last_frame_fh_ * scale);
        int dx = (target.width() - dw) / 2, dy = (target.height() - dh) / 2;
        video_rect_ = QRect(dx, dy, dw, dh);  // 更新绘制区域用于坐标映射
        painter.drawImage(video_rect_, last_frame_image_);
    }

    painter.end();
}

// ============================================================================
// 窗口关闭 → 发射 closed 信号，通知 MainWindow 执行 leaveRoom + 清理
// ============================================================================

void RemoteViewWidget::closeEvent(QCloseEvent* event)
{
    SPDLOG_INFO("[RemoteViewWidget] 窗口关闭: sid={}", session_id_.toStdString());
    emit closed(session_id_);
    event->accept();
}

// ============================================================================
// 坐标映射：widget 像素 → 视频帧归一化 [0,1]
// ============================================================================

void RemoteViewWidget::widgetToNormalized(int wx, int wy, float& nx, float& ny) const
{
    if (video_rect_.isEmpty() || last_fw_ <= 0 || last_fh_ <= 0) {
        // 尚未收到视频帧，使用 widget 尺寸回退
        nx = (float)wx / (float)(std::max)(1, width());
        ny = (float)wy / (float)(std::max)(1, height());
        return;
    }

    // 映射到视频帧坐标（去黑边偏移）
    float fx = (float)(wx - video_rect_.x()) / (float)video_rect_.width();
    float fy = (float)(wy - video_rect_.y()) / (float)video_rect_.height();

    // 钳制到 [0,1]
    nx = (std::max)(0.0f, (std::min)(1.0f, fx));
    ny = (std::max)(0.0f, (std::min)(1.0f, fy));
}

// ============================================================================
// 输入事件 → rc_session_send (主线程, 非阻塞)
// 鼠标坐标按归一化 [0,1] 发送
// ============================================================================

bool RemoteViewWidget::event(QEvent* ev)
{
    // 在事件分发前统一拦截输入事件: RTC session 未就绪时不处理
    if (!session_ready_) {
        switch (ev->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::MouseMove:
            case QEvent::Wheel:
            case QEvent::KeyPress:
            case QEvent::KeyRelease:
                ev->accept();
                return true;  // 事件已处理，不继续分发
            default:
                break;
        }
    }
    return QOpenGLWidget::event(ev);
}

void RemoteViewWidget::mousePressEvent(QMouseEvent* ev)
{
    QOpenGLWidget::mousePressEvent(ev);
    RCMouseEvent me{};
    me.type = 0;
    me.button = ev->button() == Qt::RightButton ? 2 :
                ev->button() == Qt::MiddleButton ? 1 : 0;
    widgetToNormalized((int)ev->position().x(), (int)ev->position().y(), me.norm_x, me.norm_y);
    rc_session_send(session_id_.toUtf8().constData(), 1,
                    reinterpret_cast<const uint8_t*>(&me), sizeof(me));
}

void RemoteViewWidget::mouseReleaseEvent(QMouseEvent* ev)
{
    QOpenGLWidget::mouseReleaseEvent(ev);
    RCMouseEvent me{};
    me.type = 1;
    me.button = ev->button() == Qt::RightButton ? 2 :
                ev->button() == Qt::MiddleButton ? 1 : 0;
    widgetToNormalized((int)ev->position().x(), (int)ev->position().y(), me.norm_x, me.norm_y);
    rc_session_send(session_id_.toUtf8().constData(), 1,
                    reinterpret_cast<const uint8_t*>(&me), sizeof(me));
}

void RemoteViewWidget::mouseMoveEvent(QMouseEvent* ev)
{
    QOpenGLWidget::mouseMoveEvent(ev);
    RCMouseEvent me{};
    me.type = 2;
    widgetToNormalized((int)ev->position().x(), (int)ev->position().y(), me.norm_x, me.norm_y);
    rc_session_send(session_id_.toUtf8().constData(), 1,
                    reinterpret_cast<const uint8_t*>(&me), sizeof(me));
}

void RemoteViewWidget::wheelEvent(QWheelEvent* ev)
{
    QOpenGLWidget::wheelEvent(ev);
    RCMouseEvent me{};
    me.type = 3;
    me.wheel_delta = static_cast<int32_t>(ev->angleDelta().y());
    widgetToNormalized((int)ev->position().x(), (int)ev->position().y(), me.norm_x, me.norm_y);
    rc_session_send(session_id_.toUtf8().constData(), 1,
                    reinterpret_cast<const uint8_t*>(&me), sizeof(me));
}

void RemoteViewWidget::keyPressEvent(QKeyEvent* ev)
{
    QOpenGLWidget::keyPressEvent(ev);
    RCKeyEvent ke{};
    ke.action = 0;
    ke.key_code = static_cast<uint32_t>(ev->nativeVirtualKey());
    if (ev->modifiers() & Qt::ControlModifier) ke.modifiers |= 0x01;
    if (ev->modifiers() & Qt::AltModifier)     ke.modifiers |= 0x02;
    if (ev->modifiers() & Qt::ShiftModifier)   ke.modifiers |= 0x04;
    if (ev->modifiers() & Qt::MetaModifier)    ke.modifiers |= 0x08;
    rc_session_send(session_id_.toUtf8().constData(), 1,
                    reinterpret_cast<const uint8_t*>(&ke), sizeof(ke));
}

void RemoteViewWidget::keyReleaseEvent(QKeyEvent* ev)
{
    QOpenGLWidget::keyReleaseEvent(ev);
    RCKeyEvent ke{};
    ke.action = 1;
    ke.key_code = static_cast<uint32_t>(ev->nativeVirtualKey());
    if (ev->modifiers() & Qt::ControlModifier) ke.modifiers |= 0x01;
    if (ev->modifiers() & Qt::AltModifier)     ke.modifiers |= 0x02;
    if (ev->modifiers() & Qt::ShiftModifier)   ke.modifiers |= 0x04;
    if (ev->modifiers() & Qt::MetaModifier)    ke.modifiers |= 0x08;
    rc_session_send(session_id_.toUtf8().constData(), 1,
                    reinterpret_cast<const uint8_t*>(&ke), sizeof(ke));
}
