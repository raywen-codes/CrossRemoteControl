require('dotenv').config();
// 必须最先加载，以便拦截后续所有 console 输出到环形缓冲区
require('./services/logger');
const http = require('http');
const bcrypt = require('bcryptjs');
const { getDb } = require('./db/connection');
const { createApp } = require('./api/router');
const { createWSServer } = require('./ws/signaling');

// --- 初始化 ---
const db = getDb(); // ensures migrations run

// --- 首次启动：创建管理员 (仅当用户不存在时) ---
// 后续修改密码请通过 Web 管理端 → 用户管理
const ADMIN_USER = process.env.ADMIN_USER || 'admin';
const ADMIN_PASS = process.env.ADMIN_PASS || 'admin123';

const existingAdmin = db.prepare('SELECT id FROM users WHERE username = ?').get(ADMIN_USER);
if (!existingAdmin) {
    const hash = bcrypt.hashSync(ADMIN_PASS, 10);
    db.prepare('INSERT INTO users (username, password_hash, role) VALUES (?, ?, ?)').run(ADMIN_USER, hash, 'admin');
    console.log(`Admin user created: ${ADMIN_USER}`);
}

// --- 启动 ---
const PORT = process.env.PORT || 3000;
const app = createApp();
const server = http.createServer(app);

const wss = createWSServer(server);

server.listen(PORT, () => {
    console.log(`CRC Server running on port ${PORT}`);
});
