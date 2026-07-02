const { resetDb } = require('../setup');
const { createTestUser } = require('../helpers');
const authService = require('../../src/services/auth_service');

describe('AuthService', () => {
    beforeEach(() => {
        resetDb();
        createTestUser();
    });

    it('generates valid access token', () => {
        const token = authService.generateAccessToken({ id: 1, username: 'testuser', role: 'admin' });
        expect(token).toBeDefined();
        expect(token.split('.')).toHaveLength(3);
    });

    it('verifies valid token', () => {
        const token = authService.generateAccessToken({ id: 1, username: 'testuser', role: 'admin' });
        const decoded = authService.verifyToken(token);
        expect(decoded.id).toBe(1);
    });

    it('authenticates with valid credentials', async () => {
        const result = await authService.authenticate('testuser', 'password123');
        expect(result).toBeDefined();
        expect(result.access_token).toBeDefined();
        expect(result.refresh_token).toBeDefined();
        expect(result.expires_in).toBe(3600);
    });

    it('returns null for invalid credentials', async () => {
        const result = await authService.authenticate('testuser', 'wrong');
        expect(result).toBeNull();
    });

    it('refresh rotates tokens', async () => {
        const loginResult = await authService.authenticate('testuser', 'password123');
        const newPair = authService.refreshAccessToken(loginResult.refresh_token);
        expect(newPair.access_token).toBeDefined();
        expect(newPair.refresh_token).toBeDefined();
        expect(newPair.refresh_token).not.toBe(loginResult.refresh_token);
    });

    it('revoked refresh token cannot be reused', async () => {
        const loginResult = await authService.authenticate('testuser', 'password123');
        authService.refreshAccessToken(loginResult.refresh_token);
        expect(() => authService.refreshAccessToken(loginResult.refresh_token)).toThrow();
    });

    it('logout revokes all refresh tokens', async () => {
        await authService.authenticate('testuser', 'password123');
        await authService.authenticate('testuser', 'password123');
        authService.revokeAllRefreshTokens(1);
        const { getDb } = require('../../src/db/connection');
        const db = getDb();
        const active = db.prepare('SELECT * FROM refresh_tokens WHERE user_id = ? AND revoked = 0').all(1);
        expect(active.length).toBe(0);
    });
});
