package auth

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"log/slog"
	"net/http"
	"time"
)

// TokenPair 登录响应
type TokenPair struct {
	AccessToken  string `json:"access_token"`
	RefreshToken string `json:"refresh_token"`
	ExpiresIn    int    `json:"expires_in"`
}

// Login 通过用户名密码登录，返回 JWT token pair
func Login(apiURL, username, password string) (*TokenPair, error) {
	body, _ := json.Marshal(map[string]string{
		"username": username,
		"password": password,
	})

	url := apiURL + "/api/auth/login"
	slog.Info("[auth] Logging in", "url", url, "username", username)

	resp, err := http.Post(url, "application/json", bytes.NewReader(body))
	if err != nil {
		return nil, fmt.Errorf("login request: %w", err)
	}
	defer resp.Body.Close()

	respBody, _ := io.ReadAll(resp.Body)

	if resp.StatusCode != 200 {
		return nil, fmt.Errorf("login failed (HTTP %d): %s", resp.StatusCode, string(respBody))
	}

	var token TokenPair
	if err := json.Unmarshal(respBody, &token); err != nil {
		return nil, fmt.Errorf("parse login response: %w", err)
	}

	slog.Info("[auth] Login success",
		"username", username,
		"expires_in", token.ExpiresIn)
	return &token, nil
}

// Refresh 用 refresh_token 换取新的 access_token
func Refresh(apiURL, refreshToken string) (*TokenPair, error) {
	body, _ := json.Marshal(map[string]string{
		"refresh_token": refreshToken,
	})

	url := apiURL + "/api/auth/refresh"
	resp, err := http.Post(url, "application/json", bytes.NewReader(body))
	if err != nil {
		return nil, fmt.Errorf("refresh request: %w", err)
	}
	defer resp.Body.Close()

	respBody, _ := io.ReadAll(resp.Body)

	if resp.StatusCode != 200 {
		return nil, fmt.Errorf("refresh failed (HTTP %d): %s", resp.StatusCode, string(respBody))
	}

	var token TokenPair
	if err := json.Unmarshal(respBody, &token); err != nil {
		return nil, fmt.Errorf("parse refresh response: %w", err)
	}

	slog.Info("[auth] Token refreshed", "expires_in", token.ExpiresIn)
	return &token, nil
}

// TokenManager 管理 JWT 生命周期 — 登录、自动刷新
type TokenManager struct {
	apiURL       string
	username     string
	password     string
	refreshToken string
	accessToken  string
	expiresAt    time.Time
}

// NewTokenManager 创建 token 管理器
func NewTokenManager(apiURL, username, password string) *TokenManager {
	return &TokenManager{
		apiURL:   apiURL,
		username: username,
		password: password,
	}
}

// GetAccessToken 获取当前有效的 access_token，过期时自动刷新
func (tm *TokenManager) GetAccessToken() (string, error) {
	// 首次登录
	if tm.accessToken == "" {
		return tm.doLogin()
	}

	// 还有 5 分钟以上才过期，直接返回
	if time.Now().Add(5 * time.Minute).Before(tm.expiresAt) {
		return tm.accessToken, nil
	}

	// 尝试 refresh
	if tm.refreshToken != "" {
		token, err := Refresh(tm.apiURL, tm.refreshToken)
		if err == nil {
			tm.accessToken = token.AccessToken
			tm.refreshToken = token.RefreshToken
			tm.expiresAt = time.Now().Add(time.Duration(token.ExpiresIn) * time.Second)
			return tm.accessToken, nil
		}
		slog.Warn("[auth] Token refresh failed, re-logging in", "err", err)
	}

	// refresh 失败，重新登录
	return tm.doLogin()
}

// Invalidate 标记 token 失效 (收到 -5001 错误时调用)
func (tm *TokenManager) Invalidate() {
	tm.accessToken = ""
}

// DeviceInfo 设备注册信息
type DeviceInfo struct {
	DeviceID     string `json:"device_id"`
	Name         string `json:"name"`
	Platform     string `json:"platform"`
	Hostname     string `json:"hostname"`
	AgentVersion string `json:"agent_version"`
}

// RegisterDevice 向服务器注册设备，已存在则更新
func RegisterDevice(apiURL, accessToken string, info DeviceInfo) error {
	body, _ := json.Marshal(info)

	url := apiURL + "/api/devices/register"
	slog.Info("[auth] Registering device", "url", url, "device_id", info.DeviceID)

	req, err := http.NewRequest("POST", url, bytes.NewReader(body))
	if err != nil {
		return fmt.Errorf("create request: %w", err)
	}
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("Authorization", "Bearer "+accessToken)

	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		return fmt.Errorf("register request: %w", err)
	}
	defer resp.Body.Close()

	respBody, _ := io.ReadAll(resp.Body)

	if resp.StatusCode != 201 && resp.StatusCode != 200 {
		return fmt.Errorf("register failed (HTTP %d): %s", resp.StatusCode, string(respBody))
	}

	slog.Info("[auth] Device registered", "device_id", info.DeviceID)
	return nil
}

func (tm *TokenManager) doLogin() (string, error) {
	token, err := Login(tm.apiURL, tm.username, tm.password)
	if err != nil {
		return "", err
	}
	tm.accessToken = token.AccessToken
	tm.refreshToken = token.RefreshToken
	tm.expiresAt = time.Now().Add(time.Duration(token.ExpiresIn) * time.Second)
	return tm.accessToken, nil
}
