const { getDb } = require('../db/connection');

// 设备识别码必须是 9 位纯数字
function isValidDeviceId(id) {
    return /^\d{9}$/.test(id);
}

// 返回当前已认证用户自己的设备列表（所有角色可访问）
exports.myDevices = (req, res) => {
    const db = getDb();
    const devices = db.prepare(
        'SELECT * FROM devices WHERE owner_user_id = ? ORDER BY last_online_at DESC'
    ).all(req.user.id);
    res.json({ devices });
};

exports.list = (req, res) => {
    const db = getDb();
    const devices = db.prepare('SELECT * FROM devices ORDER BY last_online_at DESC').all();
    res.json(devices);
};

exports.get = (req, res) => {
    const db = getDb();
    const device = db.prepare('SELECT * FROM devices WHERE device_id = ?').get(req.params.id);
    if (!device) return res.status(404).json({ error: 'Device not found' });
    res.json(device);
};

exports.create = (req, res) => {
    const db = getDb();
    const { device_id, name, platform, hostname, agent_version } = req.body;
    if (!device_id || !name || !platform) {
        return res.status(400).json({ error: 'device_id, name, and platform required' });
    }
    if (!isValidDeviceId(device_id)) {
        return res.status(400).json({ error: 'device_id must be a 9-digit number' });
    }
    try {
        const stmt = db.prepare(
            'INSERT INTO devices (device_id, name, platform, hostname, agent_version) VALUES (?, ?, ?, ?, ?)'
        );
        const result = stmt.run(device_id, name, platform, hostname || '', agent_version || '');
        res.status(201).json({ id: result.lastInsertRowid });
    } catch (e) {
        if (e.message.includes('UNIQUE')) {
            return res.status(409).json({ error: 'Device already exists' });
        }
        throw e;
    }
};

// 设备自注册（Agent 客户端调用，user 角色可访问）
// 已存在则更新，不存在则插入
exports.register = (req, res) => {
    const db = getDb();
    const { device_id, name, platform, hostname, agent_version } = req.body;
    if (!device_id || !name || !platform) {
        return res.status(400).json({ error: 'device_id, name, and platform required' });
    }
    if (!isValidDeviceId(device_id)) {
        return res.status(400).json({ error: 'device_id must be a 9-digit number' });
    }
    const ownerUserId = req.user.id;

    const existing = db.prepare('SELECT id FROM devices WHERE device_id = ?').get(device_id);
    if (existing) {
        try {
            db.prepare(`
                UPDATE devices SET name = ?, platform = ?, hostname = ?, agent_version = ?,
                owner_user_id = ?
                WHERE device_id = ?
            `).run(name, platform, hostname || '', agent_version || '', ownerUserId, device_id);
        } catch (e) {
            // FK constraint: owner_user_id may reference a deleted user (e.g. after DB reset)
            if (e.message.includes('FOREIGN KEY')) {
                console.warn(`Device register: user_id=${ownerUserId} not found, updating without owner`);
                db.prepare(`
                    UPDATE devices SET name = ?, platform = ?, hostname = ?, agent_version = ?
                    WHERE device_id = ?
                `).run(name, platform, hostname || '', agent_version || '', device_id);
            } else {
                throw e;
            }
        }
        res.json({ id: existing.id, device_id, updated: true });
    } else {
        try {
            const result = db.prepare(`
                INSERT INTO devices (device_id, name, platform, hostname, agent_version, owner_user_id)
                VALUES (?, ?, ?, ?, ?, ?)
            `).run(device_id, name, platform, hostname || '', agent_version || '', ownerUserId);
            res.status(201).json({ id: result.lastInsertRowid, device_id, created: true });
        } catch (e) {
            // FK constraint: owner_user_id may reference a deleted user (e.g. after DB reset)
            if (e.message.includes('FOREIGN KEY')) {
                console.warn(`Device register: user_id=${ownerUserId} not found, registering without owner`);
                const result = db.prepare(`
                    INSERT INTO devices (device_id, name, platform, hostname, agent_version)
                    VALUES (?, ?, ?, ?, ?)
                `).run(device_id, name, platform, hostname || '', agent_version || '');
                res.status(201).json({ id: result.lastInsertRowid, device_id, created: true });
            } else {
                throw e;
            }
        }
    }
};

exports.remove = (req, res) => {
    const db = getDb();
    const result = db.prepare('DELETE FROM devices WHERE device_id = ?').run(req.params.id);
    if (result.changes === 0) return res.status(404).json({ error: 'Device not found' });
    res.json({ success: true });
};
