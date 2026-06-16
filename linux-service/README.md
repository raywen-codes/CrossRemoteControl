# CRC Linux Viewer (Go)

纯 Go 实现的 CrossRemoteControl Linux 远程终端代理。

## 功能

- **Host 模式**: 作为被控端，将远程 WebRTC 终端连接桥接到本地 SSH 服务器 (localhost:22)
- **Guest 模式**: 作为控制端，通过 WebRTC 远程控制其他设备
- **控制接口**: Unix domain socket JSON-RPC 服务
- **守护进程**: systemd 集成，信号处理，PID 管理

## 依赖

- **运行时**: Linux 操作系统, systemd, OpenSSH server (sshd)
- **编译**: Go 1.23+ (零系统库依赖，全静态编译)

## 快速开始

```bash
# 构建
make build

# 配置
sudo mkdir -p /etc/crc-viewer /var/log/crc-viewer
sudo cp configs/config.example.json /etc/crc-viewer/config.json
# 编辑 /etc/crc-viewer/config.json:
#   - 设置 server_url (signaling server 地址)
#   - 设置 jwt_token (从 Web Console 获取)
#   - 确认 ssh_auth_method 和 ssh_key_path

# 前台运行 (调试用)
./output/Linux/crc-viewerd run --debug

# 安装为 systemd 服务
make install
sudo systemctl enable --now crc-viewerd

# 查看状态
./output/Linux/crc-viewerd status
```

## 命令行

| 命令 | 说明 |
|------|------|
| `crc-viewerd run [--debug]` | 启动守护进程 (前台运行) |
| `crc-viewerd stop` | 停止守护进程 |
| `crc-viewerd status` | 查看运行状态 |
| `crc-viewerd connect <peer_id> [pin]` | 作为 Guest 连接到远端设备 |

## Control Socket API

通过 Unix domain socket (`/var/run/crc-viewer.sock`) 发送 JSON-RPC 命令:

```bash
# 查看状态
echo '{"method":"status","id":1}' | nc -U /var/run/crc-viewer.sock

# 列出会话
echo '{"method":"list_sessions","id":2}' | nc -U /var/run/crc-viewer.sock

# 连接 (Guest 模式)
echo '{"method":"connect","params":{"peer_id":"123456789","pin":"1234"},"id":3}' \
  | nc -U /var/run/crc-viewer.sock

# 断开
echo '{"method":"disconnect","params":{},"id":4}' | nc -U /var/run/crc-viewer.sock
```

## 与 Windows Agent 互操作

Go linux-service (Host) 与 C++ Desktop Client (Guest) 之间的通信:

1. 双方连接同一 signaling server (WebSocket `/ws`)
2. Go Host 注册设备 → 创建房间 → 等待 peer
3. Windows Guest 加入房间 (通过 PIN 验证)
4. WebRTC PeerConnection 建立 (pion ↔ libdatachannel)
5. 4 个协商式 DataChannel (ID 0-3) 自动建立:
   - ID=0 `video` — 占位 (Linux 无视频)
   - ID=1 `control` — 预留
   - ID=2 `file` — 文件传输
   - ID=3 `shell` — **终端 I/O** ← 核心通道
6. Shell DataChannel 使用 3 字节头帧协议:
   - `0x00` + len(2B) + payload — 终端数据
   - `0x01` + len(2B) + JSON — 窗口大小变更
7. SSH 代理桥接: shell DC ↔ localhost:22 sshd PTY

## 架构

```
cmd/crc-viewerd/main.go        # CLI 入口
internal/
  config/config.go             # JSON 配置管理
  deviceid/deviceid.go         # 设备 ID 生成 (SHA-256 + 9位数字)
  signaling/client.go          # WebSocket 信令客户端
  signaling/protocol.go        # 协议消息类型定义
  webrtc/transport.go          # pion PeerConnection 封装
  webrtc/channels.go           # DataChannel 管理器 (ID 0-3)
  webrtc/frame.go              # Shell DC 帧协议
  sshproxy/proxy.go            # SSH → DataChannel 桥接代理
  session/session.go           # 会话生命周期管理
  control/socket.go            # Unix socket JSON-RPC 服务器
  daemon/daemon.go             # 守护进程管理
  logger/logger.go             # slog 日志初始化
configs/config.example.json     # 配置文件示例
systemd/crc-viewerd.service    # systemd unit 文件
Makefile                        # 构建/测试/安装脚本
```

## 技术栈

| 组件 | 技术 |
|------|------|
| WebRTC | pion/webrtc v4 (纯 Go) |
| 信令 | gorilla/websocket |
| SSH 客户端 | golang.org/x/crypto/ssh |
| 终端 | golang.org/x/term |
| 日志 | log/slog (标准库, Go 1.21+) |
| 守护进程 | systemd + PID file + signal handling |
