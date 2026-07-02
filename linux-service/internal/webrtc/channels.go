package webrtc

import (
	"log/slog"
	"sync"
	"sync/atomic"

	"github.com/pion/webrtc/v4"
)

// DataChannel IDs — 与 Windows Agent DataChannelManager 完全一致
const (
	ChannelVideo   = 0
	ChannelControl = 1
	ChannelFile    = 2
	ChannelShell   = 3
)

// ChannelManager 管理 4 个协商式 DataChannel (ID 0-3)
type ChannelManager struct {
	pc       *webrtc.PeerConnection
	channels map[int]*webrtc.DataChannel
	ready    map[int]bool
	mu       sync.RWMutex

	OnData func(channelID int, data []byte)

	// Cumulative byte counters (atomic for cross-goroutine safety)
	bytesSent atomic.Uint64
	bytesRecv atomic.Uint64
}

// NewChannelManager 创建 channel 管理器
func NewChannelManager(pc *webrtc.PeerConnection) *ChannelManager {
	return &ChannelManager{
		pc:       pc,
		channels: make(map[int]*webrtc.DataChannel),
		ready:    make(map[int]bool),
	}
}

// CreateAll 创建全部 4 个协商式 DataChannel
func (cm *ChannelManager) CreateAll() {
	cm.createChannel(ChannelVideo, "video", false, false)
	cm.createChannel(ChannelControl, "control", true, true)
	cm.createChannel(ChannelFile, "file", true, true)
	cm.createChannel(ChannelShell, "shell", true, true)
	slog.Info("[webrtc] All 4 negotiated channels created")
}

func (cm *ChannelManager) createChannel(id int, label string, reliable, ordered bool) {
	negotiated := uint16(id)
	init := &webrtc.DataChannelInit{
		ID:         &negotiated,
		Negotiated: &[]bool{true}[0],
		Ordered:    &ordered,
	}

	dc, err := cm.pc.CreateDataChannel(label, init)
	if err != nil {
		slog.Error("[webrtc] Failed to create DataChannel", "label", label, "id", id, "err", err)
		return
	}

	dc.OnOpen(func() {
		slog.Info("[webrtc] DataChannel opened", "label", dc.Label(), "id", id)
		cm.mu.Lock()
		cm.ready[id] = true
		cm.mu.Unlock()
	})

	dc.OnMessage(func(msg webrtc.DataChannelMessage) {
		cm.bytesRecv.Add(uint64(len(msg.Data)))
		cm.mu.RLock()
		cb := cm.OnData
		cm.mu.RUnlock()
		if cb != nil {
			cb(id, msg.Data)
		}
	})

	dc.OnClose(func() {
		slog.Info("[webrtc] DataChannel closed", "label", label, "id", id)
		cm.mu.Lock()
		cm.ready[id] = false
		cm.mu.Unlock()
	})

	cm.mu.Lock()
	cm.channels[id] = dc
	cm.mu.Unlock()
}

// Send 通过指定 channel 发送二进制数据 (线程安全)
func (cm *ChannelManager) Send(channelID int, data []byte) error {
	cm.mu.RLock()
	dc, ok := cm.channels[channelID]
	ready := cm.ready[channelID]
	cm.mu.RUnlock()

	if !ok {
		return &ChannelError{ID: channelID, Msg: "channel not found"}
	}
	if !ready {
		return &ChannelError{ID: channelID, Msg: "channel not open"}
	}

	err := dc.Send(data)
	if err == nil {
		cm.bytesSent.Add(uint64(len(data)))
	}
	return err
}

// SendString 通过指定 channel 发送文本消息
func (cm *ChannelManager) SendString(channelID int, msg string) error {
	cm.mu.RLock()
	dc, ok := cm.channels[channelID]
	ready := cm.ready[channelID]
	cm.mu.RUnlock()

	if !ok {
		return &ChannelError{ID: channelID, Msg: "channel not found"}
	}
	if !ready {
		return &ChannelError{ID: channelID, Msg: "channel not open"}
	}

	err := dc.SendText(msg)
	if err == nil {
		cm.bytesSent.Add(uint64(len(msg)))
	}
	return err
}

// IsReady 检查 channel 是否已打开
func (cm *ChannelManager) IsReady(channelID int) bool {
	cm.mu.RLock()
	defer cm.mu.RUnlock()
	return cm.ready[channelID]
}

// BytesSent 返回累计发送字节数
func (cm *ChannelManager) BytesSent() uint64 {
	return cm.bytesSent.Load()
}

// BytesReceived 返回累计接收字节数
func (cm *ChannelManager) BytesReceived() uint64 {
	return cm.bytesRecv.Load()
}

// ChannelError 表示 channel 操作错误
type ChannelError struct {
	ID  int
	Msg string
}

func (e *ChannelError) Error() string {
	return "channel " + string(rune('0'+e.ID)) + ": " + e.Msg
}
