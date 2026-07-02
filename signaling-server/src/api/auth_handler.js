const { authenticate, generateAccessToken, hashPassword, refreshAccessToken, revokeAllRefreshTokens } = require('../services/auth_service');
const { getDb } = require('../db/connection');
const bcrypt = require('bcryptjs');

exports.login = async (req, res) => {
    const { username, password } = req.body;
    if (!username || !password) {
        return res.status(400).json({ error: 'Username and password required' });
    }
    const result = await authenticate(username, password);
    if (!result) {
        return res.status(401).json({ error: 'Invalid credentials' });
    }
    res.json(result);
};

exports.refresh = (req, res) => {
    const { refresh_token } = req.body;
    if (!refresh_token) {
        return res.status(400).json({ error: { code: 'AUTH_NO_REFRESH_TOKEN', message: 'refresh_token required' } });
    }
    try {
        const result = refreshAccessToken(refresh_token);
        res.json(result);
    } catch (e) {
        res.status(e.statusCode || 401).json({ error: { code: 'AUTH_INVALID_REFRESH', message: e.message } });
    }
};

exports.logout = (req, res) => {
    revokeAllRefreshTokens(req.user.id);
    res.json({ success: true });
};

exports.changePassword = async (req, res) => {
    const { old_password, new_password } = req.body;
    if (!old_password || !new_password) {
        return res.status(400).json({ error: 'old_password and new_password required' });
    }
    if (new_password.length < 6) {
        return res.status(400).json({ error: 'New password must be at least 6 characters' });
    }

    const db = getDb();
    const user = db.prepare('SELECT * FROM users WHERE id = ?').get(req.user.id);
    if (!user) {
        return res.status(404).json({ error: 'User not found' });
    }

    const valid = await bcrypt.compare(old_password, user.password_hash);
    if (!valid) {
        return res.status(401).json({ error: 'Current password is incorrect' });
    }

    const newHash = await bcrypt.hash(new_password, 10);
    db.prepare('UPDATE users SET password_hash = ?, updated_at = CURRENT_TIMESTAMP WHERE id = ?')
      .run(newHash, req.user.id);

    res.json({ success: true });
};
