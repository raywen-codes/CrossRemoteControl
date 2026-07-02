package session

import (
	"fmt"
	"log/slog"
	"sync"

	"github.com/crossremotecontrol/linux-viewer/internal/config"
	"github.com/crossremotecontrol/linux-viewer/internal/signaling"
	"github.com/crossremotecontrol/linux-viewer/internal/sshproxy"
	"github.com/crossremotecontrol/linux-viewer/internal/webrtc"
	pion "github.com/pion/webrtc/v4"
)

// Role 会话角色
type Role int

const (
	RoleHost  Role = iota // 被控端 (创建房间)
	RoleGuest             // 控制端 (加入房间)
)

func (r Role) String() string {
	switch r {
	case RoleHost:
		return "host"
	case RoleGuest:
		return "guest"
	default:
		return "unknown"
	}
}

// State 会话状态
type State int

const (
	StateIdle State = iota
	StateConnecting
	StateRoomReady
	StateRTCConnecting
	StateConnected
	StateDisconnected
	StateFailed
)

func (s State) String() string {
	switch s {
	case StateIdle:
		return "idle"
	case StateConnecting:
		return "connecting"
	case StateRoomReady:
		return "room_ready"
	case StateRTCConnecting:
		return "rtc_connecting"
	case StateConnected:
		return "connected"
	case StateDisconnected:
		return "disconnected"
	case StateFailed:
		return "failed"
	default:
		return "unknown"
	}
}

// Session 管理单个 WebRTC 会话的完整生命周期
type Session struct {
	id      string
	role    Role
	roomID  string
	peerID  string

	sigClient  *signaling.Client
	transport  *webrtc.Transport
	proxyMgr   *sshproxy.ProxyManager
	config     *config.Config
	iceServers []pion.ICEServer

	mu      sync.Mutex
	state   State
	onState func(State)
}

var sessionSeq int
var sessionSeqMu sync.Mutex

func generateSessionID() string {
	sessionSeqMu.Lock()
	defer sessionSeqMu.Unlock()
	sessionSeq++
	return fmt.Sprintf("sess_%d", sessionSeq)
}

// NewHostSession 创建 Host 模式会话 (作为被控端)
func NewHostSession(cfg *config.Config, sigClient *signaling.Client, iceServers []pion.ICEServer) *Session {
	return &Session{
		id:         generateSessionID(),
		role:       RoleHost,
		sigClient:  sigClient,
		config:     cfg,
		iceServers: iceServers,
		state:      StateIdle,
	}
}

// NewGuestSession 创建 Guest 模式会话 (作为控制端)
func NewGuestSession(cfg *config.Config, sigClient *signaling.Client, iceServers []pion.ICEServer) *Session {
	return &Session{
		id:         generateSessionID(),
		role:       RoleGuest,
		sigClient:  sigClient,
		config:     cfg,
		iceServers: iceServers,
		state:      StateIdle,
	}
}

// StartGuest 启动 Guest 流程: 加入房间
func (s *Session) StartGuest(peerID, pin string) error {
	s.setState(StateConnecting)
	s.peerID = peerID
	return s.sigClient.JoinRoom(peerID, pin)
}

// HandlePeerJoined 当 peer 加入房间时调用
func (s *Session) HandlePeerJoined(roomID, peerID, username string) {
	s.roomID = roomID
	s.peerID = peerID

	slog.Info("[session] Peer joined, starting WebRTC", "peer", peerID, "session_id", s.id)

	// 如果信令还没下发 TURN 凭据，用配置中的静态 ICE servers 兜底
	servers := s.iceServers
	if len(servers) == 0 && len(s.config.ICEServers) > 0 {
		servers = []pion.ICEServer{{URLs: s.config.ICEServers}}
	}
	// 最终保底：至少有一个 STUN server
	if len(servers) == 0 {
		servers = []pion.ICEServer{{URLs: []string{"stun:stun.l.google.com:19302"}}}
	}

	transport, err := webrtc.NewTransport(servers)
	if err != nil {
		slog.Error("[session] Failed to create WebRTC transport", "err", err)
		s.setState(StateFailed)
		return
	}
	s.transport = transport

	switch s.role {
	case RoleHost:
		s.setupHostTransport(transport)
	case RoleGuest:
		s.setupGuestTransport(transport)
	}
}

func (s *Session) setupHostTransport(t *webrtc.Transport) {
	s.setState(StateRTCConnecting)

	t.OnSDP = func(sdp string, isOffer bool) {
		sdpType := "sdp_answer"
		if isOffer {
			sdpType = "sdp_offer"
		}
		if err := s.sigClient.SendSDP(sdpType, sdp, s.roomID); err != nil {
			slog.Error("[session] Failed to send SDP", "err", err, "session_id", s.id)
		}
	}

	t.OnICE = func(candidate, mid string) {
		if err := s.sigClient.SendICE(candidate, mid, s.roomID); err != nil {
			slog.Error("[session] Failed to send ICE", "err", err, "session_id", s.id)
		}
	}

	t.OnConnected = func() {
		slog.Info("[session] WebRTC connected, waiting for SSH credentials", "session_id", s.id)
		s.setState(StateConnected)
	}

	t.OnDisconnected = func() {
		slog.Info("[session] WebRTC disconnected", "session_id", s.id)
		s.setState(StateDisconnected)
		s.Cleanup()
	}

	cm := t.SetupHost()
	s.setupChannelCallbacks(cm)
}

func (s *Session) setupGuestTransport(t *webrtc.Transport) {
	s.setState(StateRTCConnecting)

	t.OnSDP = func(sdp string, isOffer bool) {
		sdpType := "sdp_offer"
		if !isOffer {
			sdpType = "sdp_answer"
		}
		if err := s.sigClient.SendSDP(sdpType, sdp, s.roomID); err != nil {
			slog.Error("[session] Failed to send SDP", "err", err, "session_id", s.id)
		}
	}

	t.OnICE = func(candidate, mid string) {
		if err := s.sigClient.SendICE(candidate, mid, s.roomID); err != nil {
			slog.Error("[session] Failed to send ICE", "err", err, "session_id", s.id)
		}
	}

	t.OnConnected = func() {
		slog.Info("[session] WebRTC connected (guest)", "session_id", s.id)
		s.setState(StateConnected)
	}

	t.OnDisconnected = func() {
		slog.Info("[session] WebRTC disconnected (guest)", "session_id", s.id)
		s.setState(StateDisconnected)
		s.Cleanup()
	}

	offer, err := t.CreateOffer()
	if err != nil {
		slog.Error("[session] Failed to create offer", "err", err)
		s.setState(StateFailed)
		return
	}
	t.OnSDP(offer, true)
}

// HandleSDP 处理来自信令的 SDP
func (s *Session) HandleSDP(sdpType, sdp, fromDevice string) {
	if s.transport == nil {
		slog.Warn("[session] SDP dropped — transport is nil", "from", fromDevice, "type", sdpType, "session_id", s.id)
		return
	}

	switch {
	case sdpType == "sdp_offer" && s.role == RoleHost:
		answer, err := s.transport.HandleOffer(sdp)
		if err != nil {
			slog.Error("[session] HandleOffer failed", "err", err)
			return
		}
		slog.Debug("[session] Answer generated, sending via OnSDP callback", "len", len(answer))
		if s.transport.OnSDP != nil {
			s.transport.OnSDP(answer, false)
		}

	case sdpType == "sdp_answer" && s.role == RoleGuest:
		if err := s.transport.HandleAnswer(sdp); err != nil {
			slog.Error("[session] HandleAnswer failed", "err", err)
		}
	}
}

// HandleICE 处理来自信令的 ICE candidate
func (s *Session) HandleICE(candidate, mid, fromDevice string) {
	if s.transport == nil {
		slog.Warn("[session] ICE dropped — transport is nil", "from", fromDevice)
		return
	}
	slog.Info("[session] Adding remote ICE candidate", "from", fromDevice, "mid", mid)
	if err := s.transport.AddICECandidate(candidate, mid); err != nil {
		slog.Warn("[session] AddICECandidate failed", "err", err)
	}
}

func (s *Session) setupChannelCallbacks(cm *webrtc.ChannelManager) {
	proxyCreated := make(chan struct{})
	var setupOnce sync.Once

	cm.OnData = func(channelID int, data []byte) {
		if channelID != webrtc.ChannelShell {
			return
		}

		select {
		case <-proxyCreated:
			// ProxyManager is ready — route frame through it
			s.mu.Lock()
			pm := s.proxyMgr
			s.mu.Unlock()
			if pm != nil {
				pm.HandleFrame(data)
			} else {
				slog.Warn("[session] ProxyManager is nil after setup — dropping frame")
			}
		default:
			// ProxyManager not ready — check if this is a creds frame
			frame, _ := webrtc.Parse(data)
			if frame.Type == webrtc.TypeAuthCreds {
				setupOnce.Do(func() {
					s.handleSSHCreds(cm, frame, proxyCreated)
				})
			} else {
				slog.Warn("[session] Dropping frame — proxy not ready", "type", frame.Type)
			}
		}
	}
}

func (s *Session) handleSSHCreds(cm *webrtc.ChannelManager, frame webrtc.Frame, ready chan struct{}) {
	defer close(ready)

	username, password, err := frame.AsAuthCreds()
	if err != nil {
		slog.Error("[session] Failed to parse SSH credentials", "err", err)
		cm.Send(webrtc.ChannelShell, webrtc.EncodeAuthResult(false, "bad creds format"))
		return
	}

	slog.Info("[session] Received SSH credentials, starting ProxyManager", "user", username)

	pm, err := sshproxy.NewProxyManager(s.config.SSHHost, s.config.SSHPort, username, password, cm)
	if err != nil {
		slog.Error("[session] Failed to create ProxyManager", "err", err)
		cm.Send(webrtc.ChannelShell, webrtc.EncodeAuthResult(false, err.Error()))
		return
	}

	s.proxyMgr = pm

	// Send auth OK — Guest will send TERM_OPEN to request terminal
	cm.Send(webrtc.ChannelShell, webrtc.EncodeAuthResult(true, ""))

	slog.Info("[session] SSH ProxyManager ready, waiting for TERM_OPEN", "user", username)
}

// Cleanup 清理所有资源（幂等，可安全重复调用）
func (s *Session) Cleanup() {
	s.mu.Lock()
	if s.state == StateDisconnected {
		s.mu.Unlock()
		return // 已清理，避免重复调用死锁
	}
	s.state = StateDisconnected
	proxyMgr := s.proxyMgr
	s.proxyMgr = nil
	transport := s.transport
	s.transport = nil
	s.mu.Unlock()

	// 在锁外关闭资源，避免 pion 回调触发 setState/Cleanup 死锁
	if proxyMgr != nil {
		proxyMgr.Close()
	}
	if transport != nil {
		transport.Close()
	}
}

func (s *Session) setState(state State) {
	s.mu.Lock()
	defer s.mu.Unlock()
	slog.Info("[session] State change", "from", s.state, "to", state, "session_id", s.id)
	s.state = state
	if s.onState != nil {
		s.onState(state)
	}
}

// State 返回当前会话状态
func (s *Session) State() State {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.state
}

// ID 返回会话 ID
func (s *Session) ID() string { return s.id }

// Role 返回会话角色
func (s *Session) Role() Role { return s.role }

// PeerID 返回当前 peer 设备 ID
func (s *Session) PeerID() string { return s.peerID }

// RoomID 返回当前房间 ID
func (s *Session) RoomID() string { return s.roomID }

// SetOnStateChange 设置状态变更回调
func (s *Session) SetOnStateChange(fn func(State)) { s.onState = fn }

// IsRelayDetected 是否检测到中继
func (s *Session) IsRelayDetected() bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.transport != nil {
		return s.transport.IsRelayDetected()
	}
	return false
}

// BytesSent 返回累计发送字节
func (s *Session) BytesSent() uint64 {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.transport != nil && s.transport.ChannelManager() != nil {
		return s.transport.ChannelManager().BytesSent()
	}
	return 0
}

// BytesReceived 返回累计接收字节
func (s *Session) BytesReceived() uint64 {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.transport != nil && s.transport.ChannelManager() != nil {
		return s.transport.ChannelManager().BytesReceived()
	}
	return 0
}
