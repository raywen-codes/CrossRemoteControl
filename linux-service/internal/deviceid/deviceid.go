package deviceid

import (
	"crypto/sha256"
	"fmt"
	"os"
	"strings"
)

// MachineIDPaths 默认的 machine-id 查找路径 (systemd)
var MachineIDPaths = []string{
	"/etc/machine-id",
	"/var/lib/dbus/machine-id",
}

// Generate 生成稳定的 9 位数字设备 ID
// 算法与 Windows Agent 一致: SHA-256(machine_id) → 提取数字字符 → 9 位
// debug=true 时在哈希输入追加 salt 以产生不同的 ID
func Generate(machineIDPath string, debug bool) (int, error) {
	data, err := os.ReadFile(machineIDPath)
	if err != nil {
		return 0, fmt.Errorf("read machine-id: %w", err)
	}

	input := strings.TrimSpace(string(data))
	if debug {
		input += ":debug:1"
	}

	hash := sha256.Sum256([]byte(input))
	hashHex := fmt.Sprintf("%x", hash)

	// 从哈希十六进制中提取数字字符
	var digits []byte
	for _, ch := range hashHex {
		if ch >= '0' && ch <= '9' {
			digits = append(digits, byte(ch))
			if len(digits) >= 9 {
				break
			}
		}
	}

	// 数字不够时用字母映射补充 (a=0, b=1, ..., j=9)
	if len(digits) < 9 {
		for _, ch := range hashHex {
			if ch >= 'a' && ch <= 'j' {
				digits = append(digits, byte('0'+ch-'a'))
				if len(digits) >= 9 {
					break
				}
			}
		}
	}

	var result int
	fmt.Sscanf(string(digits[:9]), "%d", &result)
	return result, nil
}

// FindMachineID 在默认路径中查找 machine-id 文件
func FindMachineID() (string, error) {
	for _, p := range MachineIDPaths {
		if _, err := os.Stat(p); err == nil {
			return p, nil
		}
	}
	return "", fmt.Errorf("no machine-id file found (checked: %v)", MachineIDPaths)
}
