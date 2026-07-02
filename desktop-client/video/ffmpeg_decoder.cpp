#include "ffmpeg_decoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
}

#ifdef _WIN32
#include <libavutil/hwcontext_d3d11va.h>
#endif

FFmpegDecoder::FFmpegDecoder(CodecFormat format)
    : format_(format) {}

FFmpegDecoder::~FFmpegDecoder() {
    if (ctx_) {
        avcodec_free_context(&ctx_);
    }
    if (hw_frame_) av_frame_free(&hw_frame_);
    if (sw_frame_) av_frame_free(&sw_frame_);
    if (hw_device_ctx_) av_buffer_unref(&hw_device_ctx_);
}

bool FFmpegDecoder::init() {
    if (!configureForFormat()) return false;

    hw_frame_ = av_frame_alloc();
    sw_frame_ = av_frame_alloc();
    ready_ = true;
    return true;
}

bool FFmpegDecoder::configureForFormat() {
    AVCodecID codec_id;
    bool use_hw = false;

    switch (format_) {
        case CodecFormat::H265_HW:
            codec_id = AV_CODEC_ID_HEVC; use_hw = true; break;
        case CodecFormat::H264_HW:
            codec_id = AV_CODEC_ID_H264; use_hw = true; break;
    }

    const AVCodec* codec = avcodec_find_decoder(codec_id);
    if (!codec) return false;

    ctx_ = avcodec_alloc_context3(codec);
    if (!ctx_) return false;

    // if (use_hw) {
    //     initHardwareDevice();
    // }

    if (avcodec_open2(ctx_, codec, nullptr) < 0) {
        return false;
    }
    return true;
}

bool FFmpegDecoder::tryGetFrame(AVFrame*& out) {
    return frame_queue_.tryPop(out);
}

bool FFmpegDecoder::initHardwareDevice() {
    AVHWDeviceType type = AV_HWDEVICE_TYPE_NONE;
#ifdef _WIN32
    type = AV_HWDEVICE_TYPE_D3D11VA;
#elif __linux__
    type = AV_HWDEVICE_TYPE_VAAPI;
#endif

    if (type == AV_HWDEVICE_TYPE_NONE) return false;

    int ret = av_hwdevice_ctx_create(&hw_device_ctx_, type, nullptr, nullptr, 0);
    if (ret < 0) {
        return false;
    }

    ctx_->hw_device_ctx = av_buffer_ref(hw_device_ctx_);
    return true;
}

bool FFmpegDecoder::decode(const uint8_t* data, size_t len) {
    AVPacket* pkt = av_packet_alloc();
    pkt->data = const_cast<uint8_t*>(data);
    pkt->size = static_cast<int>(len);

    int ret = avcodec_send_packet(ctx_, pkt);
    if (ret < 0) {
        av_packet_free(&pkt);
        return false;
    }

    while (ret >= 0) {
        AVFrame* frame = hw_frame_ ? hw_frame_ : sw_frame_;
        ret = avcodec_receive_frame(ctx_, frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) break;

        if (width_ == 0) {
            width_ = frame->width;
            height_ = frame->height;
        }

        AVFrame* out_frame = frame;
        if (hw_device_ctx_ && frame->hw_frames_ctx) {
            av_hwframe_transfer_data(sw_frame_, frame, 0);
            out_frame = sw_frame_;
        }

        frame_queue_.push(out_frame);

        if (on_frame_) {
            on_frame_(out_frame);
        }
    }

    av_packet_free(&pkt);
    return true;
}

AVFrame* FFmpegDecoder::getFrame() {
    return frame_queue_.pop();
}
