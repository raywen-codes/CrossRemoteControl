package signaling

import "encoding/json"

// 消息类型常量 — 与 server/src/ws/signaling.js 对齐
const (
	TypeRegister        = "register"
	TypeRegistered      = "registered"
	TypeRoomCreated     = "room_created"
	TypeJoinRoom        = "join_room"
	TypePeerJoined      = "peer_joined"
	TypeSDPOffer        = "sdp_offer"
	TypeSDPAnswer       = "sdp_answer"
	TypeICECandidate    = "ice_candidate"
	TypeLeaveRoom       = "leave_room"
	TypePeerLeft        = "peer_left"
	TypeRoomLeft        = "room_left"
	TypeUpdatePin       = "update_pin"
	TypePinUpdated      = "pin_updated"
	TypeRequestTurn     = "request_turn"
	TypeTurnCredentials = "turn_credentials"
	TypeConnectionStats = "connection_stats"
	TypeError           = "error"
)

// Message 信令消息通用结构
type Message struct {
	Type    string      `json:"type"`
	Seq     int         `json:"seq,omitempty"`
	Payload interface{} `json:"payload,omitempty"`
}

// --- Payload 结构 ---

// RegisterPayload 注册消息
type RegisterPayload struct {
	DeviceID string `json:"device_id"`
	Token    string `json:"token,omitempty"`
	PIN      string `json:"pin,omitempty"`
}

// JoinRoomPayload 加入房间
type JoinRoomPayload struct {
	RoomID string `json:"room_id"`
	PIN    string `json:"pin,omitempty"`
}

// SDPPayload SDP 消息
type SDPPayload struct {
	RoomID     string `json:"room_id"`
	SDP        string `json:"sdp"`
	FromDevice string `json:"from_device,omitempty"`
}

// ICEPayload ICE candidate
type ICEPayload struct {
	RoomID     string `json:"room_id"`
	Candidate  string `json:"candidate"`
	Mid        string `json:"mid"`
	FromDevice string `json:"from_device,omitempty"`
}

// ConnectionStatsPayload 连接统计上报
type ConnectionStatsPayload struct {
	DeviceID     string `json:"device_id"`
	PeerDeviceID string `json:"peer_device_id"`
	ViaRelay     int    `json:"via_relay"`
	BytesSent    int64  `json:"bytes_sent"`
	BytesRecv    int64  `json:"bytes_recv"`
}

// NewMessage 创建带 payload 的消息
func NewMessage(msgType string, payload interface{}) Message {
	return Message{Type: msgType, Payload: payload}
}

// Marshal 序列化为 JSON bytes
func (m *Message) Marshal() ([]byte, error) {
	return json.Marshal(m)
}

// UnmarshalMessage 从 JSON bytes 解析消息
func UnmarshalMessage(data []byte) (*Message, error) {
	var msg Message
	if err := json.Unmarshal(data, &msg); err != nil {
		return nil, err
	}
	return &msg, nil
}
