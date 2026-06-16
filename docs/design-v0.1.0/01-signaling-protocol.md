# 01 - 信令协议 (Signaling Protocol)

## 概述

信令服务器通过 WebSocket 协议 (`/ws` 路径) 提供服务。它是整个系统的连接中枢，负责设备注册、房间管理以及 WebRTC SDP/ICE 信令消息的中继转发。

## 连接信息

| 属性 | 值 |
|------|-----|
| 协议 | WebSocket (RFC 6455) |
| 路径 | `/ws` |
| 默认端口 | `3000` |
| 消息格式 | JSON |
| 心跳间隔 | 30 秒 (服务端 Ping) |

## 消息信封格式

所有消息使用统一的 JSON 信封：

```json
{
  "type": "<message_type>",
  "seq": <number>,
  "payload": { ... }
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `type` | string | 是 | 消息类型标识 |
| `seq` | number | 否 | 请求序列号，用于关联请求与响应 |
| `payload` | object | 是 | 消息载荷 |

---

## 1. 客户端 → 服务器 消息

### 1.1 register — 设备注册

设备上线后发送此消息向信令服务器注册。

```json
{
  "type": "register",
  "payload": {
    "device_id": "win-agent-001"
  }
}
```

| payload 字段 | 类型 | 必填 | 说明 |
|-------------|------|------|------|
| `device_id` | string | 是 | 设备唯一标识符 |

服务器响应：见 [2.1 registered](#21-registered--注册确认)。

---

### 1.2 create_room — 创建房间

被控端设备创建一个连接房间，等待控制端加入。

```json
{
  "type": "create_room",
  "seq": 1,
  "payload": {
    "pin": "1234"
  }
}
```

| payload 字段 | 类型 | 必填 | 说明 |
|-------------|------|------|------|
| `pin` | string | 否 | 4 位数字 PIN 码，用于房间访问控制。为空则不设 PIN。 |

**行为说明：**
- 如果该设备已有一个房间，旧房间会被自动移除。
- 房间 ID 为 UUIDv4 格式。

服务器响应：见 [2.2 room_created](#22-room_created--房间创建确认)。

---

### 1.3 join_room — 加入房间

控制端通过房间 ID 加入已有房间。

```json
{
  "type": "join_room",
  "seq": 2,
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "pin": "1234"
  }
}
```

| payload 字段 | 类型 | 必填 | 说明 |
|-------------|------|------|------|
| `room_id` | string | 是 | 要加入的房间 UUID |
| `pin` | string | 条件必填 | 如果房间创建时设置了 PIN，则必须提供，否则不填 |

**可能的错误响应：**

| code | message | 说明 |
|------|---------|------|
| -2001 | Room not found | 房间不存在 |
| -5001 | Invalid PIN | PIN 码不匹配 |

成功时，服务器会向房间双方发送 `peer_joined` 通知（见 [2.4](#24-peer_joined--对端加入通知)）。

---

### 1.4 leave_room — 离开房间

被控端关闭房间连接。

```json
{
  "type": "leave_room",
  "seq": 3,
  "payload": {}
}
```

**行为说明：**
- 如果房间中有对端，服务器会向对端发送 `peer_left` 通知。
- 房间被从服务器移除。

---

### 1.5 sdp_offer / sdp_answer — SDP 交换

WebRTC 会话描述协议消息，由信令服务器透明中继到房间对端。

```json
{
  "type": "sdp_offer",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "sdp": "v=0\r\no=- ..."
  }
}
```

```json
{
  "type": "sdp_answer",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "sdp": "v=0\r\no=- ..."
  }
}
```

| payload 字段 | 类型 | 必填 | 说明 |
|-------------|------|------|------|
| `room_id` | string | 是 | 目标房间 UUID |
| `sdp` | string | 是 | SDP 文本内容 |

服务器中继时会在 payload 中增加 `from_device` 字段标识发送方。

---

### 1.6 ice_candidate — ICE 候选交换

```json
{
  "type": "ice_candidate",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "candidate": "candidate:1 1 UDP ...",
    "mid": "0"
  }
}
```

| payload 字段 | 类型 | 必填 | 说明 |
|-------------|------|------|------|
| `room_id` | string | 是 | 目标房间 UUID |
| `candidate` | string | 是 | ICE candidate 字符串 |
| `mid` | string | 是 | Media Stream 标识 |

---

### 1.7 request_turn — 请求 TURN 凭据

在 P2P 直连失败时，客户端请求 TURN 中继服务器凭据。

```json
{
  "type": "request_turn",
  "seq": 4,
  "payload": {}
}
```

服务器响应：见 [2.7 turn_credentials](#27-turn_credentials--turn-凭据响应)。

---

## 2. 服务器 → 客户端 消息

### 2.1 registered — 注册确认

```json
{
  "type": "registered",
  "payload": {
    "device_count": 5
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `device_count` | number | 当前在线设备总数 |

---

### 2.2 room_created — 房间创建确认

```json
{
  "type": "room_created",
  "seq": 1,
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "pin": "1234"
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `room_id` | string | 新创建的房间 UUID |
| `pin` | string\|null | 房间 PIN（如果设置），否则为 null |

---

### 2.3 room_left — 房间离开确认

```json
{
  "type": "room_left",
  "seq": 3,
  "payload": {}
}
```

---

### 2.4 peer_joined — 对端加入通知

此消息会被同时发送给房间的 host 和 guest 双方。

**发送给 Host（被控端）：**

```json
{
  "type": "peer_joined",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "peer_device_id": "viewer-001"
  }
}
```

**发送给 Guest（控制端）：**

```json
{
  "type": "peer_joined",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "peer_device_id": "win-agent-001"
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `room_id` | string | 房间 UUID |
| `peer_device_id` | string | 对端的设备 ID |

---

### 2.5 peer_left — 对端离开通知

```json
{
  "type": "peer_left",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "device_id": "viewer-001"
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `room_id` | string | 房间 UUID |
| `device_id` | string | 离开的设备 ID |

---

### 2.6 中继消息 — sdp_offer / sdp_answer / ice_candidate

服务器将消息原样转发给对端，并在 payload 中添加 `from_device` 字段：

```json
{
  "type": "sdp_offer",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "sdp": "v=0\r\no=- ...",
    "from_device": "win-agent-001"
  }
}
```

```json
{
  "type": "ice_candidate",
  "payload": {
    "room_id": "550e8400-e29b-41d4-a716-446655440000",
    "candidate": "candidate:1 1 UDP ...",
    "mid": "0",
    "from_device": "viewer-001"
  }
}
```

---

### 2.7 turn_credentials — TURN 凭据响应

```json
{
  "type": "turn_credentials",
  "seq": 4,
  "payload": {
    "username": "crc",
    "password": "crc-turn-secret",
    "urls": ["turn:localhost:3478"],
    "ttl": 3600
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `username` | string | TURN 用户名 |
| `password` | string | TURN 密码 |
| `urls` | string[] | TURN 服务器地址列表 |
| `ttl` | number | 凭据有效期（秒） |

---

### 2.8 error — 错误响应

```json
{
  "type": "error",
  "payload": {
    "code": -2001,
    "message": "Room not found"
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `code` | number | 错误码 (0=成功, 负数=错误) |
| `message` | string | 人类可读的错误描述 |

---

## 3. 连接生命周期

```
Client                          Server
  │                                │
  │──── TCP Connect ──────────────►│
  │──── HTTP Upgrade (WS) ────────►│
  │◄─── 101 Switching Protocols ───│
  │                                │
  │──── register ─────────────────►│
  │◄─── registered ────────────────│  ← 设备在线，等待连接
  │                                │
  │ ... [心跳 ping/pong 每 30s]     │
  │                                │
  │──── create_room ──────────────►│
  │◄─── room_created ──────────────│  ← 房间创建，等待对端
  │                                │
  │           (对端 join_room)       │
  │◄─── peer_joined ───────────────│  ← 通知双方对端已加入
  │                                │
  │──── sdp_offer ────────────────►│  ← 开始 WebRTC 握手
  │◄─── sdp_answer ────────────────│     (双向 SDP/ICE 交换)
  │──── ice_candidate ────────────►│
  │◄─── ice_candidate ─────────────│
  │       ... (多次 ICE) ...        │
  │                                │
  │ ═══ WebRTC P2P 连接建立 ═══════│  ← 直接 P2P 通信
  │                                │
  │──── leave_room ───────────────►│
  │◄─── room_left ─────────────────│  ← 房间关闭
  │──── TCP Close ────────────────►│
```

## 4. 超时与清理

| 机制 | 间隔/超时 | 行为 |
|------|----------|------|
| 心跳 Ping | 每 30 秒 | 服务器向所有客户端发送 WebSocket Ping |
| 心跳超时 | 连续 2 次无 Pong | 断开客户端连接 |
| 过期房间清理 | 每 5 分钟检查 | 删除超过 10 分钟无活动的房间 |
