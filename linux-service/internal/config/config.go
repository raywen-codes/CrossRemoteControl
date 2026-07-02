package config

import (
	"encoding/json"
	"fmt"
	"net/url"
	"os"
	"strings"
)

// Config 包含 linux_viewer 的所有配置项
type Config struct {
	// 认证 — 用户名密码自动调用 /api/auth/login 换取 JWT，优先级高于 jwt_token
	Username string `json:"username"`
	Password string `json:"password"`

	// Signaling — 也可直接提供 JWT (手动获取后填入)
	ServerURL string `json:"server_url"`
	JWTToken  string `json:"jwt_token"`

	// SSH proxy — 凭据由远程控制端通过 shell DataChannel 提供
	SSHHost string `json:"ssh_host"`
	SSHPort int    `json:"ssh_port"`

	// Daemon
	PidFile    string `json:"pid_file"`
	SocketPath string `json:"socket_path"`
	LogLevel   string `json:"log_level"`
	LogPath    string `json:"log_path"`
	DefaultPIN string `json:"default_pin"`

	// ICE servers — 由信令服务器动态下发 (request_turn)
	// 仅调试场景手动填写，生产环境留空
	ICEServers []string `json:"ice_servers"`
}

// DefaultConfig 返回带合理默认值的配置
func DefaultConfig() *Config {
	return &Config{
		ServerURL:  "wss://localhost:3000/ws",
		SSHHost:    "localhost",
		SSHPort:    22,
		PidFile:    "/var/run/crc.pid",
		SocketPath: "/var/run/crc.sock",
		LogLevel:   "info",
		LogPath:    "/var/log/crc/crc.log",
	}
}

// Load 从 JSON 文件加载配置，文件不存在时使用默认值
func Load(path string) (*Config, error) {
	cfg := DefaultConfig()

	data, err := os.ReadFile(path)
	if err != nil {
		if os.IsNotExist(err) {
			return cfg, nil
		}
		return nil, fmt.Errorf("read config: %w", err)
	}

	if err := json.Unmarshal(data, cfg); err != nil {
		return nil, fmt.Errorf("parse config: %w", err)
	}

	return cfg, nil
}

// Validate 验证必填配置项
func (c *Config) Validate() error {
	if c.ServerURL == "" {
		return fmt.Errorf("server_url is required")
	}
	if c.SSHHost == "" {
		return fmt.Errorf("ssh_host is required")
	}
	if c.SSHPort <= 0 || c.SSHPort > 65535 {
		return fmt.Errorf("ssh_port must be in range 1-65535")
	}
	if c.Username == "" && c.JWTToken == "" {
		return fmt.Errorf("must provide either username+password or jwt_token")
	}
	if c.Username != "" && c.Password == "" {
		return fmt.Errorf("password is required when username is set")
	}
	return nil
}

// ApiURL 从 ServerURL 推导出 REST API 的 base URL
// wss://host:3000/ws → https://host:3000
// ws://host:3000/ws  → http://host:3000
func (c *Config) ApiURL() string {
	u, err := url.Parse(c.ServerURL)
	if err != nil {
		return ""
	}
	scheme := "http"
	if strings.HasPrefix(c.ServerURL, "wss") || strings.HasPrefix(c.ServerURL, "https") {
		scheme = "https"
	}
	return fmt.Sprintf("%s://%s", scheme, u.Host)
}
