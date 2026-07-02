package webrtc

import (
	"fmt"
	"log/slog"

	"github.com/pion/webrtc/v4"
	"strings"
)

// pendingCandidate 暂存的远端 ICE 候选（在 SetRemoteDescription 之前到达）
type pendingCandidate struct {
	candidateJSON string
	mid           string
}

// Transport 封装 pion PeerConnection，管理与信令层的 SDP/ICE 交换
type Transport struct {
	pc         *webrtc.PeerConnection
	channels   *ChannelManager
	iceServers []webrtc.ICEServer

	// 回调 — 由上层 Session 设置
	OnSDP          func(sdp string, isOffer bool)
	OnICE          func(candidate, mid string)
	OnConnected    func()
	OnDisconnected func()

	// Early ICE candidate 缓冲 — 在 SetRemoteDescription 之前到达的候选暂存于此
	pendingCandidates []pendingCandidate
	remoteDescSet     bool

	// Relay detection
	relayDetected bool
}

// NewTransport 创建 WebRTC Transport
// iceServers: 信令服务器下发的 ICE 服务器列表 (含 STUN/TURN)
func NewTransport(iceServers []webrtc.ICEServer) (*Transport, error) {
	t := &Transport{iceServers: iceServers}
	if err := t.initPC(); err != nil {
		return nil, err
	}
	return t, nil
}

func (t *Transport) initPC() error {
	// 只使用物理网卡，排除 Docker/虚拟网桥
	se := webrtc.SettingEngine{}
	se.SetInterfaceFilter(func(name string) bool {
		low := strings.ToLower(name)
		return !strings.HasPrefix(low, "docker") &&
			!strings.HasPrefix(low, "br-") &&
			!strings.HasPrefix(low, "veth") &&
			!strings.HasPrefix(low, "virbr")
	})
	api := webrtc.NewAPI(webrtc.WithSettingEngine(se))

	config := webrtc.Configuration{
		ICEServers: t.iceServers,
	}

	pc, err := api.NewPeerConnection(config)
	if err != nil {
		return fmt.Errorf("new peer connection: %w", err)
	}
	t.pc = pc

	// ICE gathering 状态
	t.pc.OnICEGatheringStateChange(func(state webrtc.ICEGatheringState) {
		slog.Info("[webrtc] ICE gathering state", "state", state.String())
	})

	// ICE candidate 回调
	t.pc.OnICECandidate(func(c *webrtc.ICECandidate) {
		if c == nil {
			return
		}
		slog.Info("[webrtc] Local ICE candidate", "mline", c.SDPMLineIndex, "type", c.Typ.String(), "addr", c.Address, "port", c.Port, "proto", c.Protocol.String())

		// Relay detection: check if this is a TURN relay candidate
		if c.Typ == webrtc.ICECandidateTypeRelay {
			t.relayDetected = true
			slog.Info("[webrtc] Relay candidate detected")
		}

		if t.OnICE != nil {
			t.OnICE(c.ToJSON().Candidate, fmt.Sprintf("%d", c.SDPMLineIndex))
		}
	})

	// ICE 连接状态变化
	t.pc.OnICEConnectionStateChange(func(state webrtc.ICEConnectionState) {
		slog.Info("[webrtc] ICE connection state", "state", state.String())
		switch state {
		case webrtc.ICEConnectionStateConnected:
			if t.OnConnected != nil {
				t.OnConnected()
			}
		case webrtc.ICEConnectionStateDisconnected, webrtc.ICEConnectionStateFailed:
			if t.OnDisconnected != nil {
				t.OnDisconnected()
			}
		}
	})

	// 处理非协商 DataChannel (如 Guest 的 bootstrap channel)
	t.pc.OnDataChannel(func(dc *webrtc.DataChannel) {
		slog.Info("[webrtc] Incoming DataChannel", "label", dc.Label(), "id", *dc.ID())
	})

	return nil
}

// SetupHost 配置为 Host 角色 (接收 offer, 生成 answer)
func (t *Transport) SetupHost() *ChannelManager {
	cm := NewChannelManager(t.pc)
	t.channels = cm
	return cm
}

// HandleOffer 处理远端 SDP offer, 创建 answer
// 在 SetRemoteDescription → CreateAll → CreateAnswer 流程中完成协商 channel 创建
func (t *Transport) HandleOffer(offerSDP string) (string, error) {
	offer := webrtc.SessionDescription{
		Type: webrtc.SDPTypeOffer,
		SDP:  offerSDP,
	}
	if err := t.pc.SetRemoteDescription(offer); err != nil {
		return "", fmt.Errorf("set remote offer: %w", err)
	}
	t.remoteDescSet = true

	// 重放 SetRemoteDescription 之前到达的 ICE 候选
	for _, pc := range t.pendingCandidates {
		slog.Debug("[webrtc] Replaying buffered ICE candidate", "mid", pc.mid)
		if err := t.addICECandidateInternal(pc.candidateJSON, pc.mid); err != nil {
			slog.Warn("[webrtc] Replay ICE candidate failed", "err", err)
		}
	}
	t.pendingCandidates = nil

	if t.channels == nil {
		t.channels = NewChannelManager(t.pc)
	}
	t.channels.CreateAll()

	answer, err := t.pc.CreateAnswer(nil)
	if err != nil {
		return "", fmt.Errorf("create answer: %w", err)
	}

	if err := t.pc.SetLocalDescription(answer); err != nil {
		return "", fmt.Errorf("set local answer: %w", err)
	}

	return answer.SDP, nil
}

// HandleAnswer 处理远端 SDP answer
func (t *Transport) HandleAnswer(answerSDP string) error {
	answer := webrtc.SessionDescription{
		Type: webrtc.SDPTypeAnswer,
		SDP:  answerSDP,
	}
	if err := t.pc.SetRemoteDescription(answer); err != nil {
		return err
	}
	t.remoteDescSet = true

	// 重放 SetRemoteDescription 之前到达的 ICE 候选
	for _, pc := range t.pendingCandidates {
		slog.Debug("[webrtc] Replaying buffered ICE candidate", "mid", pc.mid)
		if err := t.addICECandidateInternal(pc.candidateJSON, pc.mid); err != nil {
			slog.Warn("[webrtc] Replay ICE candidate failed", "err", err)
		}
	}
	t.pendingCandidates = nil

	return nil
}

// AddICECandidate 添加远端 ICE candidate
// 如果 remote description 尚未设置，暂存候选并在 SetRemoteDescription 后自动重放
func (t *Transport) AddICECandidate(candidateJSON string, mid string) error {
	if !t.remoteDescSet {
		slog.Debug("[webrtc] Buffering ICE candidate (remote description not yet set)", "mid", mid)
		t.pendingCandidates = append(t.pendingCandidates, pendingCandidate{
			candidateJSON: candidateJSON,
			mid:           mid,
		})
		return nil
	}
	return t.addICECandidateInternal(candidateJSON, mid)
}

// addICECandidateInternal 实际调用 pion API 添加 ICE 候选
func (t *Transport) addICECandidateInternal(candidateJSON string, mid string) error {
	midUint := uint16(0)
	if mid != "" {
		var m uint64
		if _, err := fmt.Sscanf(mid, "%d", &m); err == nil {
			midUint = uint16(m)
		}
	}

	candidate := webrtc.ICECandidateInit{
		Candidate:     candidateJSON,
		SDPMid:        &mid,
		SDPMLineIndex: &midUint,
	}
	return t.pc.AddICECandidate(candidate)
}

// CreateOffer 创建 SDP offer (Guest 角色)
func (t *Transport) CreateOffer() (string, error) {
	// Guest: 先创建非协商 channel 触发 SCTP, 再创建协商 channels
	bootstrap, err := t.pc.CreateDataChannel("bootstrap", nil)
	if err != nil {
		return "", fmt.Errorf("create bootstrap channel: %w", err)
	}
	_ = bootstrap

	t.channels = NewChannelManager(t.pc)
	t.channels.CreateAll()

	offer, err := t.pc.CreateOffer(nil)
	if err != nil {
		return "", fmt.Errorf("create offer: %w", err)
	}

	if err := t.pc.SetLocalDescription(offer); err != nil {
		return "", fmt.Errorf("set local offer: %w", err)
	}

	return offer.SDP, nil
}

// Close 关闭 PeerConnection
func (t *Transport) Close() {
	if t.pc != nil {
		t.pc.Close()
	}
}

// IsRelayDetected 返回是否检测到 relay 候选
func (t *Transport) IsRelayDetected() bool {
	return t.relayDetected
}

// ChannelManager 返回 ChannelManager 实例
func (t *Transport) ChannelManager() *ChannelManager {
	return t.channels
}
