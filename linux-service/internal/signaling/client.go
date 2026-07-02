package signaling

import (
	"context"
	"encoding/json"
	"fmt"
	"log/slog"
	"net/http"
	"os"
	"sync"
	"time"

	"github.com/gorilla/websocket"
)

const (
	// pingInterval 主动发送 Ping 的间隔（略小于 Server 的 30s 心跳周期）
	pingInterval = 25 * time.Second
	// pongWait 等待 Pong 响应的超时，超时则判定连接死亡
	pongWait = 30 * time.Second
	// writeWait 写操作的超时
	writeWait = 10 * time.Second
)

// EventHandler 信令事件回调接口
type EventHandler interface {
	OnRegistered(deviceCount int)
	OnRoomCreated(roomID, pin string)
	OnPeerJoined(roomID, peerDeviceID, username string)
	OnPeerLeft(roomID, deviceID string)
	OnSDPReceived(sdpType, sdp, fromDevice string)
	OnICEReceived(candidate, mid, fromDevice string)
	OnTurnCredentials(username, password string, turnURLs, stunURLs []string, ttl int)
	OnPinUpdated(roomID string)
	OnError(code int, msg string)
	OnDisconnected()
}

// Client WebSocket 信令客户端
type Client struct {
	serverURL  string
	deviceID   string
	jwtToken   string
	pin        string
	conn       *websocket.Conn
	handler    EventHandler
	mu         sync.Mutex
	connected  bool
	registered bool
	roomID     string
	isHost     bool

	ctx    context.Context
	cancel context.CancelFunc
}

// NewClient 创建信令客户端
func NewClient(serverURL, deviceID, jwtToken string, handler EventHandler) *Client {
	ctx, cancel := context.WithCancel(context.Background())
	return &Client{
		serverURL: serverURL,
		deviceID:  deviceID,
		jwtToken:  jwtToken,
		handler:   handler,
		ctx:       ctx,
		cancel:    cancel,
	}
}

// Connect 连接信令服务器并注册设备
func (c *Client) Connect() error {
	dialer := websocket.Dialer{
		HandshakeTimeout: 10 * time.Second,
		Proxy:            http.ProxyFromEnvironment,
	}
	// 忽略系统代理（避免 http_proxy 环境变量干扰本地 WebSocket 连接）
	if os.Getenv("http_proxy") != "" || os.Getenv("HTTP_PROXY") != "" {
		dialer.Proxy = nil
	}
	slog.Info("[signaling] Dialing WebSocket", "url", c.serverURL)

	// 设置请求头
	header := http.Header{}
	header.Set("Origin", c.serverURL)
	conn, _, err := dialer.DialContext(c.ctx, c.serverURL, header)
	if err != nil {
		return fmt.Errorf("websocket dial: %w", err)
	}

	c.mu.Lock()
	c.conn = conn
	c.connected = true
	c.mu.Unlock()

	// --- WebSocket 保活机制 ---
	// 设置 Pong 处理器：每次收到 Pong 重置读超时
	conn.SetPongHandler(func(string) error {
		slog.Debug("[signaling] Pong received, resetting read deadline")
		conn.SetReadDeadline(time.Now().Add(pongWait))
		return nil
	})
	// 初始读超时
	conn.SetReadDeadline(time.Now().Add(pongWait))

	// 启动主动 Ping 发送循环（客户端主动探测连接有效性）
	go c.pingLoop()
	// --- 保活机制结束 ---

	msg := Message{
		Type: TypeRegister,
		Payload: RegisterPayload{
			DeviceID: c.deviceID,
			Token:    c.jwtToken,
			PIN:      c.pin,
		},
	}
	if err := c.writeMessage(msg); err != nil {
		return fmt.Errorf("send register: %w", err)
	}

	slog.Info("[signaling] Connected, registering device", "device_id", c.deviceID)

	go c.readLoop()
	return nil
}

// Disconnect 断开连接
func (c *Client) Disconnect() {
	c.mu.Lock()
	defer c.mu.Unlock()

	c.cancel()
	if c.conn != nil {
		c.conn.Close()
		c.conn = nil
	}
	c.connected = false
	c.registered = false
}

// SetPin 设置设备 PIN（在 Connect 前调用）
func (c *Client) SetPin(pin string) {
	c.pin = pin
}

// IsConnected 返回连接状态
func (c *Client) IsConnected() bool {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.connected
}

// UpdatePin 更新设备 PIN（Host 修改密码后调用）
func (c *Client) UpdatePin(pin string) error {
	return c.writeMessage(Message{
		Type: TypeUpdatePin,
		Payload: map[string]string{
			"pin": pin,
		},
	})
}

// JoinRoom 加入房间
func (c *Client) JoinRoom(roomID, pin string) error {
	return c.writeMessage(Message{
		Type: TypeJoinRoom,
		Payload: JoinRoomPayload{
			RoomID: roomID,
			PIN:    pin,
		},
	})
}

// LeaveRoom 离开房间
func (c *Client) LeaveRoom() error {
	return c.writeMessage(Message{
		Type:    TypeLeaveRoom,
		Payload: map[string]string{},
	})
}

// SendSDP 发送 SDP offer/answer
func (c *Client) SendSDP(sdpType, sdp, roomID string) error {
	return c.writeMessage(Message{
		Type: sdpType,
		Payload: SDPPayload{
			RoomID: roomID,
			SDP:    sdp,
		},
	})
}

// SendICE 发送 ICE candidate
func (c *Client) SendICE(candidate, mid, roomID string) error {
	return c.writeMessage(Message{
		Type: TypeICECandidate,
		Payload: ICEPayload{
			RoomID:    roomID,
			Candidate: candidate,
			Mid:       mid,
		},
	})
}

// RequestTurn 请求 TURN 凭据
func (c *Client) RequestTurn() error {
	return c.writeMessage(Message{
		Type:    TypeRequestTurn,
		Payload: map[string]string{},
	})
}

// SendStats 发送连接统计 (中继状态 + 流量) 到信令服务器
func (c *Client) SendStats(deviceID, peerDeviceID string, viaRelay bool, bytesSent, bytesRecv uint64) error {
	vr := 0
	if viaRelay {
		vr = 1
	}
	return c.writeMessage(Message{
		Type: TypeConnectionStats,
		Payload: ConnectionStatsPayload{
			DeviceID:     deviceID,
			PeerDeviceID: peerDeviceID,
			ViaRelay:     vr,
			BytesSent:    int64(bytesSent),
			BytesRecv:    int64(bytesRecv),
		},
	})
}

// writeMessage 线程安全地发送 JSON 消息
func (c *Client) writeMessage(msg Message) error {
	c.mu.Lock()
	defer c.mu.Unlock()

	if c.conn == nil {
		return fmt.Errorf("not connected")
	}

	data, err := json.Marshal(msg)
	if err != nil {
		return err
	}

	// 设置独立的写超时，防止复用 pingLoop 遗留的 deadline
	c.conn.SetWriteDeadline(time.Now().Add(writeWait))
	return c.conn.WriteMessage(websocket.TextMessage, data)
}

// pingLoop 主动发送 WebSocket Ping 帧以探测连接存活
// 配合 Server 端 30s 心跳，客户端以 25s 间隔主动探测，确保在 Server
// 判定超时之前就能检测到死连接并触发重连
func (c *Client) pingLoop() {
	ticker := time.NewTicker(pingInterval)
	defer ticker.Stop()

	for {
		select {
		case <-c.ctx.Done():
			return
		case <-ticker.C:
			c.mu.Lock()
			if c.conn != nil {
				slog.Debug("[signaling] Sending ping")
				c.conn.SetWriteDeadline(time.Now().Add(writeWait))
				if err := c.conn.WriteMessage(websocket.PingMessage, nil); err != nil {
					slog.Error("[signaling] Ping write failed", "err", err)
					c.conn.SetWriteDeadline(time.Time{}) // 清除 deadline 防止污染后续写入
					c.mu.Unlock()
					return
				}
				c.conn.SetWriteDeadline(time.Time{}) // 清除 deadline 防止污染后续写入
			}
			c.mu.Unlock()
		}
	}
}

// readLoop 读取并分发消息
func (c *Client) readLoop() {
	defer func() {
		c.mu.Lock()
		c.connected = false
		c.registered = false
		c.mu.Unlock()

		if c.handler != nil {
			c.handler.OnDisconnected()
		}
	}()

	for {
		select {
		case <-c.ctx.Done():
			return
		default:
		}

		_, raw, err := c.conn.ReadMessage()
		if err != nil {
			slog.Error("[signaling] Read error", "err", err)
			return
		}

		msg, err := UnmarshalMessage(raw)
		if err != nil {
			slog.Error("[signaling] Invalid JSON", "err", err)
			continue
		}

		c.handleMessage(msg)
	}
}

// handleMessage 根据 type 路由到对应的 EventHandler 方法
func (c *Client) handleMessage(msg *Message) {
	slog.Debug("[signaling] Received", "type", msg.Type)

	switch msg.Type {
	case TypeRegistered:
		payload, _ := msg.Payload.(map[string]interface{})
		count := 0
		if v, ok := payload["device_count"].(float64); ok {
			count = int(v)
		}
		c.mu.Lock()
		c.registered = true
		c.mu.Unlock()
		slog.Info("[signaling] Registered", "device_count", count)
		if c.handler != nil {
			c.handler.OnRegistered(count)
		}

	case TypeRoomCreated:
		payload, _ := msg.Payload.(map[string]interface{})
		roomID, _ := payload["room_id"].(string)
		pin, _ := payload["pin"].(string)
		c.mu.Lock()
		c.roomID = roomID
		c.isHost = true
		c.mu.Unlock()
		slog.Info("[signaling] Room created", "room_id", roomID)
		if c.handler != nil {
			c.handler.OnRoomCreated(roomID, pin)
		}

	case TypePinUpdated:
		payload, _ := msg.Payload.(map[string]interface{})
		roomID, _ := payload["room_id"].(string)
		slog.Info("[signaling] PIN updated", "room_id", roomID)
		if c.handler != nil {
			c.handler.OnPinUpdated(roomID)
		}

	case TypePeerJoined:
		payload, _ := msg.Payload.(map[string]interface{})
		roomID, _ := payload["room_id"].(string)
		peerID, _ := payload["peer_device_id"].(string)
		username, _ := payload["username"].(string)
		c.mu.Lock()
		c.roomID = roomID
		c.mu.Unlock()
		slog.Info("[signaling] Peer joined", "peer", peerID, "room", roomID)
		if c.handler != nil {
			c.handler.OnPeerJoined(roomID, peerID, username)
		}

	case TypePeerLeft:
		payload, _ := msg.Payload.(map[string]interface{})
		roomID, _ := payload["room_id"].(string)
		deviceID, _ := payload["device_id"].(string)
		if c.handler != nil {
			c.handler.OnPeerLeft(roomID, deviceID)
		}

	case TypeSDPOffer, TypeSDPAnswer:
		payload, _ := msg.Payload.(map[string]interface{})
		sdp, _ := payload["sdp"].(string)
		from, _ := payload["from_device"].(string)
		slog.Info("[signaling] SDP received", "type", msg.Type, "from", from, "sdp_len", len(sdp))
		if c.handler != nil {
			c.handler.OnSDPReceived(msg.Type, sdp, from)
		}

	case TypeICECandidate:
		payload, _ := msg.Payload.(map[string]interface{})
		candidate, _ := payload["candidate"].(string)
		mid, _ := payload["mid"].(string)
		from, _ := payload["from_device"].(string)
		if c.handler != nil {
			c.handler.OnICEReceived(candidate, mid, from)
		}

	case TypeTurnCredentials:
		payload, _ := msg.Payload.(map[string]interface{})
		username, _ := payload["username"].(string)
		password, _ := payload["password"].(string)
		ttl := 0
		if v, ok := payload["ttl"].(float64); ok {
			ttl = int(v)
		}
		var turnURLs, stunURLs []string
		if arr, ok := payload["urls"].([]interface{}); ok {
			for _, u := range arr {
				if s, ok := u.(string); ok {
					turnURLs = append(turnURLs, s)
				}
			}
		}
		if arr, ok := payload["stun_urls"].([]interface{}); ok {
			for _, u := range arr {
				if s, ok := u.(string); ok {
					stunURLs = append(stunURLs, s)
				}
			}
		}
		if c.handler != nil {
			c.handler.OnTurnCredentials(username, password, turnURLs, stunURLs, ttl)
		}

	case TypeError:
		payload, _ := msg.Payload.(map[string]interface{})
		code := 0
		msgText := ""
		if v, ok := payload["code"].(float64); ok {
			code = int(v)
		}
		if v, ok := payload["message"].(string); ok {
			msgText = v
		}
		slog.Error("[signaling] Server error", "code", code, "msg", msgText)
		if c.handler != nil {
			c.handler.OnError(code, msgText)
		}
	}
}
