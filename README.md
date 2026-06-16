# CrossRemoteControl

跨平台远程协作软件，支持 Windows、Linux、macOS，提供远程桌面、SSH 终端、文件传输等功能。

## 组件概览

| 组件 | 技术栈 | 平台 | 说明 |
|-----------|------|----------|-------------|
| **Core SDK** | C++17 + FFmpeg + WebRTC | 跨平台 | 核心 DLL/SO，提供远程桌面渲染、SSH 客户端/服务端、剪贴板同步、文件传输 |
| **Desktop Client** | C++17 + Qt6 | 跨平台 | 桌面客户端应用，支持控制端与被控端两种模式 |
| **Linux Service** | Go | Linux | systemd 守护进程，提供远程终端代理和 SSH 桥接 |
| **Signaling Server** | Node.js + Express | Linux | WebSocket 信令服务 + REST API + 设备管理 |
| **Web Console** | React + TypeScript + Ant Design | 浏览器 | 管理控制台，用户/设备/会话/审计管理 |
| **Coturn** | Coturn | Linux | STUN/TURN 服务器，提供 NAT 穿透和中继服务 |

## 前置要求

### Windows
- Visual Studio 2022（含 C++ 工具链）
- CMake 3.21+
- Qt 6.5+
- FFmpeg 开发库
- libdatachannel
- libssh2
- libvterm
- spdlog

### Linux
- GCC 9+ 或 Clang 14+
- CMake 3.21+
- FFmpeg（libavcodec, libavutil）
- libdatachannel
- libssh2
- libvterm
- spdlog
- yaml-cpp
- Go 1.23+
- Node.js 18+

### macOS
- Xcode Command Line Tools
- CMake 3.21+
- Qt 6.5+
- FFmpeg
- libdatachannel
- libssh2
- libvterm
- spdlog

## 项目结构

```
CrossRemoteControl/
├── CMakeLists.txt              # 顶层 CMake 构建文件
├── core-sdk/                   # 核心 SDK（C++17 动态库）
│   ├── include/                # 公开 API 头文件
│   ├── src/                    # SDK 源码
│   │   ├── core/               # 回调桥接、错误码定义
│   │   ├── session/            # 会话管理
│   │   ├── ssh/                # SSH 客户端实现
│   │   └── transport/          # WebRTC 传输层与 DataChannel 管理
│   └── CMakeLists.txt
├── desktop-client/             # 桌面客户端（C++17 + Qt6）
│   ├── common/                 # 公共模块（配置、HTTP 客户端、加密存储）
│   ├── controlled/             # 被控端模块（屏幕捕获、视频编码、输入注入）
│   ├── terminal/               # 终端仿真器
│   ├── ui/                     # UI 组件（主窗口、登录、远程会话面板等）
│   ├── video/                  # 视频渲染
│   ├── resources/              # 资源文件
│   └── CMakeLists.txt
├── linux-service/              # Linux 守护进程（Go）
│   ├── cmd/crcd/               # CLI 入口
│   ├── internal/               # 内部包
│   │   ├── auth/               # 登录认证
│   │   ├── config/             # JSON 配置管理
│   │   ├── control/            # Unix Socket JSON-RPC 服务
│   │   ├── daemon/             # 守护进程管理
│   │   ├── deviceid/           # 设备 ID 生成
│   │   ├── logger/             # 日志初始化（slog）
│   │   ├── session/            # 会话生命周期
│   │   ├── signaling/          # WebSocket 信令客户端
│   │   ├── sshproxy/           # SSH → DataChannel 桥接代理
│   │   └── webrtc/             # pion WebRTC 传输与 DataChannel
│   ├── configs/                # 配置文件示例
│   ├── systemd/                # systemd unit 文件
│   └── Makefile
├── signaling-server/           # 信令服务器（Node.js）
│   ├── src/
│   │   ├── api/                # REST API 路由与中间件
│   │   ├── db/                 # SQLite 数据库与迁移
│   │   ├── services/           # 业务服务（认证、配置管理）
│   │   └── ws/                 # WebSocket 设备注册与会话管理
│   ├── tests/                  # 单元测试与集成测试
│   └── vitest.config.mjs
├── web-console/                # Web 管理端（React + TypeScript）
│   ├── src/
│   │   ├── api/                # API 客户端
│   │   ├── components/         # 公共组件
│   │   ├── pages/              # 页面（仪表盘、设备、用户、会话、审计、日志）
│   │   ├── stores/             # 状态管理
│   │   └── types/              # TypeScript 类型定义
│   ├── nginx.conf              # Nginx 静态服务 + API 代理
│   └── vite.config.ts
├── coturn/                     # Coturn TURN/STUN 配置
│   ├── docker-entrypoint.sh    # 容器启动脚本
│   └── turnserver.conf.template # TURN 服务器配置模板
├── deps/                       # 预编译依赖
│   ├── ffmpeg/
│   ├── datachannel/
│   ├── libssh2/
│   ├── libvterm/
│   └── spdlog/
├── docs/                       # 文档
│   └── design-v0.1.0/          # v0.1.0 设计文档
├── licenses/                   # 第三方许可证文件
├── scripts/                    # 开发辅助脚本
├── docker-compose.yml          # Docker 编排文件
├── .env.example                # 环境变量配置模板
├── .gitignore
├── CMakeLists.txt
├── LICENSE
└── NOTICE
```

## 构建

### 前置准备

确保已安装 CMake 3.21+ 和对应平台的 C++ 编译器。将预编译依赖放入 `deps/` 目录，或修改 `deps/deps.cmake` 中的路径。

### Windows

```batch
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64
cmake --build . --config Release
```

### Linux

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j$(nproc)
```

### Linux Service（Go）

```bash
cd linux-service
make build
```

### Signaling Server

```bash
cd signaling-server
npm install
npm start            # 生产模式
npm run dev          # 开发模式（热重载）
npm test             # 运行测试
```

### Web Console

```bash
cd web-console
npm install
npm run build        # 生产构建
npm run dev          # 开发模式（热重载）
```

## 快速开始

### 1. 配置环境变量

```bash
cp .env.example .env
# 编辑 .env 文件，修改默认密码和密钥
```

### 2. 使用 Docker Compose 启动服务

```bash
docker compose up -d
```

这将启动三个容器：
- **crc-server** — 信令服务器（端口 3000）
- **crc-web** — Web 管理端（端口 8080）
- **crc-coturn** — STUN/TURN 服务器（端口 3478）

### 3. 访问服务

- Web 管理端：`http://localhost:8080`
- 信令服务器 API：`http://localhost:3000/api/health`
- 默认管理员账号：`admin` / `change-me`（请务必修改）

### 4. 启动桌面客户端

```bash
./output/Release/crc_agent.exe    # Windows
./output/crc_agent                # Linux
```

### 5. 启动 Linux 服务（可选）

```bash
cd linux-service
make build
sudo make install
sudo systemctl enable --now crc-viewerd
```

## 架构

```
                    ┌─────────────────────────────────────┐
                    │          Coturn (STUN/TURN)          │
                    │           端口: 3478                 │
                    └──────────┬──────────────────────────┘
                               │ NAT 穿透 / 中继
                               │
     ┌─────────────────────────┼─────────────────────────┐
     │                         │                         │
     ▼                         ▼                         ▼
┌─────────┐           ┌───────────────┐          ┌──────────────┐
│ Desktop │           │  Linux Service │          │  Desktop     │
│ Client  │           │  (Go 守护进程)  │          │  Client      │
│(控制端) │           │   (被控端)      │          │  (被控端)     │
└────┬────┘           └───────┬───────┘          └──────┬───────┘
     │                        │                         │
     │  WebSocket + REST      │  WebSocket              │  WebSocket
     │                        │                         │
     ▼                        ▼                         ▼
┌──────────────────────────────────────────────────────────────┐
│                   Signaling Server (Node.js)                  │
│                   端口: 3000                                   │
│  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌─────────────┐  │
│  │ REST API │  │ WebSocket│  │ 认证服务 │  │ 设备注册表  │  │
│  │ 路由     │  │ 信令中继 │  │ (JWT)    │  │             │  │
│  └──────────┘  └──────────┘  └──────────┘  └─────────────┘  │
└──────────────────────────┬───────────────────────────────────┘
                           │ REST API
                           ▼
┌──────────────────────────────────────────────────────────────┐
│                  Web Console (React SPA)                       │
│                  端口: 8080 (Nginx)                            │
│  仪表盘 │ 设备管理 │ 用户管理 │ 会话监控 │ 审计日志            │
└──────────────────────────────────────────────────────────────┘
```

## 环境变量

参见 [.env.example](.env.example) 获取完整配置模板。

| 变量 | 默认值 | 说明 |
|--------|---------|-------------|
| `ADMIN_USER` | `admin` | 管理员用户名 |
| `ADMIN_PASS` | `change-me` | 管理员密码（首次启动自动创建） |
| `SERVER_PORT` | `3000` | 信令服务器端口 |
| `DB_PATH` | `/app/data/crc.db` | SQLite 数据库路径 |
| `JWT_SECRET` | — | JWT 签名密钥（生产环境务必更换） |
| `TURN_PORT` | `3478` | STUN/TURN 服务端口 |
| `TURN_AUTH_SECRET` | — | TURN HMAC-SHA1 认证密钥 |
| `TURN_EXTERNAL_IP` | `127.0.0.1` | TURN 服务器公网 IP |
| `TURN_RELAY_MIN` | `49160` | TURN 中继端口范围起始 |
| `TURN_RELAY_MAX` | `49199` | TURN 中继端口范围结束 |
| `WEB_PORT` | `8080` | Web 管理端端口 |

## 部署

使用 Docker Compose 一键部署全部服务：

```bash
# 1. 配置环境
cp .env.example .env
# 编辑 .env，修改密码、密钥和公网 IP

# 2. 启动所有服务
docker compose up -d

# 3. 查看服务状态
docker compose ps

# 4. 查看日志
docker compose logs -f
```

## 许可证

本项目原创代码（`core-sdk/`、`desktop-client/`、`linux-service/`、`signaling-server/`、`web-console/`）采用 MIT 许可证 — 详见 [LICENSE](LICENSE)。

第三方依赖的许可证信息：

| 依赖 | 许可证 | 说明 |
|-----------|---------|--------|
| FFmpeg 8.0.1 | LGPL-2.1+ | [NOTICE](NOTICE), [licenses/LGPL-2.1.txt](licenses/LGPL-2.1.txt) |
| Qt 6 | LGPL-3.0 | [NOTICE](NOTICE), [licenses/LGPL-3.0.txt](licenses/LGPL-3.0.txt) |
| libdatachannel | MPL 2.0 | [NOTICE](NOTICE), [licenses/MPL-2.0.txt](licenses/MPL-2.0.txt) |
| libssh2 | BSD-3-Clause | [NOTICE](NOTICE), [licenses/BSD-3-Clause.txt](licenses/BSD-3-Clause.txt) |
| libvterm | MIT | [NOTICE](NOTICE), [licenses/MIT.txt](licenses/MIT.txt) |
| spdlog | MIT | [NOTICE](NOTICE), [licenses/MIT.txt](licenses/MIT.txt) |

有关完整的版权声明和 LGPL 合规信息，请参阅 [NOTICE](NOTICE)。
