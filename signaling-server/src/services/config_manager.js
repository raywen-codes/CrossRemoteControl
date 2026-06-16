// 纯环境变量配置读取 — 所有设置来源于 .env，修改请直接编辑 .env 文件
// 不再使用数据库存储设置

function getAll() {
    const map = {};
    const items = {
        server_port:      process.env.PORT || '3000',
        jwt_secret:       process.env.JWT_SECRET || 'crc-dev-secret',
        turn_port:        process.env.TURN_PORT || '3478',
        turn_auth_secret: process.env.TURN_AUTH_SECRET || 'crc-turn-auth-secret',
        turn_external_ip: process.env.TURN_EXTERNAL_IP || '127.0.0.1',
        turn_relay_min:   process.env.TURN_RELAY_MIN || '49160',
        turn_relay_max:   process.env.TURN_RELAY_MAX || '49199',
        web_port:         process.env.WEB_PORT || '8080',
    };
    for (const [key, value] of Object.entries(items)) {
        map[key] = { value, updated_at: null };
    }
    return map;
}

// STUN 服务器地址由公网 IP + 端口自动组合
function getStunServer() {
    const ip   = process.env.TURN_EXTERNAL_IP || '127.0.0.1';
    const port = process.env.TURN_PORT || '3478';
    return `stun:${ip}:${port}`;
}

module.exports = { getAll, getStunServer };
