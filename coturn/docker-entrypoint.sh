#!/bin/sh
# ============================================
# Coturn 容器入口脚本
# 使用 sed 将环境变量注入 turnserver.conf
# （coturn 镜像基于 Alpine，不含 envsubst，用 sed 替代）
# ============================================

sed \
  -e "s|\${TURN_PORT:-3478}|${TURN_PORT:-3478}|g" \
  -e "s|\${TURN_EXTERNAL_IP}|${TURN_EXTERNAL_IP}|g" \
  -e "s|\${TURN_AUTH_SECRET}|${TURN_AUTH_SECRET}|g" \
  -e "s|\${TURN_RELAY_MIN:-49160}|${TURN_RELAY_MIN:-49160}|g" \
  -e "s|\${TURN_RELAY_MAX:-49199}|${TURN_RELAY_MAX:-49199}|g" \
  /etc/coturn/turnserver.conf.template \
  > /tmp/turnserver.conf

exec turnserver -c /tmp/turnserver.conf
