#pragma once
#include <memory>
#include <functional>
#include "../common/codec_capability.h"

struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct AVBufferRef;

// Frame queue — lock-free single-producer single-consumer
#include <queue>
#include <mutex>
#include <condition_variable>

extern "C" {
#include <libavutil/frame.h>
}

class FrameQueue {
public:
    explicit FrameQueue(size_t max_size = 3) : max_size_(max_size) {}

    void push(AVFrame* frame) {
        std::unique_lock<std::mutex> lock(mutex_);
        not_full_.wait(lock, [this] { return queue_.size() < max_size_; });
        queue_.push(av_frame_clone(frame));
        not_empty_.notify_one();
    }

    AVFrame* pop() {
        std::unique_lock<std::mutex> lock(mutex_);
        not_empty_.wait(lock, [this] { return !queue_.empty(); });
        AVFrame* frame = queue_.front();
        queue_.pop();
        not_full_.notify_one();
        return frame;
    }

    bool tryPop(AVFrame*& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.empty()) return false;
        out = queue_.front();
        queue_.pop();
        not_full_.notify_one();
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!queue_.empty()) {
            av_frame_free(&queue_.front());
            queue_.pop();
        }
    }

    size_t size() {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

private:
    std::queue<AVFrame*> queue_;
    size_t max_size_;
    std::mutex mutex_;
    std::condition_variable not_empty_, not_full_;
};

using FrameCallback = std::function<void(AVFrame* frame)>;

class FFmpegDecoder {
public:
    FFmpegDecoder(CodecFormat format);
    ~FFmpegDecoder();

    bool init();
    bool decode(const uint8_t* data, size_t len);
    AVFrame* getFrame();
    bool tryGetFrame(AVFrame*& out);

    void setFrameCallback(FrameCallback cb) { on_frame_ = std::move(cb); }

    bool isReady() const { return ready_; }

    int width() const { return width_; }
    int height() const { return height_; }

private:
    bool initHardwareDevice();
    bool configureForFormat();

    AVCodecContext* ctx_ = nullptr;
    AVBufferRef* hw_device_ctx_ = nullptr;
    AVFrame* hw_frame_ = nullptr;
    AVFrame* sw_frame_ = nullptr;
    CodecFormat format_;
    int width_ = 0, height_ = 0;
    bool ready_ = false;
    FrameQueue frame_queue_;
    FrameCallback on_frame_;
};
