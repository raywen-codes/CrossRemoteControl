const request = require('supertest');
const { resetDb, getDb } = require('../setup');
const { createTestUser, generateTestToken } = require('../helpers');

function getApp() {
    const { createApp } = require('../../src/api/router');
    return createApp();
}

describe('API Devices', () => {
    let app, adminToken, operatorToken;

    beforeEach(() => {
        resetDb();
        const admin = createTestUser('admin', 'admin');
        const operator = createTestUser('operator', 'operator');
        app = getApp();
        adminToken = generateTestToken(admin);
        operatorToken = generateTestToken(operator);
    });

    describe('GET /api/devices', () => {
        it('returns empty list when no devices exist', async () => {
            const res = await request(app)
                .get('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
            expect(Array.isArray(res.body)).toBe(true);
        });

        it('rejects unauthorized request', async () => {
            const res = await request(app).get('/api/devices');
            expect(res.status).toBe(401);
        });

        it('rejects non-admin/operator user', async () => {
            const viewer = createTestUser('viewer', 'user');
            const viewerToken = generateTestToken(viewer);
            const res = await request(app)
                .get('/api/devices')
                .set('Authorization', `Bearer ${viewerToken}`);
            expect(res.status).toBe(403);
        });
    });

    describe('POST /api/devices', () => {
        it('creates a device with valid data', async () => {
            const res = await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ device_id: '200000001', name: 'Office PC', platform: 'Windows' });
            expect(res.status).toBe(201);
            expect(res.body.id).toBeDefined();
        });

        it('rejects missing required fields', async () => {
            const res = await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ device_id: '200000002' });
            expect(res.status).toBe(400);
        });

        it('rejects invalid device_id format', async () => {
            const res = await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ device_id: 'abc', name: 'Bad', platform: 'Windows' });
            expect(res.status).toBe(400);
        });

        it('rejects duplicate device_id', async () => {
            await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ device_id: '300000001', name: 'First', platform: 'Windows' });

            const res = await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ device_id: '300000001', name: 'Duplicate', platform: 'Windows' });
            expect(res.status).toBe(409);
        });

        it('operator can create devices', async () => {
            const res = await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${operatorToken}`)
                .send({ device_id: '400000001', name: 'Operator Device', platform: 'Linux' });
            expect(res.status).toBe(201);
        });
    });

    describe('POST /api/devices/register', () => {
        it('auto-registers a new device', async () => {
            const res = await request(app)
                .post('/api/devices/register')
                .set('Authorization', `Bearer ${operatorToken}`)
                .send({ device_id: '900000001', name: 'Auto PC', platform: 'Windows' });
            expect(res.status === 200 || res.status === 201).toBe(true);
        });

        it('updates on re-register', async () => {
            await request(app)
                .post('/api/devices/register')
                .set('Authorization', `Bearer ${operatorToken}`)
                .send({ device_id: '900000002', name: 'My Laptop', platform: 'Windows' });

            const res = await request(app)
                .post('/api/devices/register')
                .set('Authorization', `Bearer ${operatorToken}`)
                .send({ device_id: '900000002', name: 'My Laptop Updated', platform: 'Windows' });
            expect(res.status).toBe(200);
        });
    });

    describe('GET /api/my/devices', () => {
        it('returns current user devices', async () => {
            await request(app)
                .post('/api/devices/register')
                .set('Authorization', `Bearer ${operatorToken}`)
                .send({ device_id: '500000001', name: 'My Device', platform: 'Windows' });

            const res = await request(app)
                .get('/api/my/devices')
                .set('Authorization', `Bearer ${operatorToken}`);
            expect(res.status).toBe(200);
            expect(res.body.devices).toBeDefined();
        });
    });

    describe('DELETE /api/devices/:id', () => {
        it('deletes an existing device', async () => {
            await request(app)
                .post('/api/devices')
                .set('Authorization', `Bearer ${adminToken}`)
                .send({ device_id: '600000001', name: 'ToDelete', platform: 'Windows' });

            const res = await request(app)
                .delete('/api/devices/600000001')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
        });

        it('returns 404 for non-existing device', async () => {
            const res = await request(app)
                .delete('/api/devices/999999999')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(404);
        });
    });
});
