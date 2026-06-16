const jwt = require('jsonwebtoken');
const bcrypt = require('bcryptjs');
const crypto = require('crypto');
const { getDb } = require('../db/connection');

const JWT_SECRET = process.env.JWT_SECRET || 'crc-dev-secret-change-in-production';
const ACCESS_TOKEN_EXPIRES = '1h';
const REFRESH_TOKEN_EXPIRES_DAYS = 30;

function hashToken(token) {
    return crypto.createHash('sha256').update(token).digest('hex');
}

function generateAccessToken(user, expiresIn = ACCESS_TOKEN_EXPIRES) {
    return jwt.sign(
        { id: user.id, username: user.username, role: user.role },
        JWT_SECRET,
        { expiresIn }
    );
}

function generateRefreshToken() {
    return crypto.randomBytes(64).toString('hex');
}

function verifyToken(token) {
    return jwt.verify(token, JWT_SECRET);
}

async function hashPassword(password) {
    return bcrypt.hash(password, 10);
}

function storeRefreshToken(userId, token) {
    const db = getDb();
    const hash = hashToken(token);
    const expiresAt = new Date(Date.now() + REFRESH_TOKEN_EXPIRES_DAYS * 24 * 3600 * 1000).toISOString();
    db.prepare('INSERT INTO refresh_tokens (user_id, token_hash, expires_at) VALUES (?, ?, ?)')
      .run(userId, hash, expiresAt);
}

async function authenticate(username, password) {
    const db = getDb();
    const user = db.prepare('SELECT * FROM users WHERE username = ?').get(username);
    if (!user) return null;

    const valid = await bcrypt.compare(password, user.password_hash);
    if (!valid) return null;

    const access_token = generateAccessToken(user);
    const refresh_token = generateRefreshToken();
    storeRefreshToken(user.id, refresh_token);

    return {
        access_token,
        refresh_token,
        expires_in: 3600,
        user: { id: user.id, username: user.username, role: user.role }
    };
}

function refreshAccessToken(refreshToken) {
    const db = getDb();
    const hash = hashToken(refreshToken);
    const now = new Date().toISOString();
    const stored = db.prepare(
        'SELECT * FROM refresh_tokens WHERE token_hash = ? AND revoked = 0 AND expires_at > ?'
    ).get(hash, now);

    if (!stored) {
        const err = new Error('Invalid or expired refresh token');
        err.statusCode = 401;
        throw err;
    }

    const user = db.prepare('SELECT id, username, role FROM users WHERE id = ?').get(stored.user_id);
    if (!user) {
        const err = new Error('User not found');
        err.statusCode = 401;
        throw err;
    }

    const access_token = generateAccessToken(user);
    const new_refresh_token = generateRefreshToken();
    const new_hash = hashToken(new_refresh_token);
    const expiresAt = new Date(Date.now() + REFRESH_TOKEN_EXPIRES_DAYS * 24 * 3600 * 1000).toISOString();

    // Atomic transaction: revoke old token + insert new token
    const revokeStmt = db.prepare('UPDATE refresh_tokens SET revoked = 1 WHERE id = ?');
    const insertStmt = db.prepare(
        'INSERT INTO refresh_tokens (user_id, token_hash, expires_at) VALUES (?, ?, ?)');
    db.transaction(() => {
        revokeStmt.run(stored.id);
        insertStmt.run(user.id, new_hash, expiresAt);
    })();

    return { access_token, refresh_token: new_refresh_token, expires_in: 3600 };
}

function revokeAllRefreshTokens(userId) {
    const db = getDb();
    db.prepare('UPDATE refresh_tokens SET revoked = 1 WHERE user_id = ?').run(userId);
}

module.exports = { generateAccessToken, generateRefreshToken, verifyToken,
                   authenticate, hashPassword, refreshAccessToken, revokeAllRefreshTokens };
