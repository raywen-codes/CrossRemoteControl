const jwt = require('jsonwebtoken');
const { getDb } = require('../src/db/connection');
const bcrypt = require('bcryptjs');

function createTestUser(username = 'testuser', role = 'admin') {
    const db = getDb();
    const hash = bcrypt.hashSync('password123', 10);
    const existing = db.prepare('SELECT id FROM users WHERE username = ?').get(username);
    if (existing) {
        db.prepare('UPDATE users SET password_hash = ?, role = ? WHERE id = ?').run(hash, role, existing.id);
        return { id: existing.id, username, role };
    }
    const result = db.prepare('INSERT INTO users (username, password_hash, role) VALUES (?, ?, ?)').run(username, hash, role);
    return { id: result.lastInsertRowid, username, role };
}

function generateTestToken(user = null) {
    const u = user || { id: 1, username: 'testuser', role: 'admin' };
    return jwt.sign(u, process.env.JWT_SECRET || 'test-secret', { expiresIn: '1h' });
}

module.exports = { createTestUser, generateTestToken };
