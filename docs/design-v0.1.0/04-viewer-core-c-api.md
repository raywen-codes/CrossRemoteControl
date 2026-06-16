# 04 - Viewer Core C API

## 概述

Viewer Core 是一个跨平台共享库 (Windows: `viewer_core.dll`, Linux: `libviewer_core.so`)，导出一套稳定的 C API（33 个函数）。它是连接管理的核心层，封装了 WebRTC 传输、视频解码、终端模拟、剪贴板同步和文件传输等所有功能。

**设计原则：**
- 零 Qt 依赖
- 纯 C ABI（内部 C++17 实现）
- 单例 SessionManager 管理所有会话
- CallbackBridge 单例存储用户注册的回调

---

## 生命周期管理

### vc_init

```c
int vc_init(const ViewerConfig* cfg);
```

初始化 Viewer Core，必须在调用其他任何 API 之前调用。

**参数 `ViewerConfig`：**
```c
typedef struct {
    const char* log_path;            // 日志文件路径
    int log_level;                   // 日志级别 (0=ERROR, 1=WARN, 2=INFO, 3=DEBUG)
    const char* stun_server;         // STUN 服务器地址
    const char* turn_server;         // TURN 服务器地址
    const char* turn_user;           // TURN 用户名
    const char* turn_pass;           // TURN 密码
    int enable_hardware_decode;      // 是否启用硬件解码 (0/1)
    int prefer_codec;                // 优先编码 (0=H.265, 1=H.264)
} ViewerConfig;
```

**返回值：**
| 返回值 | 说明 |
|--------|------|
| 0 | 成功 |
| -1001 | cfg 参数为 NULL |

**注意：** STUN/TURN 配置在 `vc_init` 时存储为全局静态变量，后续 `vc_connect` 调用自动使用。

---

### vc_shutdown

```c
int vc_shutdown(void);
```

关闭 Viewer Core，释放所有资源。

---

### vc_get_version

```c
int vc_get_version(char* buf, int len);
```

获取 Viewer Core 版本号字符串。当前版本：`"1.0.0"`。

**参数：** `buf` 至少需要 8 字节。

---

### vc_get_state

```c
int vc_get_state(void);
```

获取初始化状态：`0` = 未初始化, `1` = 已初始化。

---

## 连接管理

### vc_connect

```c
int vc_connect(const char* server_url, const char* peer_id,
               const char* credential, TargetType* out_target_type,
               char* out_session_id);
```

创建到远程设备的连接会话。

**参数：**
| 参数 | 类型 | 说明 |
|------|------|------|
| `server_url` | const char* | 信令服务器 URL |
| `peer_id` | const char* | 对端设备 ID |
| `credential` | const char* | 认证凭据 |
| `out_target_type` | TargetType* | [输出] 目标设备类型 |
| `out_session_id` | char* | [输出] 会话 ID（调用方保证 ≥64 字节缓冲区） |

**TargetType 枚举：**
```c
typedef enum {
    TARGET_WINDOWS_DESKTOP = 0,  // Windows 桌面（远程桌面 + 视频流）
    TARGET_LINUX_SHELL = 1       // Linux 终端（SSH/PTY 终端）
} TargetType;
```

**目标类型检测逻辑：** peer_id 中包含 "linux" 或 "shell" → `TARGET_LINUX_SHELL`，否则 → `TARGET_WINDOWS_DESKTOP`。

**会话 ID 格式：** `"sess_"` + 自增序号，例如 `"sess_1"`, `"sess_2"`。

**内部流程：**
1. 检测目标类型
2. 生成 session_id
3. 通过 `SessionManager` 创建 `SessionImpl`
4. 初始化 `WebRTCTransport`（使用 `vc_init` 时存储的 ICE 配置）
5. 注册 SDP/ICE 信令回调到 `CallbackBridge`
6. 调用 `startSignaling()` → 创建 4 条 DataChannel → 触发 SDP Offer
7. 通过回调通知上层 `on_connected`

**返回值：** `0` 成功, `-1001` 参数为 NULL, `-1` 内部错误。

---

### vc_disconnect

```c
int vc_disconnect(const char* session_id);
```

断开指定会话，销毁 WebRTC 连接和所有关联资源（视图、终端等）。

**副作用：** 触发 `on_disconnected` 回调。

---

### vc_get_connection_info

```c
int vc_get_connection_info(const char* session_id, ConnectionInfo* out_info);
```

查询连接状态和统计信息。

```c
typedef struct {
    int connected;       // 是否已连接
    int is_p2p;          // 是否 P2P 直连
    int rtt_ms;          // 往返延迟
    float loss_rate;     // 丢包率
    int bitrate_kbps;    // 当前码率
    int fps;             // 帧率
    int width, height;   // 分辨率
    const char* codec;   // 编码格式
} ConnectionInfo;
```

---

## 信令桥接

用于将外部信令（如 WebSocket 消息）注入到 Viewer Core 的 WebRTC 引擎中。

### vc_session_set_signaling_callbacks

```c
int vc_session_set_signaling_callbacks(
    const char* session_id,
    void (*on_sdp)(const char* sid, const char* sdp, int is_offer),
    void (*on_ice)(const char* sid, const char* candidate, const char* mid));
```

设置会话的信令回调函数。当 WebRTC 引擎产生 SDP 或 ICE 候选时，会调用这些回调。

**参数：**
- `on_sdp` — SDP 生成回调，`is_offer` 为 1 表示 Offer，0 表示 Answer
- `on_ice` — ICE candidate 生成回调

---

### vc_session_feed_remote_sdp

```c
int vc_session_feed_remote_sdp(const char* session_id, const char* sdp, int is_offer);
```

将远端 SDP 注入到会话的 WebRTC 引擎中。

**参数：**
- `sdp` — 远端 SDP 文本
- `is_offer` — 1 表示这是一个 Offer（需要生成 Answer），0 表示这是一个 Answer

**内部行为：**
- `is_offer=1` → 调用 `setRemoteOffer()`，设置本地 Answer + ICE 回调
- `is_offer=0` → 调用 `setRemoteAnswer()`

---

### vc_session_feed_remote_ice

```c
int vc_session_feed_remote_ice(const char* session_id, const char* candidate, const char* mid);
```

将远端 ICE candidate 注入到会话的 WebRTC 引擎中。

---

### vc_session_send

```c
int vc_session_send(const char* session_id, int channel_role,
                     const uint8_t* data, size_t len);
```

通过指定 DataChannel 发送数据到对端。

**channel_role 取值：** `0`=Video, `1`=Control, `2`=File, `3`=Shell, `4`=Audio（预留）。

---

## 视图管理 (Video View)

### vc_view_create

```c
int vc_view_create(const char* session_id, HWND parent_wnd,
                   const ViewRect* rect, int* out_view_id);
```

在指定会话上创建一个视频渲染视图。

```c
typedef struct {
    int x, y, width, height;
} ViewRect;
```

**参数：**
- `parent_wnd` — 父窗口句柄（Windows: HWND, Linux: void*）
- `rect` — 视图位置和大小
- `out_view_id` — [输出] 新建视图的 ID

---

### vc_view_destroy

```c
int vc_view_destroy(int view_id);
```

销毁指定的视频视图。

---

### vc_view_resize

```c
int vc_view_resize(int view_id, const ViewRect* rect);
```

调整视图大小。

---

### vc_view_set_quality

```c
int vc_view_set_quality(int view_id, QualityMode mode);
```

设置视频质量模式。

```c
typedef enum {
    QUALITY_SMOOTH = 0,    // 流畅优先（较低码率，高帧率）
    QUALITY_CLEAR = 1,     // 清晰优先（较高码率）
    QUALITY_ADAPTIVE = 2   // 自适应（根据网络状况动态调整）
} QualityMode;
```

---

### vc_view_snapshot

```c
int vc_view_snapshot(int view_id, const char* save_path);
```

截取当前视图画面并保存到文件。

---

### vc_view_switch_monitor

```c
int vc_view_switch_monitor(int view_id, int monitor_index);
```

切换到指定显示器（多显示器场景）。

---

## 终端管理 (Terminal)

### vc_term_create

```c
int vc_term_create(const char* session_id, HWND parent_wnd,
                   const TermConfig* cfg, int cols, int rows,
                   int* out_term_id);
```

创建终端会话。

```c
typedef struct {
    const char* font_name;       // 字体名称
    int font_size;               // 字体大小
    int scrollback_lines;        // 回滚行数
    uint32_t foreground_color;   // 前景色
    uint32_t background_color;   // 背景色
} TermConfig;
```

---

### vc_term_destroy

```c
int vc_term_destroy(int term_id);
```

销毁终端实例。

---

### vc_term_resize

```c
int vc_term_resize(int term_id, int cols, int rows);
```

调整终端行列大小。

---

### vc_term_write

```c
int vc_term_write(int term_id, const char* data, int len);
```

向远程终端写入数据（发送键盘输入）。

---

### vc_term_paste

```c
int vc_term_paste(int term_id, const char* text);
```

向远程终端粘贴文本。

---

### vc_term_get_selection

```c
int vc_term_get_selection(int term_id, char* buf, int len);
```

获取终端当前选中的文本。

---

## 输入注入 (Input Injection)

> **注意：** 当前实现中这些函数返回 -9999（未实现），输入注入逻辑位于 Agent 端。

```c
int vc_input_send_mouse(const char* session_id, const MouseEvent* ev);
int vc_input_send_keyboard(const char* session_id, const KeyboardEvent* ev);
int vc_input_send_wheel(const char* session_id, int delta);
```

```c
typedef struct {
    int x, y;       // 坐标位置
    int button;     // 0=左键, 1=中键, 2=右键
    int action;     // 0=按下, 1=释放, 2=移动
    int delta;      // 滚轮增量
} MouseEvent;

typedef struct {
    int key_code;   // 虚拟键码
    int action;     // 0=按下, 1=释放
    int modifiers;  // 修饰键掩码
} KeyboardEvent;
```

---

## SSH 服务器

> **注意：** 当前实现中这些函数返回 -9999（未实现）。

```c
int vc_ssh_server_start(const SshServerConfig* cfg);
int vc_ssh_server_stop(void);
int vc_ssh_server_get_state(void);
int vc_ssh_server_get_sessions(void* list, int* count);
```

```c
typedef struct {
    int port;                    // 监听端口
    const char* bind_addr;       // 绑定地址
    const char* host_key_path;   // 主机密钥路径
    const char* allowed_shell;   // 允许的 Shell
    int max_sessions;            // 最大会话数
    int auth_timeout_sec;        // 认证超时（秒）
    const char* credential;      // 认证凭据
} SshServerConfig;
```

---

## 剪贴板同步

```c
int vc_clipboard_send(const char* session_id, ClipboardType type,
                      const void* data, int len);
int vc_clipboard_pull(const char* session_id);
```

```c
typedef enum {
    CLIPBOARD_TEXT = 0,
    CLIPBOARD_IMAGE = 1,
    CLIPBOARD_FILES = 2
} ClipboardType;
```

---

## 文件传输

```c
int vc_file_send(const char* session_id, const char** local_paths,
                 int count, const char* remote_dir, char* out_task_id);
int vc_file_recv(const char* session_id, const char** remote_paths,
                 int count, const char* local_dir, char* out_task_id);
int vc_file_cancel(const char* task_id);
int vc_file_get_progress(const char* task_id, FileProgress* out);
```

```c
typedef struct {
    int percent;          // 进度 0-100
    int64_t sent_bytes;   // 已发送字节数
    int64_t total_bytes;  // 总字节数
    int status;           // 0=传输中, 1=完成, 2=取消, -1=错误
} FileProgress;
```

---

## 回调注册

### vc_register_callbacks

```c
int vc_register_callbacks(const ViewerCallbacks* cb);
```

注册全局回调函数集。所有事件通过此结构通知上层。

```c
typedef struct {
    // 连接事件
    void (*on_connected)(const char* session_id, TargetType type, const ConnectionInfo* info);
    void (*on_disconnected)(const char* session_id, int reason);

    // 信令事件（当 Agent 自行管理信令时使用）
    void (*on_signaling_sdp)(const char* session_id, const char* sdp, int is_offer);
    void (*on_signaling_ice)(const char* session_id, const char* candidate, const char* mid);

    // 错误
    void (*on_error)(int code, const char* msg);

    // 视频事件
    void (*on_first_frame)(int view_id, int w, int h);
    void (*on_quality_changed)(const char* sid, QualityMode mode, int br, int fps, int rtt);

    // 终端事件
    void (*on_term_output)(int term_id, const char* data, int len);
    void (*on_term_title)(int term_id, const char* title);
    void (*on_term_bell)(int term_id);

    // SSH 事件
    void (*on_ssh_client_connected)(const char* client_id, const char* ip);
    void (*on_ssh_client_disconnected)(const char* client_id);
    void (*on_ssh_session_opened)(const char* client_id, const char* session_id);

    // 剪贴板事件
    void (*on_clipboard)(const char* sid, ClipboardType t, const void* data, int len);

    // 文件传输事件
    void (*on_file_progress)(const char* task_id, int pct, int64_t sent);
    void (*on_file_completed)(const char* task_id);
    void (*on_file_error)(const char* task_id, int code, const char* msg);

    // 日志
    void (*on_log)(int level, const char* msg);
} ViewerCallbacks;
```

---

## 错误码规范

| 错误码范围 | 含义 | 示例 |
|-----------|------|------|
| 0 | 成功 | - |
| -1xxx | 配置错误 | -1001: 参数为 NULL/无效 |
| -2xxx | 网络错误 | -2001: 房间不存在 |
| -3xxx | 编解码错误 | - |
| -4xxx | 渲染错误 | - |
| -5xxx | 认证错误 | -5001: PIN 无效 |
| -9xxx | 内部错误 | -9999: 功能未实现 |

---

## 线程模型

| 线程 | 职责 |
|------|------|
| Network (1) | WebRTC 网络 I/O（libdatachannel 内部线程） |
| Decode (per-stream) | FFmpeg 硬件解码（每个视频流一个线程） |
| Render (per-view) | 平台渲染（每个视图一个线程） |
| SSH IO (per-session) | SSH 会话 I/O |
| Term Render (per-term) | 终端渲染 |
| File pool (1) | 文件传输线程池 |
| Callback (1) | 回调通知线程（确保线程安全） |

---

## 内部架构

```
Viewer Core C API 表层 (viewer_core.cpp)
├── SessionManager (单例)
│   └── SessionImpl (per session)
│       ├── WebRTCTransport (libdatachannel PeerConnection)
│       ├── DataChannelManager (5 通道管理)
│       ├── ViewInstance[]
│       │   ├── FFmpegDecoder (H.265/H.264 硬件解码)
│       │   └── PlatformRenderer (平台渲染)
│       ├── TermInstance[]
│       │   └── TermEmulator (ANSI/XTerm 解析 + 回滚缓冲)
│       ├── ClipboardManager (剪贴板同步)
│       ├── FileTransfer (分块文件传输)
│       └── SshClient (libssh2 非阻塞 SSH)
├── CallbackBridge (单例, 回调存储)
├── Logger (单例)
└── InternalConfig (配置解析)
```
