const express = require('express');
const cors = require('cors');
const helmet = require('helmet');
const rateLimit = require('express-rate-limit');
const { authMiddleware, requireRole } = require('./middleware/auth');
const { validate } = require('./middleware/validate');
const authHandler = require('./auth_handler');
const deviceHandler = require('./device_handler');
const connectionHandler = require('./connection_handler');
const sessionHandler = require('./session_handler');
const auditHandler = require('./audit_handler');
const userHandler = require('./user_handler');
const settingsHandler = require('./settings_handler');
const statsHandler = require('./stats_handler');

function createApp() {
    const app = express();
    // 信任 nginx 反向代理的 X-Forwarded-For 头（Docker 网络内）
    app.set('trust proxy', 1);
    app.use(helmet({ contentSecurityPolicy: false }));
    app.use(cors());
    app.use(express.json());
    app.use(rateLimit({ windowMs: 60 * 1000, max: 100 }));

    // Health check (no auth)
    app.get('/api/health', (req, res) => res.json({ status: 'ok', uptime: process.uptime() }));

    // Auth (no token required)
    app.post('/api/auth/login', validate('login'), authHandler.login);
    app.post('/api/auth/refresh', validate('refresh'), authHandler.refresh);
    app.post('/api/auth/logout', authMiddleware, authHandler.logout);
    app.post('/api/auth/change-password', authMiddleware, validate('changePassword'), authHandler.changePassword);

    // Server info（Agent 客户端获取 STUN/TURN，所有已认证用户可访问）
    app.get('/api/server/info', authMiddleware, settingsHandler.serverInfo);

    // --- 设备自注册 + 我的设备（Agent 客户端用，所有角色可访问）---
    app.post('/api/devices/register', authMiddleware, deviceHandler.register);
    app.get('/api/my/devices', authMiddleware, deviceHandler.myDevices);

    // --- 设备管理（admin + operator）---
    app.get('/api/devices', authMiddleware, requireRole('admin', 'operator'), deviceHandler.list);
    app.get('/api/devices/:id', authMiddleware, requireRole('admin', 'operator'), deviceHandler.get);
    app.post('/api/devices', authMiddleware, requireRole('admin', 'operator'), deviceHandler.create);
    app.delete('/api/devices/:id', authMiddleware, requireRole('admin', 'operator'), deviceHandler.remove);

    // --- 连接管理（admin + operator）---
    app.post('/api/connections', authMiddleware, requireRole('admin', 'operator'), connectionHandler.create);

    // --- 在线会话（admin + operator）---
    app.get('/api/sessions', authMiddleware, requireRole('admin', 'operator'), sessionHandler.list);

    // --- 审计日志（admin + operator）---
    app.get('/api/audit/connections', authMiddleware, requireRole('admin', 'operator'), auditHandler.connections);
    app.get('/api/audit/files', authMiddleware, requireRole('admin', 'operator'), auditHandler.fileTransfers);

    // --- 中继流量统计（admin + operator）---
    app.get('/api/stats/relay', authMiddleware, requireRole('admin', 'operator'), statsHandler.relayTraffic);

    // --- 用户管理（admin only）---
    app.get('/api/users', authMiddleware, requireRole('admin'), userHandler.list);
    app.post('/api/users', authMiddleware, requireRole('admin'), validate('createUser'), userHandler.create);
    app.put('/api/users/:id', authMiddleware, requireRole('admin'), userHandler.update);
    app.delete('/api/users/:id', authMiddleware, requireRole('admin'), userHandler.remove);
    app.put('/api/users/:id/password', authMiddleware, requireRole('admin'), userHandler.changePassword);

    // --- 设置（admin + operator 只读）---
    app.get('/api/settings', authMiddleware, requireRole('admin', 'operator'), settingsHandler.get);

    // --- 服务端日志（admin only）---
    app.get('/api/server/logs', authMiddleware, requireRole('admin'), settingsHandler.serverLogs);

    // --- 服务端重启（admin only）---
    app.post('/api/server/restart', authMiddleware, requireRole('admin'), settingsHandler.restartServer);

    return app;
}

module.exports = { createApp };
