const request = require('supertest');
const { resetDb, getDb } = require('../setup');
const { createTestUser, generateTestToken } = require('../helpers');

function getApp() {
    const { createApp } = require('../../src/api/router');
    return createApp();
}

describe('API Audit', () => {
    let app, adminToken;

    beforeEach(() => {
        resetDb();
        const admin = createTestUser('admin', 'admin');
        app = getApp();
        adminToken = generateTestToken(admin);
    });

    describe('GET /api/audit/connections', () => {
        it('returns paginated connection list', async () => {
            const res = await request(app)
                .get('/api/audit/connections')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
            expect(res.body.records).toBeDefined();
            expect(Array.isArray(res.body.records)).toBe(true);
            expect(res.body.total).toBeDefined();
        });

        it('respects limit and offset params', async () => {
            const res = await request(app)
                .get('/api/audit/connections?limit=5&offset=0')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
            expect(res.body.records.length).toBeLessThanOrEqual(5);
        });

        it('rejects unauthorized access', async () => {
            const res = await request(app).get('/api/audit/connections');
            expect(res.status).toBe(401);
        });
    });

    describe('GET /api/audit/files', () => {
        it('returns paginated file transfer list', async () => {
            const res = await request(app)
                .get('/api/audit/files')
                .set('Authorization', `Bearer ${adminToken}`);
            expect(res.status).toBe(200);
            expect(res.body.records).toBeDefined();
            expect(Array.isArray(res.body.records)).toBe(true);
            expect(res.body.total).toBeDefined();
        });
    });

    describe('Connection audit with actual data', () => {
        it('returns username from device owner when connection exists', async () => {
            const db = getDb();

            // Get actual admin user ID after reset
            const adminUser = db.prepare('SELECT id FROM users WHERE username = ?').get('admin');

            // Insert a device owned by admin
            db.prepare(
                'INSERT INTO devices (id, device_id, name, platform, owner_user_id) VALUES (?, ?, ?, ?, ?)'
            ).run(10, '111000111', 'TestPC', 'Windows', adminUser.id);

            // Insert a connection from that device
            db.prepare(
                `INSERT INTO connections (id, from_device_id, to_device_id, connect_type, status, start_time)
                 VALUES (?, ?, ?, ?, ?, ?)`
            ).run(10, 10, 10, 'remote_control', 'completed', new Date().toISOString());

            const res = await request(app)
                .get('/api/audit/connections')
                .set('Authorization', `Bearer ${adminToken}`);

            expect(res.status).toBe(200);
            expect(res.body.records.length).toBeGreaterThanOrEqual(1);

            // Verify the JOIN works: username should be 'admin'
            const record = res.body.records[0];
            expect(record.username).toBe('admin');
        });
    });
});
