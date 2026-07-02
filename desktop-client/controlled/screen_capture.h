#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>

using Microsoft::WRL::ComPtr;

struct CapturedFrame {
    ComPtr<ID3D11Texture2D> texture;
    int width = 0;
    int height = 0;
    int64_t timestamp_us = 0;
    bool is_dirty = true;
};

class ScreenCapture {
public:
    ScreenCapture();
    ~ScreenCapture();

    bool start(int monitor_index = 0, int target_fps = 30);
    void stop();
    bool captureFrame(CapturedFrame& out_frame);
    int monitorCount() const;
    std::pair<int, int> getSize() const { return {width_, height_}; }

    using FrameCallback = std::function<void(const CapturedFrame&)>;
    void setOnFrame(FrameCallback cb) { on_frame_ = std::move(cb); }

private:
    void captureLoop();
    bool initDXGI(int monitor_index);

    ComPtr<ID3D11Device> d3d_device_;
    ComPtr<ID3D11DeviceContext> d3d_context_;
    ComPtr<IDXGIOutputDuplication> dup_;
    ComPtr<ID3D11Texture2D> encoder_texture_;   // DEFAULT + BIND_SHADER_RESOURCE, for D3D11 HW encoders

    int width_ = 0, height_ = 0;
    int target_fps_ = 30;
    std::atomic<bool> running_{false};
    std::unique_ptr<std::thread> capture_thread_;
    FrameCallback on_frame_;

    std::mutex frame_mutex_;
    CapturedFrame latest_frame_;
};
