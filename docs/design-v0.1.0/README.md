# CrossRemoteControl 接口文档

## 系统架构概览

```
┌─────────────────────┐     REST API (JWT)     ┌──────────────────────┐
│   Web Console       │ ◄────────────────────► │   Signaling Server   │
│   (React SPA)       │                        │   (Node.js)          │
└──────────┬──────────┘                        │                      │
           │                                   │  WebSocket /ws       │
           │                                   │  ┌────────────────┐  │
           │                                   │  │ Device Registry│  │
           │                                   │  │ Room Manager   │  │
           │                                   │  │ SDP/ICE Relay  │  │
           │                                   │  └────────────────┘  │
           │                                   └──┬──────────────┬────┘
           │                                      │              │
           │                         WebSocket    │              │ WebSocket
           │                         Signaling    │              │ Signaling
           │                                      ▼              ▼
           │                              ┌─────────────┐ ┌──────────────┐
           │                              │ Windows     │ │ Linux Viewer │
           │                              │ Agent (Qt6) │ │ Service      │
           │                              │             │ │ (systemd)    │
           │                              │ Controlled  │ │              │
           │                              │ Session     │ │              │
           │                              └──────┬──────┘ └──────┬───────┘
           │                                     │               │
           │                                     │  WebRTC P2P   │
           │                                     │  (PeerConn)   │
           │                                     │               │
           │                                     ▼               ▼
           │                              ┌──────────────────────────────┐
           └──────────────────────────────│     Viewer Core DLL/SO       │
                                          │  ┌────────────────────────┐  │
                                          │  │ SessionImpl            │  │
                                          │  │ ├─ WebRTCTransport     │  │
                                          │  │ ├─ DataChannelManager  │  │
                                          │  │ ├─ FFmpegDecoder       │  │
                                          │  │ ├─ TermEmulator        │  │
                                          │  │ ├─ ClipboardManager    │  │
                                          │  │ └─ FileTransfer        │  │
                                          │  └────────────────────────┘  │
                                          └──────────────────────────────┘
```

## 文档索引

| 文档 | 描述 | 适用方 |
|------|------|--------|
| [01 - 信令协议](01-signaling-protocol.md) | WebSocket 信令协议：设备注册、房间管理、SDP/ICE 中继 | Agent, Viewer Service, 第三方客户端 |
| [02 - REST API](02-rest-api.md) | HTTP REST API：认证、设备管理、连接管理、审计 | Web Console, 第三方管理工具 |
| [03 - WebRTC DataChannel 协议](03-webrtc-data-channel-protocol.md) | P2P DataChannel 二进制协议：视频、控制、文件、终端 | Agent, Viewer Core |
| [04 - Viewer Core C API](04-viewer-core-c-api.md) | DLL/SO 导出 C API：连接、视图、终端、输入、剪贴板、文件 | Agent (Windows), Viewer Service (Linux) |
| [05 - Linux Viewer Unix Socket 协议](05-linux-viewer-unix-socket-protocol.md) | Unix Domain Socket JSON-RPC 协议 | 外部控制器 → Linux Viewer Service |

## 完整连接流程

```
阶段 1: 设备上线
───────────────
  Agent ──WebSocket──► Server: register {device_id, platform, ...}
  Agent ◄──WebSocket── Server: registered {device_count}

阶段 2: 创建房间
───────────────
  Agent ──WebSocket──► Server: create_room {pin?}
  Agent ◄──WebSocket── Server: room_created {room_id, pin}

阶段 3: 查看方加入
───────────────
  Viewer ──WebSocket──► Server: join_room {room_id, pin?}
  Agent  ◄──WebSocket── Server: peer_joined {room_id, peer_device_id}
  Viewer ◄──WebSocket── Server: peer_joined {room_id, peer_device_id}

阶段 4: WebRTC 握手 (P2P)
───────────────
  Agent  ──WebSocket──► Server ──WebSocket──► Viewer: sdp_offer {sdp, room_id}
  Viewer ──WebSocket──► Server ──WebSocket──► Agent:  sdp_answer {sdp, room_id}
  Agent  ──WebSocket──► Server ──WebSocket──► Viewer: ice_candidate {candidate, mid, room_id}
  Viewer ──WebSocket──► Server ──WebSocket──► Agent:  ice_candidate {candidate, mid, room_id}
  ... (双向 ICE 交换直到连接建立)

阶段 5: DataChannel 通信
───────────────
  ┌─────────┐                                    ┌─────────┐
  │ Agent   │ ═══ video (unreliable/ordered) ═══►│ Viewer  │
  │ (被控)  │ ◄══ control (reliable/ordered) ════│ (控制)  │
  │         │ ◄══ file (reliable/ordered) ═══════│         │
  │         │ ═══ shell (reliable/ordered) ═════►│         │
  └─────────┘                                    └─────────┘
```

## 错误码规范

| 范围 | 含义 |
|------|------|
| 0 | 成功 |
| -1xxx | 配置错误 (如 -1001: 参数为空) |
| -2xxx | 网络错误 (如 -2001: 房间不存在) |
| -3xxx | 编解码错误 |
| -4xxx | 渲染错误 |
| -5xxx | 认证错误 (如 -5001: PIN 无效) |
| -9xxx | 内部错误 (如 -9999: 未实现) |

## 术语表

| 术语 | 说明 |
|------|------|
| Agent | 被控端程序 (Windows Qt6 应用) |
| Viewer / Controller | 控制端 (加载 Viewer Core DLL 的程序) |
| Signaling Server | 信令服务器 (Node.js + WebSocket) |
| Room | 一个 Agent 与一个 Viewer 之间的信令通道 |
| PeerConnection | WebRTC P2P 连接 |
| DataChannel | WebRTC 数据通道 (5 条复用) |
| Session | Viewer Core 中的一个连接会话 |
| TargetType | 目标类型: WINDOWS_DESKTOP 或 LINUX_SHELL |
