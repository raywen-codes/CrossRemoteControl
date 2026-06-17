#include "codec_capability.h"

// Windows/D3D headers must precede FFmpeg to avoid C++ operator overload conflicts
#include <d3d11.h>
#include <dxgi1_2.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

#include <QJsonArray>
#include <QJsonObject>
#include <spdlog/spdlog.h>

// ─── Static cache ──────────────────────────────────────────────────────

std::vector<CapabilityEntry> CodecCapabilityDetector::cachedEncodingCaps_;
std::vector<CapabilityEntry> CodecCapabilityDetector::cachedDecodingCaps_;
bool CodecCapabilityDetector::cached_ = false;

// ─── Helpers ───────────────────────────────────────────────────────────

/// Verify a hardware encoder candidate actually supports D3D11 texture input:
///   (1) find encoder by name
///   (2) allocate context + set minimal params
///   (3) create D3D11VA device, attach to context, set AV_PIX_FMT_D3D11
///   (4) avcodec_open2 — success means D3D11 textures are accepted
static bool checkHwEncoderD3D11(AVCodecID codec_id) {
    std::vector<const char*> candidates;
    if (codec_id == AV_CODEC_ID_H264) {
        candidates = {"h264_nvenc", "h264_amf", "h264_qsv"};
    } else {
        candidates = {"hevc_nvenc", "hevc_amf", "hevc_qsv"};
    }

    for (auto* name : candidates) {
        const AVCodec* codec = avcodec_find_encoder_by_name(name);
        if (!codec) continue;

        AVCodecContext* ctx = avcodec_alloc_context3(codec);
        if (!ctx) continue;

        bool is_qsv = (strstr(name, "_qsv") != nullptr);
        // Minimal parameters — resolution is irrelevant for capability probing
        ctx->width     = 1920;
        ctx->height    = 1080;
        ctx->time_base = {1, 30};
        ctx->framerate = {30, 1};
        ctx->pix_fmt   = is_qsv ? AV_PIX_FMT_NV12 : AV_PIX_FMT_D3D11;

        AVBufferRef* hw_dev = nullptr;
        int ret = av_hwdevice_ctx_create(&hw_dev, AV_HWDEVICE_TYPE_D3D11VA,
                                         nullptr, nullptr, 0);
        if (ret < 0) {
            avcodec_free_context(&ctx);
            continue;
        }
        ctx->hw_device_ctx = av_buffer_ref(hw_dev);

        // When pix_fmt is a hardware format (AV_PIX_FMT_D3D11), FFmpeg
        // requires hw_frames_ctx describing the GPU frame pool dimensions.
        if (!is_qsv) {
            AVBufferRef* hw_frames_ref = av_hwframe_ctx_alloc(hw_dev);
            if (hw_frames_ref) {
                AVHWFramesContext* frm = (AVHWFramesContext*)hw_frames_ref->data;
                frm->format    = AV_PIX_FMT_D3D11;
                frm->sw_format = AV_PIX_FMT_NV12;
                frm->width     = ctx->width;
                frm->height    = ctx->height;
                if (av_hwframe_ctx_init(hw_frames_ref) >= 0) {
                    ctx->hw_frames_ctx = hw_frames_ref;  // ownership transferred
                } else {
                    av_buffer_unref(&hw_frames_ref);
                }
            }
        }

        ret = avcodec_open2(ctx, codec, nullptr);

        av_buffer_unref(&hw_dev);
        avcodec_free_context(&ctx);

        if (ret >= 0) {
            SPDLOG_INFO("[CodecCap] HW encoder {} supports D3D11", name);
            return true;
        }
    }
    return false;
}

/// Verify the software decoder for |codec_id| can be opened with D3D11VA
/// hardware acceleration (hw_device_ctx → automatic HW frame output):
///   (1) find decoder
///   (2) allocate context
///   (3) create D3D11VA device, attach to context
///   (4) avcodec_open2 — success means D3D11-accelerated decoding is available
static bool checkHwDecoderD3D11(AVCodecID codec_id) {
    const AVCodec* codec = avcodec_find_decoder(codec_id);
    if (!codec) return false;

    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) return false;

    AVBufferRef* hw_dev = nullptr;
    int ret = av_hwdevice_ctx_create(&hw_dev, AV_HWDEVICE_TYPE_D3D11VA,
                                     nullptr, nullptr, 0);
    if (ret < 0) {
        avcodec_free_context(&ctx);
        return false;
    }
    ctx->hw_device_ctx = av_buffer_ref(hw_dev);

    ret = avcodec_open2(ctx, codec, nullptr);

    av_buffer_unref(&hw_dev);
    avcodec_free_context(&ctx);

    return ret >= 0;
}

// ─── Public Interface ───────────────────────────────────────────────────

void CodecCapabilityDetector::detectAndCache() {
    if (cached_) {
        SPDLOG_DEBUG("[CodecCap] Cache already populated, skipping detection");
        return;
    }

    SPDLOG_INFO("[CodecCap] Running startup capability detection...");
    cachedEncodingCaps_ = detectEncodingCapabilitiesImpl();
    cachedDecodingCaps_ = detectDecodingCapabilitiesImpl();
    cached_ = true;
    SPDLOG_INFO("[CodecCap] Startup detection complete, results cached");
}

std::vector<CapabilityEntry> CodecCapabilityDetector::detectEncodingCapabilities() {
    if (!cached_) detectAndCache();
    return cachedEncodingCaps_;
}

std::vector<CapabilityEntry> CodecCapabilityDetector::detectDecodingCapabilities() {
    if (!cached_) detectAndCache();
    return cachedDecodingCaps_;
}

std::vector<CapabilityEntry> CodecCapabilityDetector::detectEncodingCapabilitiesImpl() {
    std::vector<CapabilityEntry> caps;

    // HEVC HW — actually opens encoder with D3D11 device
    caps.push_back({"hevc", true, checkHwEncoderD3D11(AV_CODEC_ID_HEVC)});
    // H.264 HW
    caps.push_back({"h264", true, checkHwEncoderD3D11(AV_CODEC_ID_H264)});

    SPDLOG_INFO("[CodecCap] Encoding: HEVC_HW={} H264_HW={}",
                caps[0].support, caps[1].support);
    return caps;
}

std::vector<CapabilityEntry> CodecCapabilityDetector::detectDecodingCapabilitiesImpl() {
    std::vector<CapabilityEntry> caps;

    // HEVC HW — actually opens decoder with D3D11VA device
    caps.push_back({"hevc", true, checkHwDecoderD3D11(AV_CODEC_ID_HEVC)});
    // H.264 HW
    caps.push_back({"h264", true, checkHwDecoderD3D11(AV_CODEC_ID_H264)});

    SPDLOG_INFO("[CodecCap] Decoding: HEVC_HW={} H264_HW={}",
                caps[0].support, caps[1].support);
    return caps;
}

CodecFormat CodecCapabilityDetector::negotiate(
    const std::vector<CapabilityEntry>& local,
    const std::vector<CapabilityEntry>& remote) {

    // Priority order (hardware only)
    static const CodecFormat priorities[] = {
        CodecFormat::H265_HW,
        CodecFormat::H264_HW,
    };

    for (auto fmt : priorities) {
        auto [fstr, hw] = formatToEntry(fmt);

        bool localOk = false, remoteOk = false;
        for (auto& e : local) {
            if (e.format == fstr && e.hw == hw) { localOk = e.support; break; }
        }
        for (auto& e : remote) {
            if (e.format == fstr && e.hw == hw) { remoteOk = e.support; break; }
        }

        if (localOk && remoteOk) {
            SPDLOG_INFO("[CodecCap] Negotiated: format={} hw={}", fstr, hw);
            return fmt;
        }
    }

    SPDLOG_WARN("[CodecCap] No common HW format found, fallback to H264_HW");
    return CodecFormat::H264_HW;
}

std::pair<std::string, bool> CodecCapabilityDetector::formatToEntry(CodecFormat f) {
    switch (f) {
        case CodecFormat::H265_HW: return {"hevc", true};
        case CodecFormat::H264_HW: return {"h264", true};
    }
    return {"h264", true};
}

QJsonArray CodecCapabilityDetector::toJson(const std::vector<CapabilityEntry>& caps) {
    QJsonArray arr;
    for (auto& e : caps) {
        QJsonObject obj;
        obj["format"]  = QString::fromStdString(e.format);
        obj["hw"]      = e.hw;
        obj["support"] = e.support;
        arr.append(obj);
    }
    return arr;
}

std::vector<CapabilityEntry> CodecCapabilityDetector::fromJson(const QJsonArray& arr) {
    std::vector<CapabilityEntry> caps;
    for (auto v : arr) {
        QJsonObject obj = v.toObject();
        CapabilityEntry e;
        e.format  = obj["format"].toString().toStdString();
        e.hw      = obj["hw"].toBool();
        e.support = obj["support"].toBool();
        caps.push_back(e);
    }
    return caps;
}
