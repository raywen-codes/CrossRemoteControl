#pragma once
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

extern "C" {
#include <libavutil/log.h>
}

// ============================================================================
// 日志模块 — 基于 spdlog，多线程安全，同时输出到控制台和文件
//
// 用法：
//   1. 程序启动时调用 Log::init(path, level) 一次
//   2. 之后直接使用 SPDLOG_* 宏：
//      SPDLOG_TRACE("..."), SPDLOG_DEBUG("..."), SPDLOG_INFO("..."),
//      SPDLOG_WARN("..."),  SPDLOG_ERROR("...")
//
// FFmpeg 内部日志自动重定向到 spdlog，前缀标记 [FFmpeg]。
// ============================================================================

namespace Log {

// FFmpeg 日志回调 — 将 FFmpeg 内部日志重定向到 spdlog
// 线程安全：spdlog 的 sink 均为多线程安全 (_mt)，可从任意线程调用。
inline void ffmpegLogCallback(void* /*avcl*/, int level, const char* fmt, va_list vl) {
    // vsnprintf 需要拷贝 va_list，因为后续可能还有其他 log callback 需要原始 vl
    va_list vl_copy;
    va_copy(vl_copy, vl);

    char buf[4096];
    int printed = vsnprintf(buf, sizeof(buf), fmt, vl_copy);
    va_end(vl_copy);

    if (printed <= 0) return;

    // 去除末尾换行符（FFmpeg 日志消息通常自带 \n）
    std::string msg(buf, static_cast<size_t>(printed));
    if (!msg.empty() && msg.back() == '\n') {
        msg.pop_back();
    }
    if (!msg.empty() && msg.back() == '\r') {
        msg.pop_back();
    }

    // FFmpeg 日志级别 → spdlog 级别映射
    if (level <= AV_LOG_FATAL) {
        SPDLOG_CRITICAL("[FFmpeg] {}", msg);
    } else if (level <= AV_LOG_ERROR) {
        SPDLOG_ERROR("[FFmpeg] {}", msg);
    } else if (level <= AV_LOG_WARNING) {
        SPDLOG_WARN("[FFmpeg] {}", msg);
    } else if (level <= AV_LOG_INFO) {
        SPDLOG_INFO("[FFmpeg] {}", msg);
    } else if (level <= AV_LOG_VERBOSE) {
        SPDLOG_DEBUG("[FFmpeg] {}", msg);
    } else {
        SPDLOG_TRACE("[FFmpeg] {}", msg);
    }
}

inline void init(const std::string& logPath, int level = spdlog::level::info) {
    try {
        auto file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath, true);
        file_sink->set_level(spdlog::level::trace);
        auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        console_sink->set_level(spdlog::level::trace);
        spdlog::sinks_init_list sinks = {file_sink, console_sink};
        auto logger = std::make_shared<spdlog::logger>("crc_agent", sinks);
        logger->set_level(static_cast<spdlog::level::level_enum>(level));
        logger->flush_on(spdlog::level::info);
        spdlog::flush_every(std::chrono::seconds(1));
        spdlog::set_default_logger(logger);
    } catch (...) {
        // 如果日志文件打不开，至少保证控制台输出
        auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        console_sink->set_level(spdlog::level::trace);
        auto logger = std::make_shared<spdlog::logger>("crc_agent", console_sink);
        logger->set_level(static_cast<spdlog::level::level_enum>(level));
        logger->flush_on(spdlog::level::info);
        spdlog::flush_every(std::chrono::seconds(1));
        spdlog::set_default_logger(logger);
    }

    // FFmpeg 日志重定向到 spdlog
    av_log_set_callback(ffmpegLogCallback);
}

inline void setLevel(int level) {
    auto logger = spdlog::get("crc_agent");
    if (logger) {
        logger->set_level(static_cast<spdlog::level::level_enum>(level));
    }
}

inline void shutdown() {
    spdlog::shutdown();
}

} // namespace Log
