package sshproxy

import (
	"fmt"
	"io"
	"log/slog"
	"sync"

	"github.com/crossremotecontrol/linux-viewer/internal/webrtc"
	"golang.org/x/crypto/ssh"
)

// Terminal 表示一个独立的 PTY 终端
type Terminal struct {
	id         uint16
	session    *ssh.Session
	stdin      io.WriteCloser
	stdout     io.Reader
	cols, rows int
	done       chan struct{}
	closed     bool
	mu         sync.Mutex
}

// ID 返回终端 ID
func (t *Terminal) ID() uint16 { return t.id }

// ProxyManager 管理一个 ssh.Client 上的多个终端
type ProxyManager struct {
	sshClient      *ssh.Client
	terminals      map[uint16]*Terminal
	channelManager *webrtc.ChannelManager

	mu     sync.RWMutex
	closed bool
}

// NewProxyManager 创建并认证 SSH 连接
func NewProxyManager(host string, port int, username, password string,
	cm *webrtc.ChannelManager) (*ProxyManager, error) {

	addr := fmt.Sprintf("%s:%d", host, port)
	slog.Info("[sshproxy] Connecting to sshd", "addr", addr, "user", username)

	sshCfg := &ssh.ClientConfig{
		User: username,
		Auth: []ssh.AuthMethod{
			ssh.Password(password),
		},
		HostKeyCallback: ssh.InsecureIgnoreHostKey(),
	}

	client, err := ssh.Dial("tcp", addr, sshCfg)
	if err != nil {
		return nil, fmt.Errorf("ssh dial: %w", err)
	}

	pm := &ProxyManager{
		sshClient:      client,
		terminals:      make(map[uint16]*Terminal),
		channelManager: cm,
	}

	slog.Info("[sshproxy] ProxyManager created", "addr", addr, "user", username)
	return pm, nil
}

// OpenTerminal 在 SSH 连接上新建 PTY
// 返回分配的 term_id
func (pm *ProxyManager) OpenTerminal(cols, rows int) (uint16, error) {
	pm.mu.Lock()
	defer pm.mu.Unlock()

	if pm.closed {
		return 0, fmt.Errorf("proxy manager is closed")
	}

	session, err := pm.sshClient.NewSession()
	if err != nil {
		return 0, fmt.Errorf("new session: %w", err)
	}

	modes := ssh.TerminalModes{
		ssh.ECHO:          1,
		ssh.TTY_OP_ISPEED: 14400,
		ssh.TTY_OP_OSPEED: 14400,
	}

	termEnv := "xterm-256color"
	if err := session.RequestPty(termEnv, rows, cols, modes); err != nil {
		session.Close()
		return 0, fmt.Errorf("request pty: %w", err)
	}

	stdin, err := session.StdinPipe()
	if err != nil {
		session.Close()
		return 0, fmt.Errorf("stdin pipe: %w", err)
	}

	stdout, err := session.StdoutPipe()
	if err != nil {
		session.Close()
		return 0, fmt.Errorf("stdout pipe: %w", err)
	}

	session.StderrPipe()

	if err := session.Shell(); err != nil {
		session.Close()
		return 0, fmt.Errorf("start shell: %w", err)
	}

	// 从 0 开始找最小未被占用的 ID，复用已删除终端的 ID
	var termID uint16
	for ; ; termID++ {
		if _, exists := pm.terminals[termID]; !exists {
			break
		}
	}

	t := &Terminal{
		id:      termID,
		session: session,
		stdin:   stdin,
		stdout:  stdout,
		cols:    cols,
		rows:    rows,
		done:    make(chan struct{}),
	}

	pm.terminals[termID] = t

	// 启动 readLoop
	go pm.readLoop(t)

	slog.Info("[sshproxy] Terminal opened", "term_id", termID, "cols", cols, "rows", rows)
	return termID, nil
}

// readLoop 从 SSH stdout 读取 → 封装帧 → 发送到 DataChannel
func (pm *ProxyManager) readLoop(t *Terminal) {
	defer func() {
		slog.Info("[sshproxy] Terminal read loop exited", "term_id", t.id)
		pm.sendTermClosed(t.id)
	}()

	buf := make([]byte, 4096)
	for {
		select {
		case <-t.done:
			return
		default:
		}

		n, err := t.stdout.Read(buf)
		if err != nil {
			if err != io.EOF {
				slog.Error("[sshproxy] Read error", "term_id", t.id, "err", err)
			}
			return
		}

		if n > 0 {
			frame := webrtc.EncodeTermData(t.id, buf[:n])
			if err := pm.channelManager.Send(webrtc.ChannelShell, frame); err != nil {
				slog.Warn("[sshproxy] Send to DataChannel failed", "term_id", t.id, "err", err)
			}
		}
	}
}

// sendTermClosed 向 Guest 发送终端关闭通知
func (pm *ProxyManager) sendTermClosed(termID uint16) {
	frame := webrtc.EncodeTermClosed(termID, "read loop exited")
	if err := pm.channelManager.Send(webrtc.ChannelShell, frame); err != nil {
		slog.Warn("[sshproxy] Failed to send FrameTermClosed", "term_id", termID, "err", err)
	}
}

// CloseTerminal 关闭指定终端
func (pm *ProxyManager) CloseTerminal(termID uint16) error {
	pm.mu.Lock()
	defer pm.mu.Unlock()

	t, ok := pm.terminals[termID]
	if !ok {
		return fmt.Errorf("terminal %d not found", termID)
	}

	t.mu.Lock()
	if t.closed {
		t.mu.Unlock()
		return nil
	}
	t.closed = true
	t.mu.Unlock()

	close(t.done)
	if t.session != nil {
		t.session.Close()
	}
	delete(pm.terminals, termID)

	slog.Info("[sshproxy] Terminal closed", "term_id", termID)
	return nil
}

// HandleFrame 按帧类型和 term_id 路由到对应 Terminal
func (pm *ProxyManager) HandleFrame(data []byte) {
	frame, err := webrtc.Parse(data)
	if err != nil {
		slog.Warn("[sshproxy] Parse frame error", "err", err)
		return
	}

	switch frame.Type {
	case webrtc.TypeAuthCreds:
		slog.Debug("[sshproxy] Received creds frame — ignoring at proxy manager level")

	case webrtc.TypeTermOpen:
		cols, rows, err := frame.AsTermOpen()
		if err != nil {
			slog.Error("[sshproxy] Invalid FrameTermOpen", "err", err)
			return
		}
		termID, err := pm.OpenTerminal(cols, rows)
		if err != nil {
			slog.Error("[sshproxy] Failed to open terminal", "err", err)
			return
		}
		// 回复 FrameTermOpened
		resp := webrtc.EncodeTermOpened(termID, cols, rows)
		if err := pm.channelManager.Send(webrtc.ChannelShell, resp); err != nil {
			slog.Error("[sshproxy] Failed to send FrameTermOpened", "err", err)
		}

	case webrtc.TypeTermClose:
		termID := frame.TermID
		if err := pm.CloseTerminal(termID); err != nil {
			slog.Warn("[sshproxy] CloseTerminal failed", "term_id", termID, "err", err)
		}
		// 回复 FrameTermClosed
		resp := webrtc.EncodeTermClosed(termID, "closed")
		pm.channelManager.Send(webrtc.ChannelShell, resp)

	case webrtc.TypeTermData:
		termID := frame.TermID
		pm.mu.RLock()
		t, ok := pm.terminals[termID]
		pm.mu.RUnlock()
		if ok && len(frame.Payload) > 0 {
			t.mu.Lock()
			if !t.closed {
				t.stdin.Write(frame.Payload)
			}
			t.mu.Unlock()
		}

	case webrtc.TypeTermResize:
		termID := frame.TermID
		cols, rows, err := frame.AsResize()
		if err != nil {
			slog.Warn("[sshproxy] Invalid resize frame", "err", err)
			return
		}
		slog.Debug("[sshproxy] Resize PTY", "term_id", termID, "cols", cols, "rows", rows)
		pm.mu.RLock()
		t, ok := pm.terminals[termID]
		pm.mu.RUnlock()
		if ok {
			t.mu.Lock()
			if !t.closed {
				t.session.WindowChange(rows, cols)
				t.cols = cols
				t.rows = rows
			}
			t.mu.Unlock()
		}

	case webrtc.TypeTermSignal:
		termID := frame.TermID
		signal, err := frame.AsSignal()
		if err != nil {
			slog.Warn("[sshproxy] Invalid signal frame", "err", err)
			return
		}
		slog.Debug("[sshproxy] Signal", "term_id", termID, "sig", signal)
		pm.mu.RLock()
		t, ok := pm.terminals[termID]
		pm.mu.RUnlock()
		if ok {
			t.mu.Lock()
			if !t.closed {
				t.session.Signal(ssh.Signal(signal))
			}
			t.mu.Unlock()
		}

	default:
		slog.Debug("[sshproxy] Unhandled frame type", "type", frame.Type)
	}
}

// TermCount 返回当前终端数
func (pm *ProxyManager) TermCount() int {
	pm.mu.RLock()
	defer pm.mu.RUnlock()
	return len(pm.terminals)
}

// Close 关闭所有终端和 SSH 连接
func (pm *ProxyManager) Close() {
	pm.mu.Lock()
	defer pm.mu.Unlock()

	if pm.closed {
		return
	}
	pm.closed = true

	for termID, t := range pm.terminals {
		t.mu.Lock()
		if !t.closed {
			t.closed = true
			close(t.done)
			t.session.Close()
		}
		t.mu.Unlock()
		delete(pm.terminals, termID)
	}

	if pm.sshClient != nil {
		pm.sshClient.Close()
	}

	slog.Info("[sshproxy] ProxyManager closed")
}
