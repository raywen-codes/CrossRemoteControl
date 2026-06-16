package logger

import (
	"io"
	"log/slog"
	"os"
	"path/filepath"
)

// Init 初始化结构化日志。
// debug=true 时同时输出到 stderr 和文件；否则只输出到文件（或 stderr 没配文件时）。
func Init(level, path string, debug bool) {
	var lvl slog.Level
	switch level {
	case "debug":
		lvl = slog.LevelDebug
	case "warn":
		lvl = slog.LevelWarn
	case "error":
		lvl = slog.LevelError
	default:
		lvl = slog.LevelInfo
	}

	opts := &slog.HandlerOptions{Level: lvl}

	var handler slog.Handler

	if path != "" {
		dir := filepath.Dir(path)
		os.MkdirAll(dir, 0755)
		f, err := os.OpenFile(path, os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0644)
		if err != nil {
			handler = slog.NewTextHandler(os.Stderr, opts)
		} else if debug {
			// debug 模式: 同时输出到文件和 stderr
			handler = slog.NewTextHandler(io.MultiWriter(os.Stderr, f), opts)
		} else {
			handler = slog.NewTextHandler(f, opts)
		}
	} else {
		handler = slog.NewTextHandler(os.Stderr, opts)
	}

	slog.SetDefault(slog.New(handler))
}
