#!/usr/bin/env bash
set -euo pipefail

# ============================================================
# CrossRemoteControl Linux Viewer — 一键安装脚本
# 用法:
#   ./install.sh                              # 交互式安装
#   ./install.sh --server wss://x:3000/ws --token <jwt>
#   ./install.sh --uninstall                  # 卸载
# ============================================================

BINARY_NAME="crcd"
INSTALL_BIN="/usr/local/bin/${BINARY_NAME}"
CONFIG_DIR="/etc/crc"
CONFIG_FILE="${CONFIG_DIR}/config.json"
LOG_DIR="/var/log/crc"
LOG_FILE="${LOG_DIR}/crc.log"
SERVICE_FILE="/etc/systemd/system/${BINARY_NAME}.service"
SERVICE_NAME="${BINARY_NAME}"
PID_FILE="/var/run/crc.pid"
SOCK_FILE="/var/run/crc.sock"
RUN_USER="crc"
RUN_GROUP="crc"

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'
info()  { echo -e "${GREEN}[+]${NC} $*"; }
warn()  { echo -e "${YELLOW}[!]${NC} $*"; }
error() { echo -e "${RED}[x]${NC} $*" >&2; }

require_root() {
    if [[ $EUID -ne 0 ]]; then
        error "请用 root 运行此脚本 (sudo ./install.sh)"
        exit 1
    fi
}

# ---- 卸载 ----
do_uninstall() {
    require_root
    info "卸载 ${SERVICE_NAME}..."

    systemctl stop  "${SERVICE_NAME}" 2>/dev/null || true
    systemctl disable "${SERVICE_NAME}" 2>/dev/null || true
    rm -f "${SERVICE_FILE}"
    systemctl daemon-reload

    rm -f "${INSTALL_BIN}"
    rm -f "${PID_FILE}" "${SOCK_FILE}"

    if id "${RUN_USER}" &>/dev/null; then
        warn "保留用户 ${RUN_USER}（如需删除: userdel -r ${RUN_USER}）"
    fi

    info "卸载完成。配置目录保留: ${CONFIG_DIR}"
    info "如需彻底清理: rm -rf ${CONFIG_DIR} ${LOG_DIR}"
}

# ---- 解析参数 ----
SERVER_URL=""
USERNAME=""
PASSWORD=""
ACTION="install"
CREATE_USER="no"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --server)    SERVER_URL="$2"; shift 2 ;;
        --username)  USERNAME="$2";  shift 2 ;;
        --password)  PASSWORD="$2";  shift 2 ;;
        --create-user) CREATE_USER="yes"; shift ;;
        --uninstall) ACTION="uninstall"; shift ;;
        -h|--help)
            echo "用法: $0 [选项]"
            echo ""
            echo "安装:"
            echo "  --server <url>        信令服务器地址 (wss://host:3000/ws)"
            echo "  --username <user>     Web Console 登录用户名"
            echo "  --password <pass>     登录密码"
            echo "  --create-user         创建专用 crc 用户"
            echo ""
            echo "卸载:"
            echo "  --uninstall"
            exit 0
            ;;
        *) error "未知参数: $1"; exit 1 ;;
    esac
done

if [[ "$ACTION" == "uninstall" ]]; then
    do_uninstall
    exit 0
fi

require_root

# ---- 1. 检查前置条件 ----
info "检查环境..."

if ! command -v sshd &>/dev/null && ! systemctl is-active --quiet sshd 2>/dev/null; then
    warn "sshd 未运行，请确保 OpenSSH server 已安装且运行"
fi

if [[ ! -f "${INSTALL_BIN}" ]] && [[ ! -f "./${BINARY_NAME}" ]]; then
    error "找不到 crcd 二进制文件"
    error "请将 ${BINARY_NAME} 放在当前目录或 ${INSTALL_BIN}"
    exit 1
fi

# ---- 2. 安装二进制 ----
info "安装二进制..."
if [[ -f "./${BINARY_NAME}" ]]; then
    cp "./${BINARY_NAME}" "${INSTALL_BIN}"
else
    warn "使用已有二进制: ${INSTALL_BIN}"
fi
chmod 755 "${INSTALL_BIN}"

# ---- 3. 创建运行用户 ----
if [[ "$CREATE_USER" == "yes" ]]; then
    if ! id "${RUN_USER}" &>/dev/null; then
        info "创建系统用户: ${RUN_USER}"
        useradd -r -s /bin/bash -m -d "/home/${RUN_USER}" "${RUN_USER}"
    else
        info "用户 ${RUN_USER} 已存在"
    fi

else
    RUN_USER="root"
fi

# ---- 4. 创建目录和配置 ----
info "创建目录..."
mkdir -p "${CONFIG_DIR}" "${LOG_DIR}"
chmod 750 "${CONFIG_DIR}"
chmod 755 "${LOG_DIR}"

if [[ -n "$RUN_USER" ]]; then
    chown "${RUN_USER}:${RUN_GROUP}" "${LOG_DIR}" 2>/dev/null || true
fi

if [[ ! -f "${CONFIG_FILE}" ]]; then
    info "生成配置文件..."

    # 交互式收集缺失参数
    if [[ -z "$SERVER_URL" ]]; then
        read -r -p "信令服务器地址 (如 wss://your-server:3000/ws): " SERVER_URL
    fi
    if [[ -z "$USERNAME" ]]; then
        read -r -p "Web Console 用户名: " USERNAME
    fi
    if [[ -z "$PASSWORD" ]]; then
        read -r -s -p "Web Console 密码: " PASSWORD
        echo
    fi

    cat > "${CONFIG_FILE}" << EOF
{
    "server_url": "${SERVER_URL}",
    "username": "${USERNAME}",
    "password": "${PASSWORD}",
    "ssh_host": "localhost",
    "ssh_port": 22,
    "pid_file": "${PID_FILE}",
    "socket_path": "${SOCK_FILE}",
    "log_level": "info",
    "log_path": "${LOG_FILE}",
    "default_pin": "",
    "ice_servers": []
}
EOF
    chmod 640 "${CONFIG_FILE}"
    info "配置已写入 ${CONFIG_FILE}"
else
    info "配置文件已存在，跳过创建: ${CONFIG_FILE}"
fi

# ---- 5. 安装 systemd 服务 ----
info "安装 systemd 服务..."

cat > "${SERVICE_FILE}" << EOF
[Unit]
Description=CrossRemoteControl Linux Viewer Daemon
After=network-online.target sshd.service
Wants=network-online.target

[Service]
Type=simple
ExecStart=${INSTALL_BIN} run
ExecStop=${INSTALL_BIN} stop
Restart=on-failure
RestartSec=5
StandardOutput=journal
StandardError=journal
SyslogIdentifier=${BINARY_NAME}

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload

# ---- 6. 前台验证 ----
info "前台测试运行 (5 秒)..."
timeout 5 "${INSTALL_BIN}" run 2>&1 || true

# ---- 7. 启动服务 ----
info "启动服务..."
systemctl enable --now "${SERVICE_NAME}"

sleep 1

if systemctl is-active --quiet "${SERVICE_NAME}"; then
    info "============================================"
    info "  安装完成！"
    info "============================================"
    info ""
    info "  服务状态: systemctl status ${SERVICE_NAME}"
    info "  查看日志: journalctl -u ${SERVICE_NAME} -f"
    info "  配置文件: ${CONFIG_FILE}"
    info "  控制命令: ${INSTALL_BIN} status"
    info ""
else
    warn "服务启动失败，查看日志："
    journalctl -u "${SERVICE_NAME}" --no-pager -n 20
    exit 1
fi
