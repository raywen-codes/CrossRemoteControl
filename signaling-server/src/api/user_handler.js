const { getDb } = require('../db/connection');
const { hashPassword } = require('../services/auth_service');

exports.list = (req, res) => {
    const db = getDb();
    const users = db.prepare('SELECT id, username, role, created_at FROM users ORDER BY id').all();
    res.json(users);
};

exports.create = async (req, res) => {
    const db = getDb();
    const { username, password, role = 'user' } = req.body;
    if (!username || !password) {
        return res.status(400).json({ error: 'Username and password required' });
    }
    if (!['admin', 'operator', 'user'].includes(role)) {
        return res.status(400).json({ error: 'Invalid role' });
    }
    try {
        const hash = await hashPassword(password);
        const result = db.prepare(
            'INSERT INTO users (username, password_hash, role) VALUES (?, ?, ?)'
        ).run(username, hash, role);
        res.status(201).json({ id: result.lastInsertRowid, username, role });
    } catch (e) {
        if (e.message.includes('UNIQUE')) {
            return res.status(409).json({ error: 'Username already exists' });
        }
        throw e;
    }
};

exports.update = (req, res) => {
    const db = getDb();
    const { role } = req.body;
    if (role && !['admin', 'operator', 'user'].includes(role)) {
        return res.status(400).json({ error: 'Invalid role' });
    }
    const result = db.prepare(
        'UPDATE users SET role = COALESCE(?, role), updated_at = CURRENT_TIMESTAMP WHERE id = ?'
    ).run(role || null, req.params.id);
    if (result.changes === 0) return res.status(404).json({ error: 'User not found' });
    res.json({ success: true });
};

exports.remove = (req, res) => {
    const db = getDb();
    if (parseInt(req.params.id) === 1) {
        return res.status(403).json({ error: 'Cannot delete default admin' });
    }
    const result = db.prepare('DELETE FROM users WHERE id = ?').run(req.params.id);
    if (result.changes === 0) return res.status(404).json({ error: 'User not found' });
    res.json({ success: true });
};

exports.changePassword = async (req, res) => {
    const db = getDb();
    const { password } = req.body;
    if (!password || password.length < 6) {
        return res.status(400).json({ error: 'Password must be at least 6 characters' });
    }
    const user = db.prepare('SELECT id FROM users WHERE id = ?').get(req.params.id);
    if (!user) {
        return res.status(404).json({ error: 'User not found' });
    }
    const hash = await hashPassword(password);
    db.prepare('UPDATE users SET password_hash = ?, updated_at = CURRENT_TIMESTAMP WHERE id = ?')
        .run(hash, req.params.id);
    res.json({ success: true });
};
