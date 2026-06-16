#include "shell_frame.h"
#include <cstring>
#include <QJsonDocument>
#include <QJsonObject>
#include <spdlog/spdlog.h>

namespace crc::shell {

// ============================================================
//  Frame — 属性查找
// ============================================================

std::optional<std::vector<uint8_t>> Frame::findAttr(uint8_t tag) const {
    for (const auto& a : attrs) {
        if (a.tag == tag) return a.value;
    }
    return std::nullopt;
}

std::optional<uint32_t> Frame::seq() const {
    auto v = findAttr(kAttrSeq);
    if (!v || v->size() < 4) return std::nullopt;
    return (static_cast<uint32_t>((*v)[0]) << 24)
         | (static_cast<uint32_t>((*v)[1]) << 16)
         | (static_cast<uint32_t>((*v)[2]) << 8)
         |  static_cast<uint32_t>((*v)[3]);
}

std::optional<uint32_t> Frame::ack() const {
    auto v = findAttr(kAttrAck);
    if (!v || v->size() < 4) return std::nullopt;
    return (static_cast<uint32_t>((*v)[0]) << 24)
         | (static_cast<uint32_t>((*v)[1]) << 16)
         | (static_cast<uint32_t>((*v)[2]) << 8)
         |  static_cast<uint32_t>((*v)[3]);
}

std::optional<uint64_t> Frame::timestamp() const {
    auto v = findAttr(kAttrTimestamp);
    if (!v || v->size() < 8) return std::nullopt;
    return (static_cast<uint64_t>((*v)[0]) << 56)
         | (static_cast<uint64_t>((*v)[1]) << 48)
         | (static_cast<uint64_t>((*v)[2]) << 40)
         | (static_cast<uint64_t>((*v)[3]) << 32)
         | (static_cast<uint64_t>((*v)[4]) << 24)
         | (static_cast<uint64_t>((*v)[5]) << 16)
         | (static_cast<uint64_t>((*v)[6]) << 8)
         |  static_cast<uint64_t>((*v)[7]);
}

std::optional<uint8_t> Frame::encoding() const {
    auto v = findAttr(kAttrEncoding);
    if (!v || v->empty()) return std::nullopt;
    return (*v)[0];
}

std::string Frame::payloadAsString() const {
    return std::string(reinterpret_cast<const char*>(payload.data()), payload.size());
}

QJsonObject Frame::payloadAsJson() const {
    auto bytes = QByteArray::fromRawData(
        reinterpret_cast<const char*>(payload.data()),
        static_cast<int>(payload.size()));
    return QJsonDocument::fromJson(bytes).object();
}

// ============================================================
//  核心编码
// ============================================================

static std::vector<uint8_t> encodeAttrs(const std::vector<Attr>& attrs) {
    size_t total = 0;
    for (const auto& a : attrs) total += 2 + a.value.size();
    std::vector<uint8_t> buf;
    buf.reserve(total);
    for (const auto& a : attrs) {
        buf.push_back(a.tag);
        buf.push_back(static_cast<uint8_t>(a.value.size()));
        buf.insert(buf.end(), a.value.begin(), a.value.end());
    }
    return buf;
}

static std::vector<uint8_t> encodeCore(uint8_t type, uint8_t version,
                                        uint16_t termId,
                                        const std::vector<Attr>& attrs,
                                        const uint8_t* payload, size_t payLen) {
    if (payLen > kMaxPayload) payLen = kMaxPayload;

    auto attrBytes = encodeAttrs(attrs);
    uint8_t attrLen = static_cast<uint8_t>(attrBytes.size());

    size_t total = kHeaderSize + attrLen + payLen;
    std::vector<uint8_t> frame(total, 0);

    frame[0] = type;
    frame[1] = version;
    frame[2] = static_cast<uint8_t>((termId >> 8) & 0xFF);
    frame[3] = static_cast<uint8_t>(termId & 0xFF);
    frame[4] = static_cast<uint8_t>((payLen >> 8) & 0xFF);
    frame[5] = static_cast<uint8_t>(payLen & 0xFF);
    frame[6] = attrLen;

    if (!attrBytes.empty()) {
        std::memcpy(frame.data() + kHeaderSize, attrBytes.data(), attrLen);
    }
    if (payLen > 0) {
        std::memcpy(frame.data() + kHeaderSize + attrLen, payload, payLen);
    }

    return frame;
}

std::vector<uint8_t> encode(const Frame& f) {
    return encodeCore(f.type, f.version, f.term_id, f.attrs,
                      f.payload.data(), f.payload.size());
}

// ============================================================
//  便捷构造函数 — 控制帧
// ============================================================

std::vector<uint8_t> encodePing() {
    return encodeCore(kTypePing, kVersion, kTermSession, {}, nullptr, 0);
}

std::vector<uint8_t> encodePong() {
    return encodeCore(kTypePong, kVersion, kTermSession, {}, nullptr, 0);
}

// ============================================================
//  便捷构造函数 — 认证帧
// ============================================================

std::vector<uint8_t> encodeAuthCreds(const std::string& user, const std::string& pass) {
    QJsonObject creds;
    creds["user"] = QString::fromStdString(user);
    creds["pwd"] = QString::fromStdString(pass);
    QByteArray payload = QJsonDocument(creds).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeAuthCreds, kVersion, kTermSession, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

std::vector<uint8_t> encodeAuthResult(bool ok, const std::string& errMsg) {
    QJsonObject result;
    result["ok"] = ok;
    if (!ok) {
        result["error"] = QString::fromStdString(errMsg);
    }
    QByteArray payload = QJsonDocument(result).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeAuthResult, kVersion, kTermSession, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

// ============================================================
//  便捷构造函数 — 终端数据帧
// ============================================================

std::vector<uint8_t> encodeTermData(uint16_t termId, const uint8_t* data, size_t len) {
    return encodeCore(kTypeTermData, kVersion, termId, {}, data, len);
}

std::vector<uint8_t> encodeTermResize(uint16_t termId, uint16_t cols, uint16_t rows) {
    QJsonObject resize;
    resize["cols"] = static_cast<int>(cols);
    resize["rows"] = static_cast<int>(rows);
    QByteArray payload = QJsonDocument(resize).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeTermResize, kVersion, termId, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

std::vector<uint8_t> encodeTermSignal(uint16_t termId, const std::string& signal) {
    QJsonObject sig;
    sig["signal"] = QString::fromStdString(signal);
    QByteArray payload = QJsonDocument(sig).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeTermSignal, kVersion, termId, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

// ============================================================
//  便捷构造函数 — 终端生命周期帧
// ============================================================

std::vector<uint8_t> encodeTermOpen(uint16_t cols, uint16_t rows) {
    QJsonObject open;
    open["cols"] = static_cast<int>(cols);
    open["rows"] = static_cast<int>(rows);
    QByteArray payload = QJsonDocument(open).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeTermOpen, kVersion, kTermSession, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

std::vector<uint8_t> encodeTermOpened(uint16_t termId, uint16_t cols, uint16_t rows) {
    QJsonObject opened;
    opened["term_id"] = static_cast<int>(termId);
    opened["cols"]   = static_cast<int>(cols);
    opened["rows"]   = static_cast<int>(rows);
    QByteArray payload = QJsonDocument(opened).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeTermOpened, kVersion, termId, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

std::vector<uint8_t> encodeTermClose(uint16_t termId) {
    return encodeCore(kTypeTermClose, kVersion, termId, {}, nullptr, 0);
}

std::vector<uint8_t> encodeTermClosed(uint16_t termId, const std::string& reason) {
    QJsonObject closed;
    closed["reason"] = QString::fromStdString(reason);
    QByteArray payload = QJsonDocument(closed).toJson(QJsonDocument::Compact);
    return encodeCore(kTypeTermClosed, kVersion, termId, {},
                      reinterpret_cast<const uint8_t*>(payload.constData()),
                      static_cast<size_t>(payload.size()));
}

// ============================================================
//  解析
// ============================================================

static std::vector<Attr> parseAttrBlock(const uint8_t* data, size_t len) {
    std::vector<Attr> attrs;
    size_t pos = 0;
    while (pos + 2 <= len) {
        uint8_t tag    = data[pos];
        uint8_t valLen = data[pos + 1];
        pos += 2;
        size_t end = pos + valLen;
        if (end > len) break;
        Attr a;
        a.tag = tag;
        a.value.assign(data + pos, data + end);
        attrs.push_back(std::move(a));
        pos = end;
    }
    return attrs;
}

std::optional<Frame> parse(const uint8_t* data, size_t len) {
    if (len < kHeaderSize) {
        SPDLOG_WARN("[shell] Frame too short: {} < {}", len, kHeaderSize);
        return std::nullopt;
    }

    Frame f;
    f.type    = data[0];
    f.version = data[1];
    f.term_id = static_cast<uint16_t>((static_cast<uint16_t>(data[2]) << 8) | data[3]);

    uint16_t payLen  = (static_cast<uint16_t>(data[4]) << 8) | data[5];
    uint8_t  attrLen = data[6];

    if (attrLen > 0) {
        size_t attrStart = kHeaderSize;
        size_t attrEnd   = std::min(attrStart + attrLen, len);
        f.attrs = parseAttrBlock(data + attrStart, attrEnd - attrStart);
    }

    size_t dataStart = kHeaderSize + attrLen;
    size_t totalLen  = dataStart + payLen;
    size_t avail     = std::min(totalLen, len);

    if (dataStart < avail) {
        f.payload.assign(data + dataStart, data + avail);
    }

    return f;
}

// ============================================================
//  Payload 解析辅助
// ============================================================

AuthResult parseAuthResult(const Frame& f) {
    auto json = f.payloadAsJson();
    AuthResult r;
    r.ok    = json.value("ok").toBool();
    r.error = json.value("error").toString().toStdString();
    return r;
}

Resize parseTermResize(const Frame& f) {
    auto json = f.payloadAsJson();
    Resize r;
    r.cols = static_cast<uint16_t>(json.value("cols").toInt(80));
    r.rows = static_cast<uint16_t>(json.value("rows").toInt(24));
    return r;
}

TermOpened parseTermOpened(const Frame& f) {
    auto json = f.payloadAsJson();
    TermOpened r;
    r.term_id = static_cast<uint16_t>(json.value("term_id").toInt(0));
    r.cols    = static_cast<uint16_t>(json.value("cols").toInt(80));
    r.rows    = static_cast<uint16_t>(json.value("rows").toInt(24));
    return r;
}

} // namespace crc::shell
