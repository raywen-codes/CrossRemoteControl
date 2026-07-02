# 03 - WebRTC DataChannel 协议

## 概述

在信令阶段完成后，Agent（被控端）和 Viewer（控制端）之间建立 WebRTC PeerConnection 进行 P2P 通信。连接上复用了 5 条 DataChannel，各自承载不同类型的数据流。

底层使用 libdatachannel 库（v0.24.0），WebRTC 标准兼容。

## WebRTC 连接建立

### 1. ICE/STUN/TURN 配置

```cpp
struct TransportConfig {
    std::string stun_server;   // STUN 服务器地址（如 "stun:stun.l.google.com:19302"）
    std::string turn_server;   // TURN 服务器地址（如 "turn:turn.example.com:3478"）
    std::string turn_user;     // TURN 用户名
    std::string turn_pass;     // TURN 密码
};
```

### 2. SDP 交换流程

```
Agent (Offer 方 / 被控端)              Viewer (Answer 方 / 控制端)
─────────────────────────              ─────────────────────────
                                          
1. Create PeerConnection                1. Create PeerConnection
2. Create DataChannels                  2. Wait for remote offer
   (video, control, file, shell)          

3. setLocalCallbacks()                  3. setLocalCallbacks()
   → onLocalDescription(SDP offer)       

4. 通过 Signaling 发送 SDP offer ──────► 4. setRemoteDescription(offer)
                                           → onLocalDescription(SDP answer)
                                        5. 通过 Signaling 发送 SDP answer
                                          
6. setRemoteDescription(answer) ◄───────  

7. 双向 ICE candidate 交换 ◄──────────► 7. 双向 ICE candidate 交换

8. PeerConnection State → Connected     8. PeerConnection State → Connected
```

### 3. SDP/ICE 回调接口

```cpp
// C++ 侧回调类型
using IceCallback  = std::function<void(const std::string& candidate, const std::string& mid)>;
using SdpCallback  = std::function<void(const std::string& sdp)>;
using StateCallback = std::function<void(int state)>;

// WebRTCTransport 公共接口
void setLocalCallbacks(SdpCallback on_sdp, IceCallback on_ice);
void setRemoteOffer(const std::string& sdp, SdpCallback on_answer, IceCallback on_ice);
void setRemoteAnswer(const std::string& sdp);
void addRemoteCandidate(const std::string& candidate, const std::string& mid);
```

### 4. PeerConnection 状态

状态值映射自 `rtc::PeerConnection::State` 枚举：
- `0` — New
- `1` — Connecting
- `2` — Connected
- `3` — Disconnected
- `4` — Failed
- `5` — Closed

---

## DataChannel 定义

### 通道列表

| # | 名称 | ChannelRole 枚举 | 可靠性 | 有序性 | 最大重传 | 方向 | 用途 |
|---|------|-----------------|--------|--------|---------|------|------|
| 0 | `video` | Video | ❌ Unreliable | ❌ Unordered | 0 | Agent→Viewer | H.265/H.264 编码视频帧 |
| 1 | `control` | Control | ✅ Reliable | ✅ Ordered | ∞ | 双向 | 鼠标/键盘/剪贴板控制指令 |
| 2 | `file` | File | ✅ Reliable | ✅ Ordered | ∞ | 双向 | 文件传输数据块 |
| 3 | `shell` | Shell | ✅ Reliable | ✅ Ordered | ∞ | Agent→Viewer | 终端 PTY 输出流 |
| 4 | `audio` | Audio | ❌ Unreliable | ✅ Ordered | 0 | 预留 | 音频流（未实现） |

### 通道配置代码

```cpp
ChannelConfig DataChannelManager::configForRole(ChannelRole role) {
    switch (role) {
        case ChannelRole::Video:  return {role, false, false, 0};   // unreliable, unordered
        case ChannelRole::Control: return {role, true, true, -1};   // reliable, ordered
        case ChannelRole::File:   return {role, true, true, -1};   // reliable, ordered
        case ChannelRole::Shell:  return {role, true, true, -1};   // reliable, ordered
        case ChannelRole::Audio:  return {role, false, true, 0};   // unreliable, ordered
    }
}
```

**注意：** 当前实现中，音频通道 (`audio`) 未被 `createAllChannels()` 创建，仅保留定义供未来使用。

---

## 通道协议详解

### Channel 0: Video — 视频流

| 属性 | 值 |
|------|-----|
| 传输层 | Unreliable / Unordered |
| 方向 | Agent → Viewer |
| 编码 | H.265 (优先) / H.264 (回退) |
| 硬件加速 | DXVA2 (Win), VAAPI/NVDEC (Linux) |

**数据格式：**

视频帧以 FFmpeg 编码后的 NAL 单元流（Annex B 格式）传输。每个消息包含一个完整的编码帧。

```
┌──────────────────────────────────────┐
│  NAL Unit(s)  (Annex B Format)       │
│  00 00 00 01 [nal_type] [payload]    │
│  ...                                  │
└──────────────────────────────────────┘
```

- 关键帧 (I-frame) 会以单独的消息发送，包含 SPS/PPS NAL 单元。
- 解码端 (`FFmpegDecoder`) 使用硬件加速解码器重建帧。
- 解码后的帧通过无锁队列 (`FrameQueue`) 传递到渲染线程。

**接收侧处理：**
```cpp
// SessionImpl::processVideoData
void SessionImpl::processVideoData(const uint8_t* data, size_t len) {
    for (auto& v : views_) {
        if (v->decoder) {
            v->decoder->decode(data, len);
        }
    }
}
```

**编码参数建议：**

| 场景 | 质量模式 | 码率建议 |
|------|---------|---------|
| 办公/静态 | QUALITY_CLEAR | 2-5 Mbps |
| 视频/动画 | QUALITY_SMOOTH | 5-10 Mbps |
| 自适应 | QUALITY_ADAPTIVE | 动态调整 |

---

### Channel 1: Control — 控制指令

| 属性 | 值 |
|------|-----|
| 传输层 | Reliable / Ordered |
| 方向 | Viewer → Agent (主要), 双向 |
| 格式 | 二进制结构化消息 |

**消息类型定义：**

```
控制消息 = 1字节 MessageType + N字节 Payload
```

#### 鼠标事件

```
┌──────────┬──────────┬──────────┬──────────┬──────────┬──────────┐
│ Type:0x01│ Button   │ Action   │  X (2B)  │  Y (2B)  │ Delta(2B)│
│ (1 byte) │ (1 byte) │ (1 byte) │ (2 bytes)│ (2 bytes)│ (2 bytes)│
└──────────┴──────────┴──────────┴──────────┴──────────┴──────────┘
```

对应 C 结构体：
```c
typedef struct {
    int x, y;      // 坐标
    int button;    // 0=左键, 1=中键, 2=右键
    int action;    // 0=按下, 1=释放, 2=移动
    int delta;     // 滚轮增量
} MouseEvent;
```

#### 键盘事件

```
┌──────────┬──────────┬──────────┬───────────────┐
│ Type:0x02│ Key Code │ Action   │ Modifiers     │
│ (1 byte) │ (2 bytes)│ (1 byte) │ (2 bytes)     │
└──────────┴──────────┴──────────┴───────────────┘
```

对应 C 结构体：
```c
typedef struct {
    int key_code;   // 虚拟键码
    int action;     // 0=按下, 1=释放
    int modifiers;  // 修饰键掩码 (Ctrl/Alt/Shift/Win)
} KeyboardEvent;
```

#### 剪贴板事件

```
┌──────────┬──────────┬──────────┬──────────────────────────┐
│ Type:0x10│ ClipType │ Data Len │ Clipboard Data           │
│ (1 byte) │ (1 byte) │ (4 bytes)│ (variable)               │
└──────────┴──────────┴──────────┴──────────────────────────┘
```

剪贴板类型：
- `0` — TEXT
- `1` — IMAGE
- `2` — FILES

---

### Channel 2: File — 文件传输

| 属性 | 值 |
|------|-----|
| 传输层 | Reliable / Ordered |
| 方向 | 双向 |
| 模式 | 分块传输，带进度回调 |

**消息格式（设计）：**

```
┌──────────┬─────────────┬──────────┬──────────┬──────────────────┐
│ Type     │ Task ID     │ Chunk #  │ Total    │ Data             │
│ (1 byte) │ (16 bytes)  │ (4 bytes)│ (4 bytes)│ (variable)       │
└──────────┴─────────────┴──────────┴──────────┴──────────────────┘
```

**消息类型：**

| Type | 含义 |
|------|------|
| 0x20 | FILE_START — 文件传输开始（包含文件名、总大小等元数据） |
| 0x21 | FILE_CHUNK — 文件数据块 |
| 0x22 | FILE_COMPLETE — 传输完成 |
| 0x23 | FILE_CANCEL — 取消传输 |
| 0x24 | FILE_REQUEST — 请求远程文件 |

**C API 接口：**
```c
int vc_file_send(const char* session_id, const char** local_paths,
                 int count, const char* remote_dir, char* out_task_id);
int vc_file_recv(const char* session_id, const char** remote_paths,
                 int count, const char* local_dir, char* out_task_id);
int vc_file_cancel(const char* task_id);
int vc_file_get_progress(const char* task_id, FileProgress* out);
```

**FileProgress 结构：**
```c
typedef struct {
    int percent;          // 进度百分比 (0-100)
    int64_t sent_bytes;   // 已发送字节数
    int64_t total_bytes;  // 总字节数
    int status;           // 0=传输中, 1=完成, 2=取消, -1=错误
} FileProgress;
```

---

### Channel 3: Shell — 终端流

| 属性 | 值 |
|------|-----|
| 传输层 | Reliable / Ordered |
| 方向 | Agent → Viewer (PTY 输出), Viewer → Agent (键盘输入) |
| 编码 | UTF-8 文本 + ANSI/XTerm 转义序列 |

**数据格式：**

PTY 原始输出，包含 ANSI 转义序列。接收端通过 `TermEmulator` / `AnsiParser` 解析渲染。

```cpp
// 接收侧处理
void SessionImpl::processShellData(const uint8_t* data, size_t len) {
    for (auto& t : terminals_) {
        if (t->emulator) {
            t->emulator->feed(reinterpret_cast<const char*>(data), len);
        }
    }
}
```

**回调通知：**
```c
void (*on_term_output)(int term_id, const char* data, int len);  // 终端输出内容
void (*on_term_title)(int term_id, const char* title);           // 终端标题变更
void (*on_term_bell)(int term_id);                               // 终端响铃
```

**终端配置：**
```c
typedef struct {
    const char* font_name;       // 字体名称
    int font_size;               // 字体大小
    int scrollback_lines;        // 回滚缓冲区行数
    uint32_t foreground_color;   // 前景色 (RGBA)
    uint32_t background_color;   // 背景色 (RGBA)
} TermConfig;
```

---

## Session 内部消息路由

```cpp
void SessionImpl::onChannelData(int channel_role, const uint8_t* data, size_t len) {
    switch (channel_role) {
        case 0: processVideoData(data, len);   break;  // → FFmpegDecoder
        case 1: processControlData(data, len);  break;  // → 输入注入
        case 2: processFileData(data, len);     break;  // → FileTransfer
        case 3: processShellData(data, len);    break;  // → TermEmulator
    }
}
```

---

## 发送数据

通过 Viewer Core C API 发送数据到指定通道：

```c
int vc_session_send(const char* session_id, int channel_role,
                     const uint8_t* data, size_t len);
```

> **注意：** `channel_role` 使用整数 0-4，对应 ChannelRole 枚举值。

---

## 连接信息查询

```c
int vc_get_connection_info(const char* session_id, ConnectionInfo* out_info);
```

```c
typedef struct {
    int connected;       // 是否已连接 (0/1)
    int is_p2p;          // 是否 P2P 直连 (0/1，1=直连，0=TURN 中继)
    int rtt_ms;          // 往返延迟（毫秒）
    float loss_rate;     // 丢包率 (0.0 ~ 1.0)
    int bitrate_kbps;    // 当前码率 (kbps)
    int fps;             // 视频帧率
    int width, height;   // 视频分辨率
    const char* codec;   // 编码格式 ("h265" / "h264")
} ConnectionInfo;
```
