# 02 - REST API

## 概述

信令服务器同时提供 REST API，供 Web Console 和第三方管理工具使用。所有接口返回 JSON 格式数据。

## 基本信息

| 属性 | 值 |
|------|-----|
| 默认端口 | `3000` |
| 数据格式 | JSON |
| 认证方式 | JWT Bearer Token |
| 频率限制 | 每 IP 每分钟 100 次请求 |
| 安全头 | Helmet (CSP 例外) |
| CORS | 已启用 |

---

## 1. 认证

### 1.1 登录

```
POST /api/auth/login
```

无需认证。

**请求体：**
```json
{
  "username": "admin",
  "password": "admin123"
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `username` | string | 是 | 用户名 |
| `password` | string | 是 | 密码 |

**成功响应 (200)：**
```json
{
  "user": {
    "id": 1,
    "username": "admin",
    "role": "admin"
  },
  "token": "eyJhbGciOiJIUzI1NiIs..."
}
```

**错误响应：**

| 状态码 | 响应体 | 说明 |
|--------|--------|------|
| 400 | `{"error":"Username and password required"}` | 缺少必要参数 |
| 401 | `{"error":"Invalid credentials"}` | 用户名或密码错误 |

**JWT 负载结构：**
```json
{
  "id": 1,
  "username": "admin",
  "role": "admin",
  "iat": 1717000000,
  "exp": 1717086400
}
```

- JWT 有效期：24 小时
- 签名算法：HS256
- 默认密钥：`crc-dev-secret-change-in-production`（可通过 `JWT_SECRET` 环境变量覆盖）

### 1.2 刷新令牌

```
POST /api/auth/refresh
Authorization: Bearer <token>
```

无需请求体。

**成功响应 (200)：**
```json
{
  "token": "eyJhbGciOiJIUzI1NiIs..."
}
```

---

## 2. 设备管理

> 所有以下接口需要 `Authorization: Bearer <token>` 头。

### 2.1 获取设备列表

```
GET /api/devices
```

**查询参数：** 无

**成功响应 (200)：**
```json
[
  {
    "id": 1,
    "device_id": "win-agent-001",
    "name": "办公室 PC",
    "platform": "windows",
    "hostname": "DESKTOP-ABC123",
    "agent_version": "1.0.0",
    "owner_user_id": 1,
    "online_status": 1,
    "last_online_at": "2026-05-31 10:00:00",
    "ssh_port": 22,
    "created_at": "2026-05-01 08:00:00"
  }
]
```

### 2.2 获取单个设备

```
GET /api/devices/:id
```

`:id` 为 `device_id` 字符串（非数据库自增 ID）。

**成功响应 (200)：** 同列表中的单个设备对象。

**错误响应：**

| 状态码 | 说明 |
|--------|------|
| 404 | 设备不存在 |

### 2.3 创建设备

```
POST /api/devices
```

**请求体：**
```json
{
  "device_id": "win-agent-001",
  "name": "办公室 PC",
  "platform": "windows",
  "hostname": "DESKTOP-ABC123",
  "agent_version": "1.0.0"
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `device_id` | string | 是 | 设备唯一标识 |
| `name` | string | 是 | 设备名称 |
| `platform` | string | 是 | 平台 (windows/linux) |
| `hostname` | string | 否 | 主机名 |
| `agent_version` | string | 否 | Agent 版本号 |

**成功响应 (201)：**
```json
{
  "id": 1
}
```

**错误响应：**

| 状态码 | 说明 |
|--------|------|
| 400 | 缺少必要参数 |
| 409 | 设备 ID 已存在 |

### 2.4 删除设备

```
DELETE /api/devices/:id
```

需要 admin 角色。

**成功响应 (200)：**
```json
{
  "success": true
}
```

---

## 3. 连接管理

### 3.1 创建连接记录

```
POST /api/connections
```

**请求体：**
```json
{
  "from_device_id": "viewer-001",
  "to_device_id": "win-agent-001",
  "connect_type": "remote_desktop"
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `from_device_id` | string | 是 | 发起方设备 ID |
| `to_device_id` | string | 是 | 目标设备 ID |
| `connect_type` | string | 是 | 连接类型 (如 `remote_desktop`, `ssh_terminal`) |

**成功响应 (201)：**
```json
{
  "connection_id": 42
}
```

**副作用：** 自动在 `audit_sessions` 表创建审计记录。

---

### 3.2 获取活跃会话

```
GET /api/sessions
```

返回所有 `status = 'connected'` 的连接记录。

**成功响应 (200)：**
```json
[
  {
    "id": 42,
    "from_device_id": "viewer-001",
    "to_device_id": "win-agent-001",
    "connect_type": "remote_desktop",
    "status": "connected",
    "start_time": "2026-05-31 10:00:00",
    "end_time": null,
    "via_relay": 0,
    "relay_bytes_sent": 0,
    "relay_bytes_recv": 0
  }
]
```

---

## 4. 审计

### 4.1 连接审计

```
GET /api/audit/connections?limit=50&offset=0
```

**查询参数：**

| 参数 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `limit` | number | 50 | 返回记录数 |
| `offset` | number | 0 | 偏移量（分页） |

**成功响应 (200)：**
```json
{
  "records": [
    {
      "id": 1,
      "connection_id": 42,
      "user_id": 1,
      "action": "connect",
      "detail_json": "{\"from_device_id\":\"viewer-001\",\"to_device_id\":\"win-agent-001\",\"connect_type\":\"remote_desktop\"}",
      "created_at": "2026-05-31 10:00:00",
      "username": "admin"
    }
  ],
  "total": 150
}
```

### 4.2 文件传输审计

```
GET /api/audit/files?limit=50&offset=0
```

**查询参数：** 同 4.1。

**成功响应 (200)：**
```json
{
  "records": [
    {
      "id": 1,
      "connection_id": 42,
      "from_device": "viewer-001",
      "to_device": "win-agent-001",
      "file_path": "/home/user/document.pdf",
      "file_size": 1048576,
      "transferred_size": 524288,
      "status": "transferring",
      "created_at": "2026-05-31 10:05:00"
    }
  ],
  "total": 30
}
```

---

## 5. 用户管理

> 所有用户管理接口需要 `admin` 角色。

### 5.1 获取用户列表

```
GET /api/users
```

**成功响应 (200)：**
```json
[
  {
    "id": 1,
    "username": "admin",
    "role": "admin",
    "created_at": "2026-05-01 00:00:00"
  }
]
```

### 5.2 创建用户

```
POST /api/users
```

**请求体：**
```json
{
  "username": "operator1",
  "password": "secure-password",
  "role": "operator"
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `username` | string | 是 | 用户名 |
| `password` | string | 是 | 密码 |
| `role` | string | 否 | 角色，默认 `viewer` |

**有效角色：** `admin`, `operator`, `viewer`

**成功响应 (201)：**
```json
{
  "id": 2,
  "username": "operator1",
  "role": "operator"
}
```

### 5.3 更新用户角色

```
PUT /api/users/:id
```

**请求体：**
```json
{
  "role": "admin"
}
```

### 5.4 删除用户

```
DELETE /api/users/:id
```

- 不允许删除 ID=1 的默认管理员。
- 返回 403 如果尝试删除默认管理员。

---

## 6. 数据库模式

### 6.1 表结构

**users 表：**

| 列 | 类型 | 约束 |
|----|------|------|
| id | INTEGER | PRIMARY KEY AUTOINCREMENT |
| username | TEXT | UNIQUE NOT NULL |
| password_hash | TEXT | NOT NULL |
| role | TEXT | NOT NULL DEFAULT 'viewer' |
| created_at | DATETIME | DEFAULT CURRENT_TIMESTAMP |
| updated_at | DATETIME | DEFAULT CURRENT_TIMESTAMP |

**devices 表：**

| 列 | 类型 | 约束 |
|----|------|------|
| id | INTEGER | PRIMARY KEY AUTOINCREMENT |
| device_id | TEXT | UNIQUE NOT NULL |
| name | TEXT | NOT NULL |
| platform | TEXT | NOT NULL |
| hostname | TEXT | |
| agent_version | TEXT | |
| owner_user_id | INTEGER | REFERENCES users(id) |
| online_status | INTEGER | DEFAULT 0 |
| last_online_at | DATETIME | |
| ssh_port | INTEGER | DEFAULT 22 |
| created_at | DATETIME | DEFAULT CURRENT_TIMESTAMP |

**connections 表：**

| 列 | 类型 | 约束 |
|----|------|------|
| id | INTEGER | PRIMARY KEY AUTOINCREMENT |
| from_device_id | TEXT | NOT NULL |
| to_device_id | TEXT | NOT NULL |
| connect_type | TEXT | NOT NULL |
| status | TEXT | NOT NULL DEFAULT 'requested' |
| start_time | DATETIME | DEFAULT CURRENT_TIMESTAMP |
| end_time | DATETIME | |
| via_relay | INTEGER | DEFAULT 0 |
| relay_bytes_sent | INTEGER | DEFAULT 0 |
| relay_bytes_recv | INTEGER | DEFAULT 0 |

**audit_sessions 表：**

| 列 | 类型 | 约束 |
|----|------|------|
| id | INTEGER | PRIMARY KEY AUTOINCREMENT |
| connection_id | INTEGER | REFERENCES connections(id) |
| user_id | INTEGER | REFERENCES users(id) |
| action | TEXT | NOT NULL |
| detail_json | TEXT | |
| created_at | DATETIME | DEFAULT CURRENT_TIMESTAMP |

**file_transfers 表：**

| 列 | 类型 | 约束 |
|----|------|------|
| id | INTEGER | PRIMARY KEY AUTOINCREMENT |
| connection_id | INTEGER | REFERENCES connections(id) |
| from_device | TEXT | NOT NULL |
| to_device | TEXT | NOT NULL |
| file_path | TEXT | NOT NULL |
| file_size | INTEGER | DEFAULT 0 |
| transferred_size | INTEGER | DEFAULT 0 |
| status | TEXT | NOT NULL DEFAULT 'pending' |
| created_at | DATETIME | DEFAULT CURRENT_TIMESTAMP |

### 6.2 默认管理员

| 用户名 | 密码 | 角色 |
|--------|------|------|
| `admin` | `admin123` | admin |

密码使用 bcrypt (10 rounds) 哈希存储。

---

## 7. 角色权限矩阵

| 操作 | admin | operator | viewer |
|------|-------|----------|--------|
| 登录 / 刷新令牌 | ✅ | ✅ | ✅ |
| 查看设备列表 | ✅ | ✅ | ✅ |
| 查看单个设备 | ✅ | ✅ | ✅ |
| 创建设备 | ✅ | ✅ | ✅ |
| 删除设备 | ✅ | ❌ | ❌ |
| 创建连接记录 | ✅ | ✅ | ✅ |
| 查看活跃会话 | ✅ | ✅ | ✅ |
| 查看审计记录 | ✅ | ✅ | ✅ |
| 查看用户列表 | ✅ | ❌ | ❌ |
| 创建/更新/删除用户 | ✅ | ❌ | ❌ |

---

## 8. 通用错误码

| 状态码 | 含义 |
|--------|------|
| 200 | 成功 |
| 201 | 创建成功 |
| 400 | 请求参数错误 |
| 401 | 未认证 / Token 无效 |
| 403 | 权限不足 |
| 404 | 资源不存在 |
| 409 | 资源冲突（如重复创建） |
| 429 | 频率限制 |
