#pragma once
#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>
#include <QJsonObject>

namespace crc::shell {

// ── 帧类型 ──────────────────────────────────────────────────

// 控制帧 0x00–0x0F
constexpr uint8_t kTypePing       = 0x00;
constexpr uint8_t kTypePong       = 0x01;

// 认证帧 0x10–0x1F
constexpr uint8_t kTypeAuthCreds  = 0x10;
constexpr uint8_t kTypeAuthResult = 0x11;

// 终端数据帧 0x20–0x2F
constexpr uint8_t kTypeTermData   = 0x20;
constexpr uint8_t kTypeTermResize = 0x21;
constexpr uint8_t kTypeTermSignal = 0x22;

// 终端生命周期帧 0x30–0x3F
constexpr uint8_t kTypeTermOpen   = 0x30;
constexpr uint8_t kTypeTermOpened = 0x31;
constexpr uint8_t kTypeTermClose  = 0x32;
constexpr uint8_t kTypeTermClosed = 0x33;

// ── term_id 保留值 ──────────────────────────────────────────
constexpr uint16_t kTermReserved  = 0x0000;
constexpr uint16_t kTermSession   = 0xFFFF;

// ── 协议常量 ────────────────────────────────────────────────
constexpr uint8_t  kVersion       = 1;
constexpr size_t   kHeaderSize    = 7;  // type(1) + vers(1) + term_id(2) + pay_len(2) + attr_len(1)
constexpr uint16_t kMaxPayload    = 65535;

// ── 属性 Tag ────────────────────────────────────────────────
constexpr uint8_t kAttrSeq         = 0x01;
constexpr uint8_t kAttrAck         = 0x02;
constexpr uint8_t kAttrTimestamp   = 0x03;
constexpr uint8_t kAttrEncoding    = 0x04;
constexpr uint8_t kAttrCompression = 0x05;

// ── 属性 ────────────────────────────────────────────────────
struct Attr {
    uint8_t tag = 0;
    std::vector<uint8_t> value;
};

// ── 帧 ──────────────────────────────────────────────────────
struct Frame {
    uint8_t  type    = 0;
    uint8_t  version = 0;
    uint16_t term_id = 0;
    std::vector<Attr> attrs;
    std::vector<uint8_t> payload;

    // 属性查找
    std::optional<std::vector<uint8_t>> findAttr(uint8_t tag) const;
    std::optional<uint32_t> seq() const;
    std::optional<uint32_t> ack() const;
    std::optional<uint64_t> timestamp() const;
    std::optional<uint8_t> encoding() const;

    // Payload 辅助
    std::string payloadAsString() const;
    QJsonObject payloadAsJson() const;
};

// ── 编码 ────────────────────────────────────────────────────
std::vector<uint8_t> encode(const Frame& f);
std::vector<uint8_t> encodePing();
std::vector<uint8_t> encodePong();
std::vector<uint8_t> encodeAuthCreds(const std::string& user, const std::string& pass);
std::vector<uint8_t> encodeAuthResult(bool ok, const std::string& errMsg = "");
std::vector<uint8_t> encodeTermData(uint16_t termId, const uint8_t* data, size_t len);
std::vector<uint8_t> encodeTermResize(uint16_t termId, uint16_t cols, uint16_t rows);
std::vector<uint8_t> encodeTermSignal(uint16_t termId, const std::string& signal);
std::vector<uint8_t> encodeTermOpen(uint16_t cols, uint16_t rows);
std::vector<uint8_t> encodeTermOpened(uint16_t termId, uint16_t cols, uint16_t rows);
std::vector<uint8_t> encodeTermClose(uint16_t termId);
std::vector<uint8_t> encodeTermClosed(uint16_t termId, const std::string& reason = "");

// ── 解析 ────────────────────────────────────────────────────
std::optional<Frame> parse(const uint8_t* data, size_t len);

// ── payload 解析 ─────────────────────────────────────────────
struct AuthResult { bool ok; std::string error; };
AuthResult parseAuthResult(const Frame& f);
struct Resize { uint16_t cols; uint16_t rows; };
struct TermOpened { uint16_t term_id; uint16_t cols; uint16_t rows; };
Resize parseTermResize(const Frame& f);
TermOpened parseTermOpened(const Frame& f);

} // namespace crc::shell
