#include "video_encoder.h"

// Windows/D3D 头文件必须在 FFmpeg 之前包含，
// 否则 FFmpeg 的 extern "C" 包裹会导致 D3D11 的 C++ 运算符重载编译失败
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}
#include <spdlog/spdlog.h>
#include <cstring>
#include <vector>

VideoEncoder::VideoEncoder() {}

VideoEncoder::~VideoEncoder() {
    if (ctx_) {
        avcodec_free_context(&ctx_);
    }
    if (pkt_) av_packet_free(&pkt_);
    if (hw_frame_ctx_) av_buffer_unref(&hw_frame_ctx_);
    if (hw_device_ctx_) av_buffer_unref(&hw_device_ctx_);
    if (cpu_frame_) av_frame_free(&cpu_frame_);
    if (sws_ctx_) sws_freeContext(sws_ctx_);
    // staging_tex_ / cs_* / cached_* 均为 ComPtr，自动释放
}

bool VideoEncoder::init(int width, int height, int fps, int bitrate_kbps, CodecFormat format,
                        ID3D11Device* shared_device) {
    width_ = width;
    height_ = height;
    fps_ = fps;
    bitrate_ = bitrate_kbps * 1000;
    frame_count_ = 0;   // reset — forces I-frame on first encodeFrame after re-init

    switch (format) {
        case CodecFormat::H265_HW:
            SPDLOG_INFO("[VideoEncoder] Negotiated: HEVC HW");
            if (openCodec(AV_CODEC_ID_HEVC, shared_device)) {
                SPDLOG_INFO("[VideoEncoder] HEVC 硬件编码就绪");
                return true;
            }
            SPDLOG_ERROR("[VideoEncoder] HEVC HW init failed (negotiated format)");
            return false;

        case CodecFormat::H264_HW:
            SPDLOG_INFO("[VideoEncoder] Negotiated: H.264 HW");
            if (openCodec(AV_CODEC_ID_H264, shared_device)) {
                SPDLOG_INFO("[VideoEncoder] H.264 硬件编码就绪");
                return true;
            }
            SPDLOG_ERROR("[VideoEncoder] H.264 HW init failed (negotiated format)");
            return false;
    }

    SPDLOG_ERROR("[VideoEncoder] All negotiation paths failed");
    return false;
}

bool VideoEncoder::openCodec(int codec_id, ID3D11Device* shared_device) {
    // 编码器优先级: NVENC → AMF → MF
    // NVENC/AMF: D3D11 零拷贝路径 (AV_PIX_FMT_D3D11 + hw_frames_ctx → 直接消费 BGRA 纹理)
    // MF: CPU 中转路径 (GPU downscale → staging readback → BGRA→BGRA → 软件编码)
    std::vector<const char*> candidates;
    if (codec_id == AV_CODEC_ID_H264) {
        candidates = {"h264_nvenc", "h264_amf", "h264_qsv"};
    } else {
        candidates = {"hevc_nvenc", "hevc_amf", "hevc_qsv"};
    }

    for (const auto* name : candidates) {
        const AVCodec* codec = avcodec_find_encoder_by_name(name);
        if (!codec) continue;

        SPDLOG_INFO("[VideoEncoder] 尝试硬件编码器: {}", name);

        // 清理上次失败的残留
        if (hw_device_ctx_) { av_buffer_unref(&hw_device_ctx_); hw_device_ctx_ = nullptr; }
        if (hw_frame_ctx_) { av_buffer_unref(&hw_frame_ctx_); hw_frame_ctx_ = nullptr; }
        if (ctx_) { avcodec_free_context(&ctx_); ctx_ = nullptr; }
        use_cpu_path_ = false;

        ctx_ = avcodec_alloc_context3(codec);
        if (!ctx_) continue;

        initCodecContext();

        // 判断是否为 QSV 编码器 (CPU 中转路径)
        bool is_qsv = (strstr(name, "_qsv") != nullptr);

        if (is_qsv) {
            // ── QSV 路径: 软件像素格式, 无需 D3D11 硬件上下文 ──
            ctx_->pix_fmt = AV_PIX_FMT_BGRA;

            if (codec->id == AV_CODEC_ID_H264) {
                av_opt_set(ctx_->priv_data, "preset", "p1", 0);
                av_opt_set(ctx_->priv_data, "tune", "ll", 0);
            }

            int ret = avcodec_open2(ctx_, codec, nullptr);
            if (ret < 0) {
                char errbuf[128] = {};
                av_strerror(ret, errbuf, sizeof(errbuf));
                SPDLOG_WARN("[VideoEncoder] {} avcodec_open2 失败: {} (err={}), 尝试下一个...",
                            name, errbuf, ret);
                avcodec_free_context(&ctx_);
                continue;
            }

            pkt_ = av_packet_alloc();
            if (!pkt_) {
                SPDLOG_ERROR("[VideoEncoder] packet 分配失败");
                avcodec_free_context(&ctx_);
                return false;
            }

            use_cpu_path_ = true;
            SPDLOG_INFO("[VideoEncoder] 编码器就绪: {} {}x{} @{}fps {}kbps (CPU readback ↔ BGRA)",
                        codec->name, width_, height_, fps_, bitrate_ / 1000);
            return true;
        }

        // ── NVENC / AMF: D3D11 零拷贝路径 ──
        ctx_->pix_fmt = AV_PIX_FMT_D3D11;

        if (!shared_device) {
            SPDLOG_WARN("[VideoEncoder] {} 需要 shared D3D11 device, 跳过", name);
            avcodec_free_context(&ctx_);
            continue;
        }

        // 创建 D3D11VA hardware device context, 复用 capture 的 D3D11 设备
        // 使用 av_hwdevice_ctx_alloc + av_hwdevice_ctx_init 而非 av_hwdevice_ctx_create,
        // 在 init 之前注入 shared_device, 确保 FFmpeg 内部所有派生资源
        // (device_context, video_device, video_context 等) 都基于 shared_device 创建,
        // 避免 device 与其他资源指向不同 D3D11 设备导致的不匹配。
        hw_device_ctx_ = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
        if (!hw_device_ctx_) {
            SPDLOG_WARN("[VideoEncoder] {} av_hwdevice_ctx_alloc 失败", name);
            avcodec_free_context(&ctx_);
            continue;
        }
        {
            auto* d3d11_dev = (AVD3D11VADeviceContext*)((AVHWDeviceContext*)hw_device_ctx_->data)->hwctx;
            d3d11_dev->device = shared_device;
            shared_device->GetImmediateContext(&(d3d11_dev->device_context));
            shared_device->AddRef();  // FFmpeg 销毁时会 Release, 需增加引用计数
        }
        int ret = av_hwdevice_ctx_init(hw_device_ctx_);
        if (ret < 0) {
            SPDLOG_WARN("[VideoEncoder] {} av_hwdevice_ctx_init 失败: err={}, 尝试下一个...",
                        name, ret);
            av_buffer_unref(&hw_device_ctx_);
            hw_device_ctx_ = nullptr;
            avcodec_free_context(&ctx_);
            continue;
        }

        ctx_->hw_device_ctx = av_buffer_ref(hw_device_ctx_);

        // 创建 hw_frames_ctx — BGRA D3D11 纹理池 (NVENC 要求)
        AVBufferRef* hw_frames_ref = av_hwframe_ctx_alloc(hw_device_ctx_);
        if (!hw_frames_ref) {
            SPDLOG_ERROR("[VideoEncoder] {} av_hwframe_ctx_alloc 失败", name);
            avcodec_free_context(&ctx_);
            continue;
        }
        {
            auto* fctx = (AVHWFramesContext*)hw_frames_ref->data;
            auto* d3d11_fctx = (AVD3D11VAFramesContext*)fctx->hwctx;

            fctx->format    = AV_PIX_FMT_D3D11;
            fctx->sw_format = AV_PIX_FMT_BGRA;
            fctx->width     = width_;
            fctx->height    = height_;
            fctx->initial_pool_size = 0;

            ret = av_hwframe_ctx_init(hw_frames_ref);
        }
        if (ret < 0) {
            SPDLOG_WARN("[VideoEncoder] {} av_hwframe_ctx_init 失败: err={}, 尝试下一个...",
                        name, ret);
            av_buffer_unref(&hw_frames_ref);
            avcodec_free_context(&ctx_);
            continue;
        }
        hw_frame_ctx_ = hw_frames_ref;
        ctx_->hw_frames_ctx = av_buffer_ref(hw_frame_ctx_);

        if (codec->id == AV_CODEC_ID_H264) {
            av_opt_set(ctx_->priv_data, "preset", "p1", 0);
            av_opt_set(ctx_->priv_data, "tune", "ll", 0);
        }

        ret = avcodec_open2(ctx_, codec, nullptr);
        if (ret < 0) {
            char errbuf[128] = {};
            av_strerror(ret, errbuf, sizeof(errbuf));
            SPDLOG_WARN("[VideoEncoder] {} avcodec_open2 失败: {} (err={}), 尝试下一个...",
                        name, errbuf, ret);
            avcodec_free_context(&ctx_);
            continue;
        }

        // 成功 — 分配 packet (input_frame_ 不再预分配, 改为每帧 av_hwframe_get_buffer)
        pkt_ = av_packet_alloc();
        if (!pkt_) {
            SPDLOG_ERROR("[VideoEncoder] packet 分配失败");
            avcodec_free_context(&ctx_);
            return false;
        }

        SPDLOG_INFO("[VideoEncoder] 硬件编码器就绪: {} {}x{} @{}fps {}kbps (D3D11 zero-copy)",
                    codec->name, width_, height_, fps_, bitrate_ / 1000);
        return true;
    }

    return false; // 所有编码器均不可用
}

void VideoEncoder::initCodecContext() {
    ctx_->width  = width_;
    ctx_->height = height_;
    ctx_->time_base = {1, fps_};
    ctx_->framerate = {fps_, 1};
    ctx_->bit_rate  = bitrate_;
    ctx_->gop_size  = fps_ * 2;
    ctx_->max_b_frames = 0;
}

bool VideoEncoder::initComputeShader(ID3D11Texture2D* sourceTexture) {
    D3D11_TEXTURE2D_DESC srcDesc = {};
    sourceTexture->GetDesc(&srcDesc);

    // ── SRV for source BGRA texture ──
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = srcDesc.Format;  // DXGI_FORMAT_B8G8R8A8_UNORM
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0;
    srvDesc.Texture2D.MipLevels = 1;
    HRESULT hr = cached_device_->CreateShaderResourceView(sourceTexture, &srvDesc, &cs_srv_);
    if (FAILED(hr)) {
        SPDLOG_ERROR("[VideoEncoder] CS SRV creation failed: 0x{:x}", (unsigned)hr);
        return false;
    }

    // ── Bilinear sampler ──
    D3D11_SAMPLER_DESC sampDesc = {};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    hr = cached_device_->CreateSamplerState(&sampDesc, &cs_sampler_);
    if (FAILED(hr)) {
        SPDLOG_ERROR("[VideoEncoder] CS sampler creation failed: 0x{:x}", (unsigned)hr);
        return false;
    }

    // ── Intermediate BGRA UAV texture (encode resolution) ──
    D3D11_TEXTURE2D_DESC bgraDesc = {};
    bgraDesc.Width  = static_cast<UINT>(width_);
    bgraDesc.Height = static_cast<UINT>(height_);
    bgraDesc.MipLevels = 1;
    bgraDesc.ArraySize = 1;
    bgraDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    bgraDesc.SampleDesc.Count = 1;
    bgraDesc.Usage = D3D11_USAGE_DEFAULT;
    bgraDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    hr = cached_device_->CreateTexture2D(&bgraDesc, nullptr, &cs_bgra_tex_);
    if (FAILED(hr)) {
        SPDLOG_ERROR("[VideoEncoder] CS BGRA texture creation failed: 0x{:x}", (unsigned)hr);
        return false;
    }
    hr = cached_device_->CreateUnorderedAccessView(cs_bgra_tex_.Get(), nullptr, &cs_bgra_uav_);
    if (FAILED(hr)) {
        SPDLOG_ERROR("[VideoEncoder] CS BGRA UAV creation failed: 0x{:x}", (unsigned)hr);
        return false;
    }

    // ── Compile compute shader (cs_5_0) ──
    const char* csSrc = R"(
        Texture2D<float4>    srcTex   : register(t0);
        SamplerState         srcSamp  : register(s0);
        RWTexture2D<float4>  dstBGRA  : register(u0);

        [numthreads(8, 8, 1)]
        void main(uint3 dtid : SV_DispatchThreadID)
        {
            uint2 dims;
            dstBGRA.GetDimensions(dims.x, dims.y);

            if (dtid.x >= dims.x || dtid.y >= dims.y)
                return;

            float2 uv = (float2(dtid.xy) + 0.5) / float2(dims);
            dstBGRA[dtid.xy] = srcTex.SampleLevel(srcSamp, uv, 0);
        }
    )";

    ComPtr<ID3DBlob> blob, errBlob;
    hr = D3DCompile(csSrc, strlen(csSrc), "cs_bgra", nullptr, nullptr,
                     "main", "cs_5_0", 0, 0, &blob, &errBlob);
    if (FAILED(hr)) {
        SPDLOG_ERROR("[VideoEncoder] CS compile failed: {}",
                     errBlob ? (const char*)errBlob->GetBufferPointer() : "unknown");
        return false;
    }
    hr = cached_device_->CreateComputeShader(blob->GetBufferPointer(),
                                              blob->GetBufferSize(), nullptr, &cs_bgra_);
    if (FAILED(hr)) {
        SPDLOG_ERROR("[VideoEncoder] Create CS failed: 0x{:x}", (unsigned)hr);
        return false;
    }

    cs_ready_ = true;
    SPDLOG_INFO("[VideoEncoder] Compute shader ready: {}x{} -> {}x{} BGRA (BGRA source={}x{})",
                srcDesc.Width, srcDesc.Height, width_, height_,
                src_width_, src_height_);
    return true;
}

bool VideoEncoder::encodeFrame(const void* gpu_texture_handle, int64_t timestamp_us) {
    if (!ctx_ || !gpu_texture_handle) {
        SPDLOG_ERROR("[VideoEncoder] encodeFrame: ctx={} tex={}",
                     (void*)ctx_, gpu_texture_handle);
        return false;
    }

    std::lock_guard<std::mutex> lock(enc_mutex_);

    ID3D11Texture2D* texture = (ID3D11Texture2D*)gpu_texture_handle;

    // Query source resolution on first call
    if (src_width_ == 0) {
        D3D11_TEXTURE2D_DESC srcDesc = {};
        texture->GetDesc(&srcDesc);
        src_width_  = static_cast<int>(srcDesc.Width);
        src_height_ = static_cast<int>(srcDesc.Height);
        SPDLOG_INFO("[VideoEncoder] Source texture: {}x{} (encode={}x{})",
                    src_width_, src_height_, width_, height_);
    }

    if (hw_frame_ctx_ || use_cpu_path_) {
        // ── Common: cache D3D11 device/context + compute shader downscale ──
        // CS writes source BGRA → intermediate cs_bgra_tex_ (encode W×H, BGRA UAV)
        // Both NVENC/AMF (zero-copy) and MF (CPU readback) reuse this GPU downscale.

        if (!cached_device_) {
            texture->GetDevice(&cached_device_);
            cached_device_->GetImmediateContext(&cached_context_);
        }

        // Lazy initialization of compute shader pipeline
        if (!cs_ready_) {
            if (!initComputeShader(texture)) {
                SPDLOG_ERROR("[VideoEncoder] Compute shader init failed, stopping encode");
                return false;
            }
        }

        // Re-create SRV if source texture has changed (e.g., after display mode switch)
        if (cs_srv_) {
            ComPtr<ID3D11Resource> srvResource;
            cs_srv_->GetResource(&srvResource);
            if (srvResource.Get() != static_cast<ID3D11Resource*>(texture)) {
                SPDLOG_INFO("[VideoEncoder] Source texture changed, recreating CS SRV");
                cs_srv_.Reset();
                D3D11_TEXTURE2D_DESC srcDesc = {};
                texture->GetDesc(&srcDesc);
                D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = srcDesc.Format;
                srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Texture2D.MostDetailedMip = 0;
                srvDesc.Texture2D.MipLevels = 1;
                HRESULT hr = cached_device_->CreateShaderResourceView(texture, &srvDesc, &cs_srv_);
                if (FAILED(hr)) {
                    SPDLOG_ERROR("[VideoEncoder] CS SRV re-creation failed: 0x{:x}", (unsigned)hr);
                    return false;
                }
            }
        }

        // ── Dispatch compute shader → intermediate BGRA UAV texture ──
        cached_context_->CSSetShader(cs_bgra_.Get(), nullptr, 0);

        ID3D11ShaderResourceView* srvs[1] = { cs_srv_.Get() };
        cached_context_->CSSetShaderResources(0, 1, srvs);

        ID3D11SamplerState* samps[1] = { cs_sampler_.Get() };
        cached_context_->CSSetSamplers(0, 1, samps);

        ID3D11UnorderedAccessView* uavs[1] = { cs_bgra_uav_.Get() };
        cached_context_->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

        // Dispatch: ceil(width/8) x ceil(height/8) thread groups
        UINT tgX = (static_cast<UINT>(width_)  + 7) / 8;
        UINT tgY = (static_cast<UINT>(height_) + 7) / 8;
        cached_context_->Dispatch(tgX, tgY, 1);

        // Unbind UAVs (required before CopySubresourceRegion)
        ID3D11UnorderedAccessView* nullUAVs[1] = { nullptr };
        cached_context_->CSSetUnorderedAccessViews(0, 1, nullUAVs, nullptr);

        ID3D11ShaderResourceView* nullSRVs[1] = { nullptr };
        cached_context_->CSSetShaderResources(0, 1, nullSRVs);

        // Flush GPU commands: ensures CS dispatch completes before CopySubresourceRegion
        // reads cs_bgra_tex_ — avoids GPU-side race on AMD/Intel where UAV write may
        // not have finished before the texture is used as COPY_SOURCE.
        cached_context_->Flush();

        const D3D11_BOX bgraBox = {0, 0, 0, static_cast<UINT>(width_), static_cast<UINT>(height_), 1};

        if (hw_frame_ctx_) {
            // ── NVENC / AMF: D3D11 零拷贝路径 ──
            // CS output → pool texture (shared D3D11 device) → encoder 直接消费

            AVFrame* hw_frame = av_frame_alloc();
            if (!hw_frame) {
                SPDLOG_ERROR("[VideoEncoder] av_frame_alloc failed");
                return false;
            }
            int ret = av_hwframe_get_buffer(ctx_->hw_frames_ctx, hw_frame, 0);
            if (ret < 0) {
                char errbuf[128] = {};
                av_strerror(ret, errbuf, sizeof(errbuf));
                SPDLOG_ERROR("[VideoEncoder] av_hwframe_get_buffer failed: {} (err={})", errbuf, ret);
                av_frame_free(&hw_frame);
                return false;
            }

            ID3D11Texture2D* bgraTex = (ID3D11Texture2D*)hw_frame->data[0];

            // Log pool texture format on first frame to detect mismatches
            if (frame_count_ == 0) {
                D3D11_TEXTURE2D_DESC poolDesc = {};
                bgraTex->GetDesc(&poolDesc);
                SPDLOG_INFO("[VideoEncoder] Pool texture: {}x{}, format={}, bindFlags=0x{:x}, miscFlags=0x{:x}",
                            poolDesc.Width, poolDesc.Height, (int)poolDesc.Format,
                            (unsigned)poolDesc.BindFlags, (unsigned)poolDesc.MiscFlags);
            }

            // CopySubresourceRegion: intermediate UAV → BGRA pool texture (single plane)
            cached_context_->CopySubresourceRegion(
                bgraTex, 0, 0, 0, 0, cs_bgra_tex_.Get(), 0, &bgraBox);

            // ---- Set up frame metadata ----
            hw_frame->pts = frame_count_;

            // Force IDR on first frame and on explicit requestKeyFrame() calls
            if (frame_count_ == 0 || force_keyframe_.exchange(false)) {
                hw_frame->pict_type = AV_PICTURE_TYPE_I;
                SPDLOG_INFO("[VideoEncoder] Forcing keyframe at frame #{}", frame_count_);
            }

            ret = avcodec_send_frame(ctx_, hw_frame);
            av_frame_free(&hw_frame);
            if (ret < 0) {
                char errbuf[128] = {};
                av_strerror(ret, errbuf, sizeof(errbuf));
                SPDLOG_ERROR("[VideoEncoder] avcodec_send_frame (D3D11 HW) failed: {} (err={}) (frame #{})",
                            errbuf, ret, frame_count_);
                return false;
            }

        } else if (use_cpu_path_) {
            // ── MF: CPU 中转路径 ──
            // CS output → staging texture → CPU Map → BGRA→BGRA (sws_scale) → 软件编码

            // Lazy-init staging texture (encode resolution, staging usage)
            if (!staging_tex_) {
                D3D11_TEXTURE2D_DESC stagingDesc = {};
                stagingDesc.Width       = static_cast<UINT>(width_);
                stagingDesc.Height      = static_cast<UINT>(height_);
                stagingDesc.MipLevels   = 1;
                stagingDesc.ArraySize   = 1;
                stagingDesc.Format      = DXGI_FORMAT_B8G8R8A8_UNORM;
                stagingDesc.SampleDesc.Count = 1;
                stagingDesc.Usage       = D3D11_USAGE_STAGING;
                stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                HRESULT hr = cached_device_->CreateTexture2D(&stagingDesc, nullptr, &staging_tex_);
                if (FAILED(hr)) {
                    SPDLOG_ERROR("[VideoEncoder] Staging texture creation failed: 0x{:x}", (unsigned)hr);
                    return false;
                }
            }

            // Copy intermediate UAV → staging texture → CPU readback
            cached_context_->CopySubresourceRegion(
                staging_tex_.Get(), 0, 0, 0, 0, cs_bgra_tex_.Get(), 0, &bgraBox);

            D3D11_MAPPED_SUBRESOURCE mapped = {};
            HRESULT hr = cached_context_->Map(staging_tex_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
            if (FAILED(hr)) {
                SPDLOG_ERROR("[VideoEncoder] Staging Map failed: 0x{:x}", (unsigned)hr);
                return false;
            }

            // Lazy-init SwsContext and CPU frame for BGRA→BGRA conversion
            if (!sws_ctx_) {
                sws_ctx_ = sws_getContext(width_, height_, AV_PIX_FMT_BGRA,
                                          width_, height_, AV_PIX_FMT_BGRA,
                                          SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (!sws_ctx_) {
                    SPDLOG_ERROR("[VideoEncoder] sws_getContext (BGRA→BGRA) failed");
                    cached_context_->Unmap(staging_tex_.Get(), 0);
                    return false;
                }
            }
            if (!cpu_frame_) {
                cpu_frame_ = av_frame_alloc();
                if (!cpu_frame_) {
                    SPDLOG_ERROR("[VideoEncoder] av_frame_alloc (cpu) failed");
                    cached_context_->Unmap(staging_tex_.Get(), 0);
                    return false;
                }
                cpu_frame_->format = AV_PIX_FMT_BGRA;
                cpu_frame_->width  = width_;
                cpu_frame_->height = height_;
                int ret = av_frame_get_buffer(cpu_frame_, 0);
                if (ret < 0) {
                    SPDLOG_ERROR("[VideoEncoder] av_frame_get_buffer (cpu) failed: err={}", ret);
                    cached_context_->Unmap(staging_tex_.Get(), 0);
                    return false;
                }
            }

            // sws_scale: mapped BGRA → cpu_frame_ BGRA
            {
                const uint8_t* srcData[1] = { static_cast<const uint8_t*>(mapped.pData) };
                int srcLinesize[1] = { static_cast<int>(mapped.RowPitch) };
                sws_scale(sws_ctx_, srcData, srcLinesize, 0, height_,
                          cpu_frame_->data, cpu_frame_->linesize);
            }

            cached_context_->Unmap(staging_tex_.Get(), 0);

            // ---- Set up frame metadata ----
            cpu_frame_->pts = frame_count_;

            if (frame_count_ == 0 || force_keyframe_.exchange(false)) {
                cpu_frame_->pict_type = AV_PICTURE_TYPE_I;
                SPDLOG_INFO("[VideoEncoder] Forcing keyframe at frame #{}", frame_count_);
            }

            int ret = avcodec_send_frame(ctx_, cpu_frame_);
            if (ret < 0) {
                char errbuf[128] = {};
                av_strerror(ret, errbuf, sizeof(errbuf));
                SPDLOG_ERROR("[VideoEncoder] avcodec_send_frame failed: {} (err={}) (frame #{})",
                            errbuf, ret, frame_count_);
                return false;
            }

            av_frame_unref(cpu_frame_);
        }

        ++frame_count_;
    } else {
        SPDLOG_ERROR("[VideoEncoder] encodeFrame: 编码路径未初始化");
        return false;
    }

    // ---- 排空编码数据包 (所有路径共用) ----
    int ret = 0;
    while (ret >= 0) {
        ret = avcodec_receive_packet(ctx_, pkt_);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            char errbuf[128] = {};
            av_strerror(ret, errbuf, sizeof(errbuf));
            SPDLOG_ERROR("[VideoEncoder] avcodec_receive_packet 失败: {} (err={})", errbuf, ret);
            return false;
        }

        if (on_encoded_) {
            on_encoded_(pkt_->data, pkt_->size,
                        (pkt_->flags & AV_PKT_FLAG_KEY) != 0,
                        pkt_->pts);
        }

        av_packet_unref(pkt_);
    }

    return true;
}

void VideoEncoder::requestKeyFrame() {
    force_keyframe_ = true;
}

void VideoEncoder::setBitrate(int bitrate_kbps) {
    bitrate_ = bitrate_kbps * 1000;
    if (ctx_) {
        std::lock_guard<std::mutex> lock(enc_mutex_);
        ctx_->bit_rate = bitrate_;
    }
}

void VideoEncoder::setFps(int fps) {
    fps_ = fps;
}
