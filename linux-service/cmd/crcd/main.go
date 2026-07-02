package main

import (
	"fmt"
	"os"

	"github.com/crossremotecontrol/linux-viewer/internal/config"
	"github.com/crossremotecontrol/linux-viewer/internal/daemon"
	"github.com/crossremotecontrol/linux-viewer/internal/logger"
)

func main() {
	cfgPath := "/etc/crc/config.json"
	debugFlag := false

	// 简单 flag 解析 (避免依赖 flag 库的复杂行为)
	args := os.Args[1:]
	var positional []string
	for i := 0; i < len(args); i++ {
		switch args[i] {
		case "--config":
			if i+1 < len(args) {
				cfgPath = args[i+1]
				i++
			}
		case "--debug":
			debugFlag = true
		default:
			positional = append(positional, args[i])
		}
	}

	if len(positional) == 0 {
		fmt.Fprintf(os.Stderr, "Usage: crcd [--config path] [--debug] [run|stop|status|connect <peer_id>]\n")
		os.Exit(1)
	}

	cmd := positional[0]

	switch cmd {
	case "run":
		cfg, err := config.Load(cfgPath)
		if err != nil {
			fmt.Fprintf(os.Stderr, "Failed to load config: %v\n", err)
			os.Exit(1)
		}
		if debugFlag {
			cfg.LogLevel = "debug"
		}
		logger.Init(cfg.LogLevel, cfg.LogPath, debugFlag)
		daemon.Run(cfg)

	case "stop":
		daemon.Stop()

	case "status":
		daemon.Status()

	case "connect":
		if len(positional) < 2 {
			fmt.Fprintf(os.Stderr, "Usage: crcd connect <peer_device_id> [pin]\n")
			os.Exit(1)
		}
		pin := ""
		if len(positional) >= 3 {
			pin = positional[2]
		}
		daemon.SendCommand("connect", map[string]string{
			"peer_id": positional[1],
			"pin":     pin,
		})

	default:
		fmt.Fprintf(os.Stderr, "Unknown command: %s\n", cmd)
		os.Exit(1)
	}
}
