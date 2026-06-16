#pragma once
#include <vector>
#include <string>
#include <utility>
#include <cstdint>

class QJsonArray;

enum class CodecFormat {
    H265_HW,   // Highest priority: HEVC hardware-accelerated
    H264_HW,   // H.264 hardware-accelerated
};

struct CapabilityEntry {
    std::string format;  // "hevc" | "h264"
    bool hw = false;
    bool support = false;
};

class CodecCapabilityDetector {
public:
    /// Run detection once at startup and cache results.
    /// Subsequent calls to detectEncoding/DecodingCapabilities() return cached data.
    /// Safe to call multiple times — subsequent calls are no-ops.
    static void detectAndCache();

    /// Host side: detect encoding capabilities (NVIDIA/AMD/Intel HW only).
    /// Returns cached results if detectAndCache() was called; runs detection on first call.
    static std::vector<CapabilityEntry> detectEncodingCapabilities();

    /// Guest side: detect decoding capabilities (D3D11VA HW only).
    /// Returns cached results if detectAndCache() was called; runs detection on first call.
    static std::vector<CapabilityEntry> detectDecodingCapabilities();

    /// Negotiate best format from local & remote capability lists.
    /// Iterates [H265_HW, H264_HW] in priority order,
    /// returns the first format where both sides have support=true.
    /// Falls back to H264_HW if no intersection found.
    static CodecFormat negotiate(
        const std::vector<CapabilityEntry>& local,
        const std::vector<CapabilityEntry>& remote);

    /// JSON serialization for signaling transport
    static std::vector<CapabilityEntry> fromJson(const QJsonArray& arr);
    static QJsonArray toJson(const std::vector<CapabilityEntry>& caps);

private:
    /// Map CodecFormat → (format, hw) pair for capability lookup
    static std::pair<std::string, bool> formatToEntry(CodecFormat f);

    /// Run the actual encoding detection (uncached)
    static std::vector<CapabilityEntry> detectEncodingCapabilitiesImpl();
    /// Run the actual decoding detection (uncached)
    static std::vector<CapabilityEntry> detectDecodingCapabilitiesImpl();

    static std::vector<CapabilityEntry> cachedEncodingCaps_;
    static std::vector<CapabilityEntry> cachedDecodingCaps_;
    static bool cached_;
};
