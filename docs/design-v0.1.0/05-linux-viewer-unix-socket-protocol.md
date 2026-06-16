# 05 - Linux Viewer Unix Socket 协议

## 概述

Linux Viewer Service 是一个 systemd 守护进程，通过 Unix Domain Socket 提供 JSON-RPC 风格的控制接口。它加载 Viewer Core SO 库，将远程连接能力暴露给本地控制器。

## 连接信息

| 属性 | 值 |
|------|-----|
| 协议 | Unix Domain Socket (AF_UNIX, SOCK_STREAM) |
| 路径 | `/var/run/crc-viewer.sock` |
| 格式 | JSON-RPC 风格（请求-响应，每个连接一个事务） |
| 最大消息 | 4096 字节 |
| 模型 | 一问一答（接受连接 → 读取请求 → 写回响应 → 关闭连接） |

---

## 协议格式

### 请求

```json
{
  "id": "req-001",
  "method": "connect",
  "params": {
    "server_url": "ws://example.com:3000",
    "peer_id": "win-agent-001",
    "credential": "password123"
  }
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `id` | string | 是 | 请求标识符，响应中回传 |
| `method` | string | 是 | 调用的方法名 |
| `params` | object | 是 | 方法参数（JSON 对象） |

### 响应（成功）

```json
{
  "id": "req-001",
  "result": {
    "session_id": "sess_1",
    "type": "WINDOWS_DESKTOP"
  },
  "error": null
}
```

### 响应（失败）

```json
{
  "id": "req-001",
  "result": null,
  "error": {
    "code": -1,
    "message": "Connection failed"
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `id` | string | 对应请求的 id |
| `result` | object\|null | 成功时的返回值 |
| `error` | object\|null | 失败时的错误信息 |

### 事件（推送）

```json
{
  "event": "connection_state_changed",
  "data": {
    "session_id": "sess_1",
    "state": "connected"
  }
}
```

> **注意：** 当前实现中，Unix Socket 为一问一答模型，不支持服务端主动推送。事件机制预留供未来扩展。

---

## 方法列表

### connect — 建立连接

创建到远程设备的连接。

**请求：**
```json
{
  "id": "1",
  "method": "connect",
  "params": {
    "server_url": "ws://signaling.example.com:3000",
    "peer_id": "win-agent-001",
    "credential": "password123"
  }
}
```

| 参数字段 | 类型 | 必填 | 说明 |
|---------|------|------|------|
| `server_url` | string | 是 | 信令服务器地址 |
| `peer_id` | string | 是 | 对端设备 ID |
| `credential` | string | 是 | 认证凭据 |

**成功响应：**
```json
{
  "id": "1",
  "result": {
    "session_id": "sess_1",
    "type": "WINDOWS_DESKTOP"
  }
}
```

| 返回字段 | 类型 | 说明 |
|---------|------|------|
| `session_id` | string | 新创建的会话 ID |
| `type` | string | 目标类型 (`WINDOWS_DESKTOP` 或 `LINUX_SHELL`) |

---

### disconnect — 断开连接

断开指定会话。

**请求：**
```json
{
  "id": "2",
  "method": "disconnect",
  "params": {
    "session_id": "sess_1"
  }
}
```

**成功响应：**
```json
{
  "id": "2",
  "result": {
    "result": "disconnected"
  }
}
```

---

### list_sessions — 列出会话

获取当前所有活跃会话。

**请求：**
```json
{
  "id": "3",
  "method": "list_sessions",
  "params": {}
}
```

**成功响应：**
```json
{
  "id": "3",
  "result": {
    "sessions": [
      {
        "session_id": "sess_1",
        "peer_id": "win-agent-001",
        "target_type": "WINDOWS_DESKTOP",
        "state": "connected",
        "created_at": "2026-05-31T10:00:00Z"
      }
    ]
  }
}
```

---

### ssh_status — SSH 服务器状态

查询内建 SSH 服务器状态。

**请求：**
```json
{
  "id": "4",
  "method": "ssh_status",
  "params": {}
}
```

**成功响应：**
```json
{
  "id": "4",
  "result": {
    "running": true,
    "port": 2222,
    "sessions": 2
  }
}
```

---

### file_send — 发送文件

发起文件发送任务。

**请求：**
```json
{
  "id": "5",
  "method": "file_send",
  "params": {
    "session_id": "sess_1",
    "local_paths": ["/home/user/document.pdf", "/home/user/image.png"],
    "remote_dir": "/tmp/received/"
  }
}
```

**成功响应：**
```json
{
  "id": "5",
  "result": {
    "task_id": "ft_1"
  }
}
```

通过 ViewerCore 的回调机制 (`on_file_progress`, `on_file_completed`, `on_file_error`) 获取传输进度。

---

### file_recv — 接收文件

请求从远端接收文件。

**请求：**
```json
{
  "id": "6",
  "method": "file_recv",
  "params": {
    "session_id": "sess_1",
    "remote_paths": ["C:\\Users\\admin\\document.pdf"],
    "local_dir": "/home/user/downloads/"
  }
}
```

**成功响应：**
```json
{
  "id": "6",
  "result": {
    "task_id": "ft_2"
  }
}
```

---

## 守护进程配置

### 默认配置

| 配置项 | 默认值 | 说明 |
|--------|--------|------|
| `log_path` | `/var/log/crc-viewer.log` | 日志文件路径 |
| `log_level` | 2 (INFO) | 日志级别 |
| `pid_file` | `/var/run/crc-viewer.pid` | PID 文件 |
| `socket_path` | `/var/run/crc-viewer.sock` | Unix Socket 路径 |
| `viewer_core_so` | `/usr/local/lib/libviewer_core.so` | Viewer Core SO 路径 |
| `enable_hardware_decode` | true | 启用硬件解码 |

### systemd 服务

```ini
# deploy/crc-viewer.service
[Unit]
Description=CRC Linux Viewer Service
After=network.target

[Service]
Type=forking
PIDFile=/var/run/crc-viewer.pid
ExecStart=/usr/local/bin/crc-viewerd --daemon
ExecStop=/usr/local/bin/crc-viewerd --stop
Restart=on-failure
RestartSec=10

[Install]
WantedBy=multi-user.target
```

### 命令行动作

```bash
# 启动守护进程
crc-viewerd --daemon

# 停止守护进程
crc-viewerd --stop

# 查询状态
crc-viewerd status

# 通过命令行直连（不通过 Unix Socket）
crc-viewerd connect <peer_id> <credential>
```

---

## DLL 加载流程

Linux Viewer Service 通过 `dlopen/dlsym` 动态加载 Viewer Core：

```
1. dlopen("/usr/local/lib/libviewer_core.so", RTLD_NOW)
2. dlsym(handle, "vc_init")
3. dlsym(handle, "vc_shutdown")
4. dlsym(handle, "vc_connect")
5. ... (解析所有 23 个 vc_* 函数)
6. 填充 VCApi 结构体
7. vc_init(&config) → 初始化日志和 ICE 配置
8. vc_register_callbacks(&callbacks) → 注册事件回调
9. Unix Socket 开始监听 → 等待控制命令
```

**VCApi 结构体（运行时函数指针表）：**
```cpp
struct VCApi {
    vc_init_fn init;
    vc_shutdown_fn shutdown;
    vc_get_version_fn get_version;
    vc_get_state_fn get_state;
    vc_connect_fn connect;
    vc_disconnect_fn disconnect;
    vc_get_connection_info_fn get_connection_info;
    vc_view_create_fn view_create;
    vc_view_destroy_fn view_destroy;
    vc_view_resize_fn view_resize;
    vc_view_set_quality_fn view_set_quality;
    vc_view_snapshot_fn view_snapshot;
    vc_view_switch_monitor_fn view_switch_monitor;
    vc_term_create_fn term_create;
    vc_term_destroy_fn term_destroy;
    vc_term_resize_fn term_resize;
    vc_term_write_fn term_write;
    vc_term_paste_fn term_paste;
    vc_term_get_selection_fn term_get_selection;
    vc_input_send_mouse_fn input_send_mouse;
    vc_input_send_keyboard_fn input_send_keyboard;
    vc_input_send_wheel_fn input_send_wheel;
    vc_ssh_server_start_fn ssh_server_start;
    vc_ssh_server_stop_fn ssh_server_stop;
    vc_ssh_server_get_state_fn ssh_server_get_state;
    vc_ssh_server_get_sessions_fn ssh_server_get_sessions;
    vc_clipboard_send_fn clipboard_send;
    vc_clipboard_pull_fn clipboard_pull;
    vc_file_send_fn file_send;
    vc_file_recv_fn file_recv;
    vc_file_cancel_fn file_cancel;
    vc_file_get_progress_fn file_get_progress;
    vc_register_callbacks_fn register_callbacks;
};
```

---

## 回调适配

Linux Viewer 通过 `CallbackAdaptor` 将 C 回调桥接到 C++ 环境：

```cpp
class CallbackAdaptor {
    void install(ViewerCallbacks& cb) {
        cb.on_connected     = [](const char* sid, TargetType t, const ConnectionInfo* i) { ... };
        cb.on_disconnected  = [](const char* sid, int reason) { ... };
        cb.on_error         = [](int code, const char* msg) { ... };
        cb.on_log           = [](int level, const char* msg) { ... };
    }
};
```

---

## 使用示例

### 从外部程序控制

```python
import socket
import json

def send_command(method, params):
    """向 Linux Viewer Service 发送控制命令"""
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.connect("/var/run/crc-viewer.sock")

    request = {
        "id": "py-001",
        "method": method,
        "params": params
    }

    sock.sendall(json.dumps(request).encode("utf-8"))

    response = b""
    while True:
        chunk = sock.recv(4096)
        if not chunk:
            break
        response += chunk
        if b"\n" in response:
            break

    sock.close()
    return json.loads(response.decode("utf-8").rstrip("\n"))

# 建立连接
result = send_command("connect", {
    "server_url": "ws://server:3000",
    "peer_id": "win-agent-001",
    "credential": "secret"
})
print(f"Session: {result['result']['session_id']}")

# 断开
send_command("disconnect", {"session_id": result['result']['session_id']})
```
