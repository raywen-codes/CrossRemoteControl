#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <atomic>
#include <mutex>
#include <wrl/client.h>
#include "../common/codec_capability.h"

struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct AVBufferRef;
struct SwsContext;
struct ID3D11Texture2D;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ComputeShader;
struct ID3D11UnorderedAccessView;
struct ID3D11SamplerState;
struct ID3D11ShaderResourceView;

using Microsoft::WRL::ComPtr;

class VideoEncoder {
public:
    VideoEncoder();
    ~VideoEncoder();

    // shared_device: 可选的 D3D11 设备指针。传入时 FFmpeg 复用它而非新建设备，
    // 从而避免 D3D11 纹理跨设备访问失败。
    bool init(int width, int height, int fps, int bitrate_kbps, CodecFormat format,
              ID3D11Device* shared_device = nullptr);
    bool encodeFrame(const void* gpu_texture_handle, int64_t timestamp_us);
    void requestKeyFrame();
    void setBitrate(int bitrate_kbps);
    void setFps(int fps);

    using EncodedCallback = std::function<void(const uint8_t* data, size_t len, bool is_keyframe, int64_t pts)>;
    void setOnEncoded(EncodedCallback cb) { on_encoded_ = std::move(cb); }

private:
    bool openCodec(int codec_id, ID3D11Device* shared_device = nullptr);
    void initCodecContext();
    bool initComputeShader(ID3D11Texture2D* sourceTexture);

    AVCodecContext* ctx_ = nullptr;
    AVPacket* pkt_ = nullptr;
    AVBufferRef* hw_device_ctx_ = nullptr;
    AVBufferRef* hw_frame_ctx_ = nullptr;

    // MF CPU fallback 路径 (D3D11 零拷贝不可用时)
    bool use_cpu_path_ = false;
    AVFrame* cpu_frame_ = nullptr;
    SwsContext* sws_ctx_ = nullptr;
    ComPtr<ID3D11Texture2D> staging_tex_;

    // Keyframe control
    std::atomic<bool> force_keyframe_{false};
    int64_t frame_count_ = 0;

    // D3D11 device/context cache — retrieved once, reused per frame
    ComPtr<ID3D11Device> cached_device_;
    ComPtr<ID3D11DeviceContext> cached_context_;

    // Compute Shader BGRA→BGRA bilinear downscale (single GPU pass)
    // CS writes to intermediate B8G8R8A8 UAV texture → CopySubresourceRegion → BGRA pool texture
    ComPtr<ID3D11ComputeShader>       cs_bgra_;
    ComPtr<ID3D11ShaderResourceView>  cs_srv_;
    ComPtr<ID3D11SamplerState>        cs_sampler_;
    ComPtr<ID3D11Texture2D>           cs_bgra_tex_;       // B8G8R8A8_UNORM, encode W×H
    ComPtr<ID3D11UnorderedAccessView> cs_bgra_uav_;
    bool cs_ready_ = false;

    int width_ = 0, height_ = 0;       // encode resolution (may be downscaled)
    int src_width_ = 0, src_height_ = 0; // capture/source resolution
    int fps_ = 30;
    int bitrate_ = 5000000;
    EncodedCallback on_encoded_;
    std::mutex enc_mutex_;
};
