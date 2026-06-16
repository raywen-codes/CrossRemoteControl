#pragma once
#include <QOpenGLWidget>
#include <QString>
#include <QTimer>
#include <QMutex>
#include <QWaitCondition>
#include <memory>
#include <thread>
#include <queue>
#include <vector>
#include <atomic>
#include <cstdint>
#include "../common/codec_capability.h"

class FFmpegDecoder;
struct SwsContext;

class RemoteViewWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit RemoteViewWidget(const QString& sessionId, QWidget* parent = nullptr);
    ~RemoteViewWidget();

    void onVideoData(const uint8_t* data, size_t len);
    void setSessionReady(bool ready) { session_ready_ = ready; }
    QString sessionId() const { return session_id_; }

    /// 解码器初始化 — 由 MainWindow 在编解码协商完成后调用
    void initDecoder(CodecFormat format);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;
    bool event(QEvent* ev) override;
    void closeEvent(QCloseEvent* event) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void wheelEvent(QWheelEvent* ev) override;
    void keyPressEvent(QKeyEvent* ev) override;
    void keyReleaseEvent(QKeyEvent* ev) override;

signals:
    /// 窗口关闭时发射，MainWindow 据此调用 leaveRoom + rc_disconnect
    void closed(const QString& sessionId);

private:
    void startDecodeThread();    // 启动解码后台线程
    void stopDecodeThread();     // 停止解码后台线程
    void decodeLoop();           // 解码线程主循环

    // 将 widget 坐标映射为视频帧归一化坐标 [0,1]
    void widgetToNormalized(int wx, int wy, float& nx, float& ny) const;

    QString session_id_;

    // 解码器
    std::unique_ptr<FFmpegDecoder> decoder_;

    // 解码线程 (std::thread, 无 Qt 依赖)
    std::unique_ptr<std::thread> decode_thread_;
    std::atomic<bool> decode_running_{false};

    // 数据包队列 (主线程 push → 解码线程 pop)
    QMutex packet_mutex_;
    QWaitCondition packet_cond_;
    std::queue<std::vector<uint8_t>> packet_queue_;

    // 刷新定时器 (主线程, 30fps)
    QTimer* refresh_timer_ = nullptr;

    // 视频超时检测 (主线程)
    QTimer* video_timeout_timer_ = nullptr;  // 首次等待视频时启动
    bool first_frame_received_ = false;       // 已收到首帧
    static constexpr int kVideoTimeoutMs = 8000; // 8秒无视频→警告

    // 输入事件保护: RTC session 就绪后才允许发送控制数据
    std::atomic<bool> session_ready_{false};

    // YUV→RGB 渲染 (paintGL, 通过 QPainter + sws_scale)
    SwsContext* sws_ctx_ = nullptr;
    uint8_t* rgb_buf_ = nullptr;
    int last_fw_ = 0, last_fh_ = 0;
    int first_frame_drawn_ = 0;  // 0=not yet, 1=rendered

    // 视频帧在 widget 中的绘制区域（用于坐标映射，考虑黑边）
    QRect video_rect_;

    // 缓存最后一帧，避免无解码帧时闪烁黑屏
    QImage last_frame_image_;
    int last_frame_fw_ = 0, last_frame_fh_ = 0;
    bool has_last_frame_ = false;
};
