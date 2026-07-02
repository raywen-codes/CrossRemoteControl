const WebSocket = require('ws');
const crypto = require('crypto');
const deviceRegistry = require('./device_registry');
const roomManager = require('./room_manager');
const { verifyToken } = require('../services/auth_service');
const { getDb } = require('../db/connection');

function createWSServer(httpServer) {
    const wss = new WebSocket.Server({ server: httpServer, path: '/ws' });

    wss.on('connection', (ws) => {
        ws.device_id = null;
        ws.user_id = null;
        ws.isAlive = true;

        ws.on('message', (raw) => {
            try {
                const msg = JSON.parse(raw.toString());
                handleMessage(ws, msg);
            } catch (e) {
                ws.send(JSON.stringify({ type: 'error', payload: { code: -1, message: 'Invalid JSON' } }));
            }
        });

        ws.on('close', (code, reason) => {
            console.log(`[WS] close: device=${ws.device_id || 'unregistered'}, code=${code}, reason=${reason ? reason.toString() : 'none'}`);
            if (ws.device_id) {
                // 更新该设备相关的活跃连接状态
                try {
                    const db = getDb();
                    db.prepare(
                        'UPDATE connections SET status = ?, end_time = CURRENT_TIMESTAMP WHERE from_device_id = ? AND status = ?'
                    ).run('disconnected', ws.device_id, 'connected');
                    db.prepare(
                        'UPDATE connections SET status = ?, end_time = CURRENT_TIMESTAMP WHERE to_device_id = ? AND status = ?'
                    ).run('disconnected', ws.device_id, 'connected');
                } catch (e) {
                    console.error('Failed to update connection status on close:', e.message);
                }

                deviceRegistry.unregister(ws.device_id);
                // 更新 DB 中设备离线状态
                try {
                    const db = getDb();
                    db.prepare('UPDATE devices SET online_status = 0, last_online_at = CURRENT_TIMESTAMP WHERE device_id = ?')
                      .run(ws.device_id);
                } catch (e) {
                    console.error('Failed to update device offline status:', e.message);
                }

                // Remove device from all rooms where it's a guest
                for (const [roomId, r] of roomManager.rooms) {
                    if (r.guests.has(ws.device_id)) {
                        r.removeGuest(ws.device_id);
                        // Notify host
                        const host = deviceRegistry.get(r.host);
                        if (host) {
                            host.ws.send(JSON.stringify({
                                type: 'peer_left',
                                payload: { room_id: r.id, device_id: ws.device_id }
                            }));
                        }
                        // if (r.guestCount === 0) {
                        //     roomManager.removeRoom(r.id);
                        // }
                    }
                }

                // Clean up rooms hosted by this device
                const hostedRoom = roomManager.findByHost(ws.device_id);
                if (hostedRoom) {
                    for (const [deviceId, guest] of hostedRoom.guests) {
                        if (guest.ws && guest.ws.readyState === 1) {
                            guest.ws.send(JSON.stringify({
                                type: 'peer_left',
                                payload: { room_id: hostedRoom.id, device_id: ws.device_id }
                            }));
                        }
                    }
                    roomManager.removeRoom(hostedRoom.id);
                }
                console.log(`Device disconnected: ${ws.device_id}`);
            }
        });

        ws.on('pong', () => { ws.isAlive = true; });

        ws.on('error', (err) => {
            console.error(`[WS] error: device=${ws.device_id || 'unregistered'}, message=${err.message}`);
        });
    });

    // Heartbeat every 30 seconds
    const interval = setInterval(() => {
        wss.clients.forEach((ws) => {
            if (ws.isAlive === false) return ws.terminate();
            ws.isAlive = false;
            ws.ping();
        });
    }, 30000);

    wss.on('close', () => clearInterval(interval));

    // Cleanup stale rooms every 5 minutes
    // setInterval(() => roomManager.cleanupStale(10 * 60 * 1000), 5 * 60 * 1000);

    return wss;
}

function handleMessage(ws, msg) {
    switch (msg.type) {
    case 'register': {
        // 可选 JWT 验证：Agent 客户端携带 token 以关联用户身份
        const token = msg.payload.token;
        if (token) {
            try {
                const decoded = verifyToken(token);
                ws.user_id = decoded.id;
                ws.user_role = decoded.role;
                ws.username = decoded.username || '未知用户';
            } catch (e) {
                ws.send(JSON.stringify({ type: 'error', seq: msg.seq, payload: { code: -5001, message: 'Invalid or expired token' } }));
                return;
            }
        }

        deviceRegistry.register(ws, msg.payload);
        ws.device_id = msg.payload.device_id;

        // 更新 DB 中设备在线状态
        try {
            const db = getDb();
            const existing = db.prepare('SELECT id FROM devices WHERE device_id = ?').get(msg.payload.device_id);
            if (existing) {
                db.prepare('UPDATE devices SET online_status = 1, last_online_at = CURRENT_TIMESTAMP WHERE device_id = ?')
                  .run(msg.payload.device_id);
            }
        } catch (e) {
            console.error('Failed to update device online status:', e.message);
        }

        // 服务端自动为上线设备创建 room（PIN 由客户端在 register 中提供）
        const pin = msg.payload.pin || '';
        const room = roomManager.createRoom(msg.payload.device_id, pin);

        ws.send(JSON.stringify({ type: 'registered', seq: msg.seq, payload: { device_count: deviceRegistry.count(), room_id: room.id } }));

        // 通知 host 其 room 已就绪
        ws.send(JSON.stringify({ type: 'room_created', seq: msg.seq, payload: { room_id: room.id, pin: room.pin } }));

        console.log(`Device registered: ${msg.payload.device_id}, room auto-created: ${room.id}`);
        break;
    }

    case 'update_pin': {
        // Host 更新设备密码 → 同步更新 room PIN
        const room = roomManager.updatePin(ws.device_id, msg.payload.pin || '');
        if (room) {
            ws.send(JSON.stringify({ type: 'pin_updated', seq: msg.seq, payload: { room_id: room.id } }));
        } else {
            ws.send(JSON.stringify({ type: 'error', seq: msg.seq, payload: { code: -2001, message: 'No room found for this device' } }));
        }
        break;
    }

    case 'join_room': {
        // room_id 可能是房间 UUID，也可能是宿主设备 ID
        let room = roomManager.findRoom(msg.payload.room_id);
        if (!room) {
            room = roomManager.findByHost(msg.payload.room_id);
        }
        if (!room) {
            ws.send(JSON.stringify({ type: 'error', seq: msg.seq, payload: { code: -2001, message: 'Room not found' } }));
            return;
        }

        // 检查宿主设备是否仍然在线
        if (!deviceRegistry.isOnline(room.host)) {
            roomManager.removeRoom(room.id);
            ws.send(JSON.stringify({ type: 'error', seq: msg.seq, payload: { code: -2001, message: 'Host device is offline' } }));
            return;
        }

        if (room.pin && room.pin !== msg.payload.pin) {
            ws.send(JSON.stringify({ type: 'error', seq: msg.seq, payload: { code: -2003, message: 'Invalid PIN' } }));
            return;
        }

        // 查询宿主设备平台类型
        let hostPlatform = 'windows';
        try {
            const db2 = getDb();
            const hostDevice = db2.prepare('SELECT platform FROM devices WHERE device_id = ?').get(room.host);
            if (hostDevice) hostPlatform = hostDevice.platform;
        } catch (e) {}

        // Guest 加入房间（支持多 guest）
        const guestDeviceType = msg.payload.device_type || 'windows';
        room.addGuest(ws.device_id, ws, ws.username || '未知用户', guestDeviceType);
        const connectType = hostPlatform === 'linux' ? 'shell' : 'desktop';

        // 写入连接记录 + 审计日志
        try {
            const db = getDb();
            const stmt = db.prepare(
                'INSERT INTO connections (from_device_id, to_device_id, connect_type, status) VALUES (?, ?, ?, ?)'
            );
            const result = stmt.run(ws.device_id, room.host, `${connectType}`, 'connected');
            ws._connection_id = result.lastInsertRowid;

            db.prepare(
                'INSERT INTO audit_sessions (connection_id, user_id, action, detail_json) VALUES (?, ?, ?, ?)'
            ).run(result.lastInsertRowid, ws.user_id || 0, 'connect',
                  JSON.stringify({ from_device_id: ws.device_id, to_device_id: room.host, connect_type: connectType }));
        } catch (e) {
            console.error('Failed to insert connection record:', e.message);
        }

        // 向 Host 发送 peer_joined
        const host = deviceRegistry.get(room.host);
        if (host) {
            host.ws.send(JSON.stringify({
                type: 'peer_joined',
                seq: msg.seq,
                payload: { room_id: room.id, peer_device_id: ws.device_id, username: ws.username || '未知用户', device_type: guestDeviceType }
            }));
        }

        // 向 Guest 回复 peer_joined
        ws.send(JSON.stringify({
            type: 'peer_joined',
            seq: msg.seq,
            payload: { room_id: room.id, peer_device_id: room.host, device_type: hostPlatform }
        }));
        break;
    }

    case 'sdp_offer':
    case 'sdp_answer':
    case 'ice_candidate': {
        const room = roomManager.findRoom(msg.payload.room_id);
        if (!room) return;

        // 确定转发目标
        let targetId = null;
        if (ws.device_id === room.host) {
            // from host → to specific guest (use target_device if present)
            targetId = msg.payload.target_device;
            if (!targetId) {
                // Fallback: first guest (backward compat)
                const firstGuest = room.guests.keys().next().value;
                targetId = firstGuest;
            }
        } else {
            // from guest → to host
            targetId = room.host;
        }

        if (!targetId) return;

        const target = deviceRegistry.get(targetId);
        if (target) {
            target.ws.send(JSON.stringify({
                type: msg.type,
                seq: msg.seq,
                payload: { ...msg.payload, from_device: ws.device_id }
            }));
        }
        break;
    }

    case 'leave_room': {
        // Guest 离开 → 从 room 的 guests 中移除 → 通知 host
        // （Host 不再通过 leave_room 管理 room；room 随设备离线自动销毁）
        for (const [roomId, r] of roomManager.rooms) {
            if (r.guests.has(ws.device_id)) {
                r.removeGuest(ws.device_id);
                const host = deviceRegistry.get(r.host);
                if (host) {
                    host.ws.send(JSON.stringify({
                        type: 'peer_left',
                        payload: { room_id: r.id, device_id: ws.device_id }
                    }));
                }
                ws.send(JSON.stringify({ type: 'room_left', seq: msg.seq, payload: {} }));
                break;
            }
        }
        break;
    }

    case 'request_turn': {
        // TURN REST API 认证 (RFC 5766 + draft-uberti-behave-turn-rest-00)
        // username = "<timestamp>:<device_id>"   password = base64(HMAC-SHA1(secret, username))
        // 每人独立凭据，coturn 通过 shared secret 验证签名，无需静态用户列表
        const secret = process.env.TURN_AUTH_SECRET || 'crc-turn-auth-secret';
        const expiry = Math.floor(Date.now() / 1000) + 86400; // 24 小时后过期
        const username = `${expiry}:${ws.device_id || 'anonymous'}`;
        const hmac = crypto.createHmac('sha1', secret);
        hmac.update(username);
        const password = hmac.digest('base64');

        ws.send(JSON.stringify({
            type: 'turn_credentials',
            seq: msg.seq,
            payload: {
                username: username,
                password: password,
                urls: [process.env.TURN_URL || 'turn:127.0.0.1:3478'],
                stun_urls: [process.env.STUN_URL || 'stun:127.0.0.1:3478'],
                ttl: 86400
            }
        }));
        break;
    }

    case 'connection_stats': {
        const { device_id, peer_device_id, via_relay, bytes_sent, bytes_recv } = msg.payload;
        if (!device_id || !peer_device_id) break;
        try {
            const db = getDb();
            const conn = db.prepare(`
                SELECT id FROM connections
                WHERE status = 'connected'
                AND ((from_device_id = ? AND to_device_id = ?)
                     OR (from_device_id = ? AND to_device_id = ?))
                ORDER BY start_time DESC LIMIT 1
            `).get(device_id, peer_device_id, peer_device_id, device_id);
            if (conn) {
                db.prepare(
                    'UPDATE connections SET via_relay = ?, relay_bytes_sent = ?, relay_bytes_recv = ? WHERE id = ?'
                ).run(via_relay ? 1 : 0, bytes_sent || 0, bytes_recv || 0, conn.id);
            }
        } catch (e) {
            console.error('Failed to update connection stats:', e.message);
        }
        break;
    }

    case 'codec_capability': {
        // 转发编解码能力给对方（与 sdp/ice 相同的中继逻辑）
        const room = roomManager.findRoom(msg.payload.room_id);
        if (!room) break;

        let targetId = null;
        if (ws.device_id === room.host) {
            // from host → to first guest
            const firstGuest = room.guests.keys().next().value;
            targetId = firstGuest;
        } else {
            // from guest → to host
            targetId = room.host;
        }

        if (!targetId) break;

        const target = deviceRegistry.get(targetId);
        if (target) {
            target.ws.send(JSON.stringify({
                type: msg.type,
                seq: msg.seq,
                payload: { ...msg.payload, from_device: ws.device_id }
            }));
        }
        break;
    }

    default:
        ws.send(JSON.stringify({ type: 'error', payload: { code: -1, message: `Unknown message type: ${msg.type}` } }));
    }
}

module.exports = { createWSServer };
