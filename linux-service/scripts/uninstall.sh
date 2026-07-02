#!/usr/bin/env bash
set -euo pipefail

# ============================================================
# CrossRemoteControl Linux Viewer — 卸载脚本
# ============================================================

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'
info()  { echo -e "${GREEN}[+]${NC} $*"; }
warn()  { echo -e "${YELLOW}[!]${NC} $*"; }

if [[ $EUID -ne 0 ]]; then
    echo -e "${RED}[x]${NC} 请用 root 运行此脚本 (sudo ./uninstall.sh)"
    exit 1
fi

echo ""
echo "===================================="
echo "  CRC Linux Viewer — 卸载"
echo "===================================="
echo ""

# 1. 停止并禁用服务
info "停止服务..."
systemctl stop  crcd 2>/dev/null || true
systemctl disable crcd 2>/dev/null || true
rm -f /etc/systemd/system/crcd.service
systemctl daemon-reload

# 2. 删除二进制
info "删除二进制..."
rm -f /usr/local/bin/crcd

# 3. 删除运行时文件
info "删除运行时文件..."
rm -f /var/run/crc.pid
rm -f /var/run/crc.sock

# 4. 询问是否清理用户
if id crc &>/dev/null; then
    read -r -p "删除 crc 用户及 home 目录? [y/N] " answer
    if [[ "$answer" =~ ^[Yy]$ ]]; then
        userdel -r crc 2>/dev/null || true
        info "用户 crc 已删除"
    else
        warn "保留用户 crc"
    fi
fi

# 5. 询问是否清理配置和日志
echo ""
read -r -p "删除配置和日志目录? [y/N] " answer
if [[ "$answer" =~ ^[Yy]$ ]]; then
    rm -rf /etc/crc
    rm -rf /var/log/crc
    info "已删除 /etc/crc /var/log/crc"
else
    warn "保留 /etc/crc /var/log/crc"
fi

echo ""
info "卸载完成"
