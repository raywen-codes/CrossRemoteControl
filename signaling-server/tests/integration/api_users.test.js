const request = require('supertest');
const { resetDb, getDb } = require('../setup');
const { createTestUser, generateTestToken } = require('../helpers');

function getApp() {
    const { createApp } = require('../../src/api/router');
    return createApp();
}

describe('API Users', () => {
    let app, adminToken;

    beforeEach(() => {
        resetDb();
        const admin = createTestUser('admin', 'admin');
        app = getApp();
        adminToken = generateTestToken(admin);
    });

    describe('GET /api/users', () => {
        it('lists all users', async () => {
            const res = await request(app)
                .get('/api/users')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
            expect(Array.isArray(res.body)).toBe(true);
            expect(res.body.length).toBeGreaterThanOrEqual(1);
            expect(res.body.some(u => u.username === 'admin')).toBe(true);
        });

        it('does not expose password_hash', async () => {
            const res = await request(app)
                .get('/api/users')
                .set('Authorization', `Bearer ${adminToken}`);
            if (res.body.length > 0) {
                expect(res.body[0].password_hash).toBeUndefined();
            }
        });

        it('rejects non-admin access', async () => {
            const operator = createTestUser('operator', 'operator');
            const opToken = generateTestToken(operator);
            const res = await request(app)
                .get('/api/users')
                .set('Authorization', `Bearer ${opToken}`);
            expect(res.status).toBe(403);
        });
    });

    describe('POST /api/users', () => {
        it('creates a new user', async () => {
            const res = await request(app)
                .post('/api/users')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ username: 'newuser', password: 'newpass123', role: 'user' });
            expect(res.status).toBe(201);
            expect(res.body.id).toBeDefined();
        });

        it('rejects invalid role', async () => {
            const res = await request(app)
                .post('/api/users')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ username: 'baduser', password: 'pass123', role: 'superadmin' });
            expect(res.status).toBe(400);
        });

        it('rejects short password', async () => {
            const res = await request(app)
                .post('/api/users')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ username: 'shortpw', password: '12345', role: 'user' });
            expect(res.status).toBe(400);
        });

        it('rejects duplicate username', async () => {
            await request(app)
                .post('/api/users')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ username: 'dupuser', password: 'pass123', role: 'user' });

            const res = await request(app)
                .post('/api/users')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ username: 'dupuser', password: 'other456', role: 'operator' });
            expect(res.status).toBe(409);
        });
    });

    describe('PUT /api/users/:id', () => {
        it('updates user role', async () => {
            const newUser = createTestUser('changerole', 'user');

            const res = await request(app)
                .put(`/api/users/${newUser.id}`)
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ role: 'operator' });
            expect(res.status).toBe(200);
        });
    });

    describe('DELETE /api/users/:id', () => {
        it('deletes a user', async () => {
            const newUser = createTestUser('todelete', 'user');

            const res = await request(app)
                .delete(`/api/users/${newUser.id}`)
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
        });

        it('prevents deleting admin (id=1)', async () => {
            const res = await request(app)
                .delete('/api/users/1')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(403);
        });
    });

    describe('PUT /api/users/:id/password', () => {
        it('admin can change user password', async () => {
            const user = createTestUser('pwuser', 'user');

            const res = await request(app)
                .put(`/api/users/${user.id}/password`)
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ password: 'newsecure123' });
            expect(res.status).toBe(200);
        });

        it('rejects short password', async () => {
            const user = createTestUser('shortpwuser', 'user');

            const res = await request(app)
                .put(`/api/users/${user.id}/password`)
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ password: '12345' });
            expect(res.status).toBe(400);
        });
    });
});
