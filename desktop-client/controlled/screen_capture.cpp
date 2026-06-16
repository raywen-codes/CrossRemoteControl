#include "screen_capture.h"
#include <chrono>

ScreenCapture::ScreenCapture() {}

ScreenCapture::~ScreenCapture() {
    stop();
}

bool ScreenCapture::initDXGI(int monitor_index) {
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), &factory);
    if (FAILED(hr)) return false;

    ComPtr<IDXGIAdapter1> adapter;
    hr = factory->EnumAdapters1(0, &adapter);
    if (FAILED(hr)) return false;

    ComPtr<IDXGIOutput> output;
    hr = adapter->EnumOutputs(monitor_index, &output);
    if (FAILED(hr)) return false;

    ComPtr<IDXGIOutput1> output1;
    hr = output.As(&output1);
    if (FAILED(hr)) return false;

    DXGI_OUTPUT_DESC desc;
    output->GetDesc(&desc);
    RECT desktop = desc.DesktopCoordinates;
    width_ = desktop.right - desktop.left;
    height_ = desktop.bottom - desktop.top;

    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    hr = D3D11CreateDevice(
        adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
        &featureLevel, 1, D3D11_SDK_VERSION,
        &d3d_device_, nullptr, &d3d_context_);
    if (FAILED(hr)) return false;

    hr = output1->DuplicateOutput(d3d_device_.Get(), &dup_);
    if (FAILED(hr)) return false;

    // Create encoder-friendly texture (DEFAULT usage, BIND_SHADER_RESOURCE)
    // — required by FFmpeg D3D11 HW encoders (NVENC/AMF/MF) which need SRV access
    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = width_;
    texDesc.Height = height_;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    texDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    texDesc.CPUAccessFlags = 0;
    hr = d3d_device_->CreateTexture2D(&texDesc, nullptr, &encoder_texture_);
    if (FAILED(hr)) return false;

    return true;
}

bool ScreenCapture::start(int monitor_index, int target_fps) {
    if (!initDXGI(monitor_index)) return false;
    target_fps_ = target_fps;
    running_ = true;
    capture_thread_ = std::make_unique<std::thread>(&ScreenCapture::captureLoop, this);
    return true;
}

void ScreenCapture::stop() {
    running_ = false;
    if (capture_thread_ && capture_thread_->joinable()) {
        capture_thread_->join();
    }
}

void ScreenCapture::captureLoop() {
    auto frame_interval = std::chrono::microseconds(1000000 / target_fps_);

    while (running_) {
        auto start = std::chrono::steady_clock::now();

        DXGI_OUTDUPL_FRAME_INFO frameInfo = {};
        ComPtr<IDXGIResource> resource;
        HRESULT hr = dup_->AcquireNextFrame(
            static_cast<UINT>(std::chrono::duration_cast<std::chrono::milliseconds>(frame_interval).count()),
            &frameInfo, &resource);

        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            continue;
        }

        if (SUCCEEDED(hr)) {
            ComPtr<ID3D11Texture2D> srcTexture;
            resource.As(&srcTexture);

            d3d_context_->CopyResource(encoder_texture_.Get(), srcTexture.Get());

            CapturedFrame frame;
            frame.texture = encoder_texture_;  // 传递编码器友好纹理 (DEFAULT usage, SRV-capable)
            frame.width = width_;
            frame.height = height_;
            frame.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();

            {
                std::lock_guard<std::mutex> lock(frame_mutex_);
                latest_frame_ = frame;
            }

            if (on_frame_) {
                on_frame_(frame);
            }

            dup_->ReleaseFrame();
        }

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (elapsed < frame_interval) {
            std::this_thread::sleep_for(frame_interval - elapsed);
        }
    }
}

bool ScreenCapture::captureFrame(CapturedFrame& out_frame) {
    std::lock_guard<std::mutex> lock(frame_mutex_);
    out_frame = latest_frame_;
    return out_frame.texture != nullptr;
}

int ScreenCapture::monitorCount() const {
    return GetSystemMetrics(SM_CMONITORS);
}
