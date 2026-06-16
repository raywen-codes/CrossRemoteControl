package webrtc

import (
	"encoding/binary"
	"encoding/json"
	"fmt"
)

// ── 帧类型 ──────────────────────────────────────────────────
const (
	// 控制帧 0x00–0x0F
	TypePing = 0x00
	TypePong = 0x01

	// 认证帧 0x10–0x1F
	TypeAuthCreds  = 0x10
	TypeAuthResult = 0x11

	// 终端数据帧 0x20–0x2F
	TypeTermData   = 0x20
	TypeTermResize = 0x21
	TypeTermSignal = 0x22

	// 终端生命周期帧 0x30–0x3F
	TypeTermOpen   = 0x30
	TypeTermOpened = 0x31
	TypeTermClose  = 0x32
	TypeTermClosed = 0x33
)

// ── term_id 保留值 ──────────────────────────────────────────
const (
	TermReserved = 0x0000 // 保留（不分配）
	TermSession  = 0xFFFF // session 级帧
)

// ── 协议常量 ────────────────────────────────────────────────
const (
	Version1        = 1
	HeaderSize      = 7 // type(1) + vers(1) + term_id(2) + pay_len(2) + attr_len(1)
	MaxPayloadSize  = 65535
	MaxAttrSize     = 255
)

// ── 属性 Tag ────────────────────────────────────────────────
const (
	AttrSeq         = 0x01 // uint32 BE
	AttrAck         = 0x02 // uint32 BE
	AttrTimestamp   = 0x03 // uint64 BE (ms)
	AttrEncoding    = 0x04 // uint8: 0=raw, 1=UTF-8, 2=JSON, 3=CBOR
	AttrCompression = 0x05 // uint8: 0=none, 1=zstd, 2=lz4, 3=deflate
)

// ── 数据结构 ────────────────────────────────────────────────

// Attr 表示一个 TLV 属性
type Attr struct {
	Tag uint8
	Val []byte
}

// Frame 表示解析后的帧
type Frame struct {
	Type    uint8
	Version uint8
	TermID  uint16
	Attrs   []Attr
	Payload []byte
}

// FindAttr 在属性列表中查找 tag，返回值和是否存在
func (f Frame) FindAttr(tag uint8) ([]byte, bool) {
	for _, a := range f.Attrs {
		if a.Tag == tag {
			return a.Val, true
		}
	}
	return nil, false
}

// Seq 快捷获取 ATTR_SEQ
func (f Frame) Seq() (uint32, bool) {
	v, ok := f.FindAttr(AttrSeq)
	if !ok || len(v) < 4 {
		return 0, false
	}
	return binary.BigEndian.Uint32(v), true
}

// Ack 快捷获取 ATTR_ACK
func (f Frame) Ack() (uint32, bool) {
	v, ok := f.FindAttr(AttrAck)
	if !ok || len(v) < 4 {
		return 0, false
	}
	return binary.BigEndian.Uint32(v), true
}

// ── 解析 ────────────────────────────────────────────────────

// Parse 从原始字节解析 Frame
func Parse(raw []byte) (Frame, error) {
	if len(raw) < HeaderSize {
		return Frame{}, fmt.Errorf("frame too short: %d < %d", len(raw), HeaderSize)
	}

	typ     := raw[0]
	vers    := raw[1]
	termID  := binary.BigEndian.Uint16(raw[2:4])
	payLen  := binary.BigEndian.Uint16(raw[4:6])
	attrLen := int(raw[6])

	dataStart := HeaderSize + attrLen
	totalLen  := dataStart + int(payLen)

	var attrs []Attr
	if attrLen > 0 {
		attrEnd := HeaderSize + attrLen
		if attrEnd > len(raw) {
			attrEnd = len(raw)
		}
		attrBytes := raw[HeaderSize:attrEnd]
		attrs = parseAttrs(attrBytes)
	}

	var payload []byte
	if totalLen <= len(raw) {
		payload = raw[dataStart:totalLen]
	} else {
		payload = raw[dataStart:]
	}

	return Frame{
		Type:    typ,
		Version: vers,
		TermID:  termID,
		Attrs:   attrs,
		Payload: payload,
	}, nil
}

// parseAttrs 从原始字节解析 TLV 属性块
func parseAttrs(data []byte) []Attr {
	var attrs []Attr
	pos := 0
	for pos+2 <= len(data) {
		tag := data[pos]
		valLen := int(data[pos+1])
		pos += 2
		end := pos + valLen
		if end > len(data) {
			break
		}
		attrs = append(attrs, Attr{Tag: tag, Val: data[pos:end]})
		pos = end
	}
	return attrs
}

// ── 编码 ────────────────────────────────────────────────────

// Encode 将 Frame 编码为字节（通用入口）
func Encode(f Frame) []byte {
	return encodeFrame(f.Type, f.Version, f.TermID, f.Attrs, f.Payload)
}

// encodeFrame 核心编码函数
func encodeFrame(typ uint8, version uint8, termID uint16, attrs []Attr, payload []byte) []byte {
	attrBytes := encodeAttrs(attrs)
	attrLen := len(attrBytes)

	if len(payload) > MaxPayloadSize {
		payload = payload[:MaxPayloadSize]
	}

	totalLen := HeaderSize + attrLen + len(payload)
	frame := make([]byte, totalLen)

	frame[0] = typ
	frame[1] = version
	binary.BigEndian.PutUint16(frame[2:4], termID)
	binary.BigEndian.PutUint16(frame[4:6], uint16(len(payload)))
	frame[6] = uint8(attrLen)

	if attrLen > 0 {
		copy(frame[7:7+attrLen], attrBytes)
	}
	if len(payload) > 0 {
		copy(frame[7+attrLen:], payload)
	}

	return frame
}

// encodeAttrs 编码属性列表
func encodeAttrs(attrs []Attr) []byte {
	if len(attrs) == 0 {
		return nil
	}
	total := 0
	for _, a := range attrs {
		total += 2 + len(a.Val) // tag(1) + len(1) + value
	}
	buf := make([]byte, 0, total)
	for _, a := range attrs {
		buf = append(buf, a.Tag)
		buf = append(buf, uint8(len(a.Val)))
		buf = append(buf, a.Val...)
	}
	return buf
}

// ── 便捷构造函数 ─────────────────────────────────────────────

// --- 控制帧 ---

func EncodePing() []byte {
	return encodeFrame(TypePing, Version1, TermSession, nil, nil)
}

func EncodePong() []byte {
	return encodeFrame(TypePong, Version1, TermSession, nil, nil)
}

// --- 认证帧 ---

func EncodeAuthCreds(username, password string) []byte {
	payload, _ := json.Marshal(map[string]string{"user": username, "pwd": password})
	return encodeFrame(TypeAuthCreds, Version1, TermSession, nil, payload)
}

func EncodeAuthResult(ok bool, errMsg string) []byte {
	m := map[string]interface{}{"ok": ok}
	if !ok {
		m["error"] = errMsg
	}
	payload, _ := json.Marshal(m)
	return encodeFrame(TypeAuthResult, Version1, TermSession, nil, payload)
}

// --- 终端数据帧 ---

func EncodeTermData(termID uint16, data []byte) []byte {
	return encodeFrame(TypeTermData, Version1, termID, nil, data)
}

func EncodeTermResize(termID uint16, cols, rows int) []byte {
	payload, _ := json.Marshal(map[string]int{"cols": cols, "rows": rows})
	return encodeFrame(TypeTermResize, Version1, termID, nil, payload)
}

func EncodeTermSignal(termID uint16, signal string) []byte {
	payload, _ := json.Marshal(map[string]string{"signal": signal})
	return encodeFrame(TypeTermSignal, Version1, termID, nil, payload)
}

// --- 终端生命周期帧 ---

func EncodeTermOpen(cols, rows int) []byte {
	payload, _ := json.Marshal(map[string]int{"cols": cols, "rows": rows})
	return encodeFrame(TypeTermOpen, Version1, TermSession, nil, payload)
}

func EncodeTermOpened(termID uint16, cols, rows int) []byte {
	payload, _ := json.Marshal(map[string]interface{}{
		"term_id": termID,
		"cols":    cols,
		"rows":    rows,
	})
	return encodeFrame(TypeTermOpened, Version1, termID, nil, payload)
}

func EncodeTermClose(termID uint16) []byte {
	return encodeFrame(TypeTermClose, Version1, termID, nil, nil)
}

func EncodeTermClosed(termID uint16, reason string) []byte {
	payload, _ := json.Marshal(map[string]string{"reason": reason})
	return encodeFrame(TypeTermClosed, Version1, termID, nil, payload)
}

// ── Payload 解析辅助 ────────────────────────────────────────

// AsAuthCreds 解析 AUTH_CREDS payload
func (f Frame) AsAuthCreds() (username, password string, err error) {
	var creds struct {
		Username string `json:"user"`
		Password string `json:"pwd"`
	}
	if err := json.Unmarshal(f.Payload, &creds); err != nil {
		return "", "", err
	}
	return creds.Username, creds.Password, nil
}

// AsAuthResult 解析 AUTH_RESULT payload
func (f Frame) AsAuthResult() (ok bool, errMsg string) {
	var result struct {
		Ok    bool   `json:"ok"`
		Error string `json:"error,omitempty"`
	}
	if err := json.Unmarshal(f.Payload, &result); err != nil {
		return false, err.Error()
	}
	return result.Ok, result.Error
}

// AsResize 解析 resize payload
func (f Frame) AsResize() (cols, rows int, err error) {
	var resize struct {
		Cols int `json:"cols"`
		Rows int `json:"rows"`
	}
	if err := json.Unmarshal(f.Payload, &resize); err != nil {
		return 0, 0, err
	}
	return resize.Cols, resize.Rows, nil
}

// AsSignal 解析 signal payload
func (f Frame) AsSignal() (signal string, err error) {
	var s struct {
		Signal string `json:"signal"`
	}
	if err := json.Unmarshal(f.Payload, &s); err != nil {
		return "", err
	}
	return s.Signal, nil
}

// AsTermOpen 解析 TERM_OPEN payload
func (f Frame) AsTermOpen() (cols, rows int, err error) {
	var open struct {
		Cols int `json:"cols"`
		Rows int `json:"rows"`
	}
	if err := json.Unmarshal(f.Payload, &open); err != nil {
		return 0, 0, err
	}
	return open.Cols, open.Rows, nil
}

// AsTermOpened 解析 TERM_OPENED payload
func (f Frame) AsTermOpened() (termID uint16, cols, rows int, err error) {
	var opened struct {
		TermID uint16 `json:"term_id"`
		Cols   int    `json:"cols"`
		Rows   int    `json:"rows"`
	}
	if err := json.Unmarshal(f.Payload, &opened); err != nil {
		return 0, 0, 0, err
	}
	return opened.TermID, opened.Cols, opened.Rows, nil
}

// AsTermClosed 解析 TERM_CLOSED payload
func (f Frame) AsTermClosed() (reason string) {
	var closed struct {
		Reason string `json:"reason"`
	}
	if err := json.Unmarshal(f.Payload, &closed); err != nil {
		return "unknown"
	}
	return closed.Reason
}
