package daemon

import (
	"encoding/json"
	"fmt"
	"log/slog"
	"net"
	"os"
	"os/signal"
	"strconv"
	"sync"
	"syscall"
	"time"

	"github.com/crossremotecontrol/linux-viewer/internal/auth"
	"github.com/crossremotecontrol/linux-viewer/internal/config"
	"github.com/crossremotecontrol/linux-viewer/internal/control"
	"github.com/crossremotecontrol/linux-viewer/internal/deviceid"
	"github.com/crossremotecontrol/linux-viewer/internal/session"
	"github.com/crossremotecontrol/linux-viewer/internal/signaling"
	pion "github.com/pion/webrtc/v4"
)

// Daemon 管理整个 linux_viewer 生命周期
type Daemon struct {
	config   *config.Config
	deviceID string

	sigClient  *signaling.Client
	sessions   []*session.Session // 多 session 支持 (同一设备可有多个并发连接)
	sessionsMu sync.Mutex
	ctlServer  *control.Server
	tokenMgr   *auth.TokenManager
	iceServers []pion.ICEServer // 由信令服务器动态下发

	// 重连防重入
	reconnecting   bool
	reconnectingMu sync.Mutex
}

// Run 启动守护进程 (Host 模式)
func Run(cfg *config.Config) {
	if err := cfg.Validate(); err != nil {
		slog.Error("Invalid config", "err", err)
		os.Exit(1)
	}

	// 检查是否已有实例运行
	if pid, err := readPID(cfg.PidFile); err == nil {
		if processRunning(pid) {
			slog.Error("Daemon already running", "pid", pid)
			os.Exit(1)
		}
	}

	writePID(cfg.PidFile)

	d := &Daemon{config: cfg}
	if err := d.start(); err != nil {
		slog.Error("Failed to start daemon", "err", err)
		os.Exit(1)
	}

	// 等待信号
	ch := make(chan os.Signal, 1)
	signal.Notify(ch, syscall.SIGINT, syscall.SIGTERM, syscall.SIGHUP)
	sig := <-ch
	slog.Info("Received signal, shutting down", "signal", sig)

	d.stop()
	os.Remove(cfg.PidFile)
}

// Stop 停止已运行的守护进程
func Stop() {
	pidFile := "/var/run/crc.pid"
	pid, err := readPID(pidFile)
	if err != nil {
		fmt.Fprintf(os.Stderr, "Daemon not running (no PID file at %s)\n", pidFile)
		os.Exit(1)
	}

	process, err := os.FindProcess(pid)
	if err != nil {
		fmt.Fprintf(os.Stderr, "Process not found: %v\n", err)
		os.Exit(1)
	}

	if err := process.Signal(syscall.SIGTERM); err != nil {
		fmt.Fprintf(os.Stderr, "Failed to send SIGTERM: %v\n", err)
		os.Exit(1)
	}

	fmt.Println("Sent stop signal to daemon")
}

// Status 查询守护进程状态
func Status() {
	pidFile := "/var/run/crc.pid"
	pid, err := readPID(pidFile)
	if err != nil {
		fmt.Println("Daemon not running")
		return
	}
	if processRunning(pid) {
		fmt.Printf("Daemon running (PID: %d)\n", pid)
	} else {
		fmt.Println("Daemon not running (stale PID file)")
	}
}

// SendCommand 通过 control socket 发送命令
func SendCommand(method string, params map[string]string) {
	socketPath := "/var/run/crc.sock"
	conn, err := net.Dial("unix", socketPath)
	if err != nil {
		fmt.Fprintf(os.Stderr, "Failed to connect to daemon: %v\n", err)
		os.Exit(1)
	}
	defer conn.Close()

	req := map[string]interface{}{
		"method": method,
		"params": params,
		"id":     1,
	}
	data, _ := json.Marshal(req)
	data = append(data, '\n')
	conn.Write(data)

	buf := make([]byte, 4096)
	n, _ := conn.Read(buf)
	fmt.Println(string(buf[:n]))
}

func (d *Daemon) start() error {
	// 1. 生成设备 ID
	machineIDPath, err := deviceid.FindMachineID()
	if err != nil {
		return fmt.Errorf("find machine-id: %w", err)
	}
	deviceIDInt, err := deviceid.Generate(machineIDPath, false)
	if err != nil {
		return fmt.Errorf("generate device id: %w", err)
	}
	d.deviceID = strconv.Itoa(deviceIDInt)
	slog.Info("Device ID generated", "id", d.deviceID)

	// 2. 启动控制 Socket
	d.ctlServer = control.NewServer(d.config.SocketPath, d)
	if err := d.ctlServer.Start(); err != nil {
		return fmt.Errorf("start control server: %w", err)
	}

	// 3. 如果配置了用户名密码，初始化 TokenManager
	if d.config.Username != "" {
		d.tokenMgr = auth.NewTokenManager(
			d.config.ApiURL(),
			d.config.Username,
			d.config.Password,
		)
	}

	// 4. 注册设备到服务器 (HTTP API)
	if err := d.registerDevice(); err != nil {
		slog.Warn("Device registration failed, continuing anyway", "err", err)
	}

	// 5. 连接信令服务器 (自动处理登录)
	if err := d.connectSignaling(); err != nil {
		return fmt.Errorf("connect signaling: %w", err)
	}

	// 6. 启动连接统计定时上报 (每 5 秒)
	go d.statsReportLoop()

	return nil
}

// statsReportLoop 每 5 秒向信令服务器上报当前所有会话的中继状态和流量
func (d *Daemon) statsReportLoop() {
	ticker := time.NewTicker(5 * time.Second)
	defer ticker.Stop()

	for range ticker.C {
		if d.sigClient == nil || !d.sigClient.IsConnected() {
			continue
		}

		d.sessionsMu.Lock()
		// 复制一份 sessions 以避免在锁内调用 SendStats (可能阻塞)
		sessionsCopy := make([]*session.Session, len(d.sessions))
		copy(sessionsCopy, d.sessions)
		d.sessionsMu.Unlock()

		for _, sess := range sessionsCopy {
			if sess.State() != session.StateConnected {
				continue
			}
			peerID := sess.PeerID()
			if peerID == "" {
				continue
			}
			d.sigClient.SendStats(
				d.deviceID,
				peerID,
				sess.IsRelayDetected(),
				sess.BytesSent(),
				sess.BytesReceived(),
			)
		}
	}
}

// registerDevice 向服务器注册设备 (已存在则更新)
func (d *Daemon) registerDevice() error {
	if d.tokenMgr == nil && d.config.JWTToken == "" {
		return fmt.Errorf("no credentials for device registration")
	}

	jwt := d.config.JWTToken
	if d.tokenMgr != nil {
		token, err := d.tokenMgr.GetAccessToken()
		if err != nil {
			return err
		}
		jwt = token
	}

	hostname, _ := os.Hostname()
	info := auth.DeviceInfo{
		DeviceID:     d.deviceID,
		Name:         hostname,
		Platform:     "linux",
		Hostname:     hostname,
		AgentVersion: "1.0.0",
	}

	return auth.RegisterDevice(d.config.ApiURL(), jwt, info)
}

// connectSignaling 连接到信令服务器，自动获取 JWT
func (d *Daemon) connectSignaling() error {
	jwt := d.config.JWTToken

	// 如果有 TokenManager，通过用户名密码登录获取 JWT
	if d.tokenMgr != nil {
		token, err := d.tokenMgr.GetAccessToken()
		if err != nil {
			return fmt.Errorf("login: %w", err)
		}
		jwt = token
	}

	sigHandler := &signalEventHandler{daemon: d}
	slog.Info("Connecting signaling", "server_url", d.config.ServerURL, "device_id", d.deviceID)
	d.sigClient = signaling.NewClient(
		d.config.ServerURL,
		d.deviceID,
		jwt,
		sigHandler,
	)
	// 设置设备 PIN，服务端在 register 时自动创建 room
	d.sigClient.SetPin(d.config.DefaultPIN)
	if err := d.sigClient.Connect(); err != nil {
		return fmt.Errorf("connect: %w", err)
	}

	// 请求 TURN 凭据
	d.sigClient.RequestTurn()
	slog.Info("Signaling connected, TURN requested")
	return nil
}

// reconnectSignaling 断线/JWT 过期后重连
// 内置防重入保护，避免并发重连导致的状态混乱
func (d *Daemon) reconnectSignaling() {
	d.reconnectingMu.Lock()
	if d.reconnecting {
		d.reconnectingMu.Unlock()
		slog.Warn("Reconnection already in progress, skipping duplicate call")
		return
	}
	d.reconnecting = true
	d.reconnectingMu.Unlock()

	defer func() {
		d.reconnectingMu.Lock()
		d.reconnecting = false
		d.reconnectingMu.Unlock()
	}()

	slog.Info("Reconnecting signaling...")

	// 断开所有旧连接
	d.cleanupAllSessions()
	if d.sigClient != nil {
		d.sigClient.Disconnect()
	}

	// 标记旧 token 失效
	if d.tokenMgr != nil {
		d.tokenMgr.Invalidate()
	}

	// 重试连接，最多 3 次
	for i := 0; i < 3; i++ {
		if i > 0 {
			time.Sleep(2 * time.Second)
		}
		if err := d.connectSignaling(); err != nil {
			slog.Error("Reconnect failed", "attempt", i+1, "err", err)
			continue
		}
		slog.Info("Reconnected successfully")
		return
	}

	slog.Error("All reconnect attempts failed, exiting")
	os.Exit(42)
}

func (d *Daemon) stop() {
	slog.Info("Shutting down daemon...")

	d.cleanupAllSessions()

	if d.sigClient != nil {
		d.sigClient.Disconnect()
	}

	if d.ctlServer != nil {
		d.ctlServer.Stop()
	}

	slog.Info("Daemon stopped")
}

// cleanupAllSessions 清理所有 session
func (d *Daemon) cleanupAllSessions() {
	d.sessionsMu.Lock()
	defer d.sessionsMu.Unlock()

	for _, sess := range d.sessions {
		sess.Cleanup()
	}
	d.sessions = d.sessions[:0]
}

// pruneDisconnectedLocked 清理已断开/失败的 session (调用方须持有 sessionsMu)
func (d *Daemon) pruneDisconnectedLocked() {
	active := d.sessions[:0]
	for _, sess := range d.sessions {
		state := sess.State()
		if state == session.StateDisconnected || state == session.StateFailed {
			slog.Info("[session] Pruning disconnected session", "session_id", sess.ID(), "state", state.String())
			continue
		}
		active = append(active, sess)
	}
	d.sessions = active
}

// --- control.CommandHandler 实现 ---

// HandleConnect 处理 connect 命令
func (d *Daemon) HandleConnect(params map[string]interface{}) (interface{}, error) {
	peerID, _ := params["peer_id"].(string)
	if peerID == "" {
		return nil, fmt.Errorf("peer_id is required")
	}
	pin, _ := params["pin"].(string)

	sess := session.NewGuestSession(d.config, d.sigClient, d.iceServers)
	d.sessionsMu.Lock()
	d.sessions = append(d.sessions, sess)
	d.sessionsMu.Unlock()

	if err := sess.StartGuest(peerID, pin); err != nil {
		return nil, err
	}
	return map[string]string{"status": "connecting", "peer_id": peerID, "session_id": sess.ID()}, nil
}

// HandleDisconnect 处理 disconnect 命令
func (d *Daemon) HandleDisconnect(params map[string]interface{}) (interface{}, error) {
	d.cleanupAllSessions()
	return map[string]string{"status": "disconnected"}, nil
}

// HandleStatus 返回 daemon 状态
func (d *Daemon) HandleStatus(params map[string]interface{}) (interface{}, error) {
	d.sessionsMu.Lock()
	defer d.sessionsMu.Unlock()

	status := map[string]interface{}{
		"device_id":     d.deviceID,
		"connected":     d.sigClient.IsConnected(),
		"pid":           os.Getpid(),
		"session_count": len(d.sessions),
	}
	return status, nil
}

// HandleListSessions 列出活跃会话
func (d *Daemon) HandleListSessions(params map[string]interface{}) (interface{}, error) {
	d.sessionsMu.Lock()
	defer d.sessionsMu.Unlock()

	var sessionList []map[string]string
	for _, sess := range d.sessions {
		sessionList = append(sessionList, map[string]string{
			"id":    sess.ID(),
			"state": sess.State().String(),
		})
	}
	return map[string]interface{}{"sessions": sessionList}, nil
}

// --- 信令事件处理 ---

type signalEventHandler struct {
	daemon *Daemon
}

func (h *signalEventHandler) OnRegistered(count int) {
	slog.Info("Signaling: registered, room auto-created by server", "device_count", count)
	// room 由服务端在 register 时根据 PIN 自动创建，客户端无需显式创建
}

func (h *signalEventHandler) OnRoomCreated(roomID, pin string) {
	slog.Info("Signaling: room created (by server on register)", "room_id", roomID, "pin", pin)
}

func (h *signalEventHandler) OnPinUpdated(roomID string) {
	slog.Info("Signaling: room PIN updated", "room_id", roomID)
}

func (h *signalEventHandler) OnPeerJoined(roomID, peerID, username string) {
	slog.Info("Signaling: peer joined", "room", roomID, "peer", peerID, "user", username)

	h.daemon.sessionsMu.Lock()
	defer h.daemon.sessionsMu.Unlock()

	// Step 1: 关闭同 peer 的所有旧会话（无论什么状态）
	for _, sess := range h.daemon.sessions {
		if sess.PeerID() == peerID {
			slog.Info("[session] Cleaning up existing session for same peer",
				"session_id", sess.ID(), "peer", peerID)
			sess.Cleanup()
		}
	}

	// Step 2: 清理已断开的 session（从切片中移除）
	h.daemon.pruneDisconnectedLocked()

	// Step 3: 创建新 session
	targetSess := session.NewHostSession(h.daemon.config, h.daemon.sigClient, h.daemon.iceServers)
	h.daemon.sessions = append(h.daemon.sessions, targetSess)
	slog.Info("[session] Created new session for peer", "session_id", targetSess.ID(), "peer", peerID)

	targetSess.HandlePeerJoined(roomID, peerID, username)
}

func (h *signalEventHandler) OnPeerLeft(roomID, deviceID string) {
	slog.Info("Signaling: peer left", "room", roomID, "device", deviceID)

	h.daemon.sessionsMu.Lock()
	defer h.daemon.sessionsMu.Unlock()

	// 查找并清理匹配 peer 的 session
	for _, sess := range h.daemon.sessions {
		if sess.PeerID() == deviceID {
			slog.Info("[session] Peer left, cleaning up", "session_id", sess.ID(), "peer", deviceID)
			sess.Cleanup()
		}
	}
	// 清理已断开的 session
	h.daemon.pruneDisconnectedLocked()
}

func (h *signalEventHandler) OnSDPReceived(sdpType, sdp, fromDevice string) {
	h.daemon.sessionsMu.Lock()
	defer h.daemon.sessionsMu.Unlock()

	// 路由 SDP 到匹配的 session:
	//   - 优先匹配处于 RTCConnecting 状态的 (新连接)
	//   - 回退到按 peerID 匹配 (connected 状态的重协商)
	for _, sess := range h.daemon.sessions {
		if sess.PeerID() == fromDevice && sess.State() == session.StateRTCConnecting {
			sess.HandleSDP(sdpType, sdp, fromDevice)
			return
		}
	}
	// 回退: 任意匹配 peerID 的 session
	for _, sess := range h.daemon.sessions {
		if sess.PeerID() == fromDevice {
			sess.HandleSDP(sdpType, sdp, fromDevice)
			return
		}
	}
	slog.Warn("[daemon] OnSDPReceived: no matching session", "from", fromDevice, "type", sdpType)
}

func (h *signalEventHandler) OnICEReceived(candidate, mid, fromDevice string) {
	slog.Info("[daemon] OnICEReceived", "from", fromDevice, "cand_len", len(candidate), "mid", mid)

	h.daemon.sessionsMu.Lock()
	defer h.daemon.sessionsMu.Unlock()

	// 优先 RTCConnecting 状态, 只发送给第一个匹配的 session
	// (Cleanup 后旧 session 状态变为 Disconnected, 不会被错误路由)
	sent := false
	for _, sess := range h.daemon.sessions {
		if sess.PeerID() == fromDevice && sess.State() == session.StateRTCConnecting {
			sess.HandleICE(candidate, mid, fromDevice)
			sent = true
			break
		}
	}
	if !sent {
		// 回退: 任意匹配 peerID 的 session
		for _, sess := range h.daemon.sessions {
			if sess.PeerID() == fromDevice {
				sess.HandleICE(candidate, mid, fromDevice)
				break
			}
		}
	}
}

func (h *signalEventHandler) OnTurnCredentials(username, password string, turnURLs, stunURLs []string, ttl int) {
	slog.Info("Signaling: TURN credentials received",
		"username", username, "ttl", ttl,
		"stun_urls", stunURLs, "turn_urls", turnURLs)

	var servers []pion.ICEServer

	// 始终加公共 STUN 兜底
	servers = append(servers, pion.ICEServer{
		URLs: []string{"stun:stun.l.google.com:19302"},
	})

	// 再加信令下发的 STUN
	for _, url := range stunURLs {
		servers = append(servers, pion.ICEServer{URLs: []string{url}})
	}

	// 最后加 TURN
	for _, url := range turnURLs {
		servers = append(servers, pion.ICEServer{
			URLs:       []string{url},
			Username:   username,
			Credential: password,
		})
	}

	h.daemon.iceServers = servers
	slog.Info("ICE servers configured", "count", len(servers))
}

func (h *signalEventHandler) OnError(code int, msg string) {
	slog.Error("[daemon] Signaling error", "code", code, "msg", msg)

	switch code {
	case -5001:
		slog.Warn("JWT expired, reconnecting...")
		go h.daemon.reconnectSignaling()

	case -2001:
		slog.Warn("Room not found or host offline — WS stays", "code", code)
		// Business error, keep WS alive, log only

	case -2003:
		slog.Warn("Invalid PIN — WS stays", "code", code)
		// Business error, keep WS alive, log only

	case -1:
		slog.Warn("Protocol error — WS stays", "code", code, "msg", msg)
		// Protocol error, keep WS alive, log only

	default:
		slog.Warn("Unknown signaling error, reconnecting...", "code", code, "msg", msg)
		go h.daemon.reconnectSignaling()
	}
}

func (h *signalEventHandler) OnDisconnected() {
	slog.Warn("Signaling: disconnected, will reconnect in 3s...")
	time.AfterFunc(3*time.Second, func() {
		h.daemon.reconnectSignaling()
	})
}

// --- PID 文件辅助 ---

func writePID(path string) {
	data := []byte(fmt.Sprintf("%d\n", os.Getpid()))
	os.WriteFile(path, data, 0644)
}

func readPID(path string) (int, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return 0, err
	}
	s := string(data)
	if len(s) > 0 && s[len(s)-1] == '\n' {
		s = s[:len(s)-1]
	}
	return strconv.Atoi(s)
}

func processRunning(pid int) bool {
	process, err := os.FindProcess(pid)
	if err != nil {
		return false
	}
	err = process.Signal(syscall.Signal(0))
	return err == nil
}
