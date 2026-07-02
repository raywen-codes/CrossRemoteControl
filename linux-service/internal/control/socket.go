package control

import (
	"bufio"
	"encoding/json"
	"fmt"
	"log/slog"
	"net"
	"os"
	"sync"
)

// CommandHandler 处理 JSON-RPC 命令
type CommandHandler interface {
	HandleConnect(params map[string]interface{}) (interface{}, error)
	HandleDisconnect(params map[string]interface{}) (interface{}, error)
	HandleStatus(params map[string]interface{}) (interface{}, error)
	HandleListSessions(params map[string]interface{}) (interface{}, error)
}

// Server Unix domain socket 服务器
type Server struct {
	socketPath string
	handler    CommandHandler
	listener   net.Listener
	mu         sync.Mutex
	running    bool
}

// Request JSON-RPC 请求
type Request struct {
	Method string                 `json:"method"`
	Params map[string]interface{} `json:"params,omitempty"`
	ID     int                    `json:"id"`
}

// Response JSON-RPC 响应
type Response struct {
	ID     int         `json:"id"`
	Result interface{} `json:"result,omitempty"`
	Error  *RPCError   `json:"error,omitempty"`
}

// RPCError JSON-RPC 错误
type RPCError struct {
	Code    int    `json:"code"`
	Message string `json:"message"`
}

// NewServer 创建 Unix socket 控制服务器
func NewServer(socketPath string, handler CommandHandler) *Server {
	return &Server{
		socketPath: socketPath,
		handler:    handler,
	}
}

// Start 启动 Unix socket 监听
func (s *Server) Start() error {
	s.mu.Lock()
	defer s.mu.Unlock()

	os.Remove(s.socketPath)

	listener, err := net.Listen("unix", s.socketPath)
	if err != nil {
		return fmt.Errorf("listen unix socket: %w", err)
	}

	if err := os.Chmod(s.socketPath, 0660); err != nil {
		slog.Warn("[control] Failed to chmod socket", "err", err)
	}

	s.listener = listener
	s.running = true

	slog.Info("[control] Unix socket listening", "path", s.socketPath)

	go s.acceptLoop()
	return nil
}

// Stop 停止服务器
func (s *Server) Stop() {
	s.mu.Lock()
	defer s.mu.Unlock()

	if s.running {
		s.running = false
		if s.listener != nil {
			s.listener.Close()
		}
		os.Remove(s.socketPath)
	}
}

func (s *Server) acceptLoop() {
	for {
		conn, err := s.listener.Accept()
		if err != nil {
			if s.running {
				slog.Error("[control] Accept error", "err", err)
			}
			return
		}
		go s.handleConn(conn)
	}
}

func (s *Server) handleConn(conn net.Conn) {
	defer conn.Close()

	scanner := bufio.NewScanner(conn)
	for scanner.Scan() {
		line := scanner.Bytes()

		var req Request
		if err := json.Unmarshal(line, &req); err != nil {
			s.sendError(conn, -32700, "Parse error", 0)
			continue
		}

		slog.Info("[control] Request", "method", req.Method, "id", req.ID)

		resp := s.handleRequest(&req)
		data, _ := json.Marshal(resp)
		data = append(data, '\n')
		conn.Write(data)
	}
}

func (s *Server) handleRequest(req *Request) *Response {
	var result interface{}
	var rpcErr *RPCError

	switch req.Method {
	case "connect":
		res, err := s.handler.HandleConnect(req.Params)
		if err != nil {
			rpcErr = &RPCError{Code: -1, Message: err.Error()}
		} else {
			result = res
		}

	case "disconnect":
		res, err := s.handler.HandleDisconnect(req.Params)
		if err != nil {
			rpcErr = &RPCError{Code: -1, Message: err.Error()}
		} else {
			result = res
		}

	case "status":
		res, err := s.handler.HandleStatus(req.Params)
		if err != nil {
			rpcErr = &RPCError{Code: -1, Message: err.Error()}
		} else {
			result = res
		}

	case "list_sessions":
		res, err := s.handler.HandleListSessions(req.Params)
		if err != nil {
			rpcErr = &RPCError{Code: -1, Message: err.Error()}
		} else {
			result = res
		}

	default:
		rpcErr = &RPCError{Code: -32601, Message: fmt.Sprintf("Unknown method: %s", req.Method)}
	}

	return &Response{
		ID:     req.ID,
		Result: result,
		Error:  rpcErr,
	}
}

func (s *Server) sendError(conn net.Conn, code int, msg string, id int) {
	resp := Response{
		ID:    id,
		Error: &RPCError{Code: code, Message: msg},
	}
	data, _ := json.Marshal(resp)
	data = append(data, '\n')
	conn.Write(data)
}
