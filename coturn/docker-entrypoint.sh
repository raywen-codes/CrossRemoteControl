#!/bin/sh
# ============================================
# Coturn 容器入口脚本
# 使用 envsubst 将 .env 中的变量注入 turnserver.conf
# ============================================

# 仅替换显式列出的变量，避免误伤其他含 $ 的配置行
ENVSUBST_VARS='$TURN_PORT $TURN_EXTERNAL_IP $TURN_AUTH_SECRET $TURN_RELAY_MIN $TURN_RELAY_MAX'

envsubst "$ENVSUBST_VARS" \
  < /etc/coturn/turnserver.conf.template \
  > /etc/coturn/turnserver.conf

exec turnserver -c /etc/coturn/turnserver.conf
