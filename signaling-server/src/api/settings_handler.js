const configManager = require('../services/config_manager');
const logger = require('../services/logger');
const { spawn } = require('child_process');

// 只读 — 所有配置来源于 .env，不支持在线修改
exports.get = (req, res) => {
    const settings = configManager.getAll();
    // stun_server 由 turn_external_ip + turn_port 自动组合
    settings.stun_server = {
        value: configManager.getStunServer(),
        updated_at: null,
        computed: true,
    };
    res.json(settings);
};

// Agent 客户端获取服务器连接信息（所有已认证用户可访问）
exports.serverInfo = (req, res) => {
    res.json({
        stun_server: configManager.getStunServer(),
        turn_server: process.env.TURN_URL || null,
        turn_external_ip: process.env.TURN_EXTERNAL_IP || '127.0.0.1',
        turn_port: process.env.TURN_PORT || '3478',
    });
};

// 服务端日志查询（admin only）
exports.serverLogs = (req, res) => {
    const { level, limit, before } = req.query;
    const result = logger.getLogs({
        level: level || null,
        limit: parseInt(limit) || 200,
        before: before ? parseInt(before) : null,
    });
    res.json(result);
};

// 服务端重启（admin only）
exports.restartServer = (req, res) => {
    // 先响应客户端，再执行重启
    res.json({ message: '服务器正在重启...', restartAt: new Date().toISOString() });

    // 延迟 500ms 确保响应已发送
    setTimeout(() => {
        console.log('=== Server restart initiated by admin ===');
        const child = spawn(process.argv[0], process.argv.slice(1), {
            detached: true,
            stdio: 'inherit',
            cwd: process.cwd(),
            env: { ...process.env },
        });
        child.unref();
        process.exit(0);
    }, 500);
};
