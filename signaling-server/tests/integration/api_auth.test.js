const request = require('supertest');
const { createApp } = require('../../src/api/router');
const { resetDb } = require('../setup');
const { createTestUser } = require('../helpers');

describe('API Auth', () => {
    let app;
    beforeEach(() => {
        resetDb();
        createTestUser();
        app = createApp();
    });

    it('POST /api/auth/login returns tokens', async () => {
        const res = await request(app)
            .post('/api/auth/login')
            .send({ username: 'testuser', password: 'password123' });
        expect(res.status).toBe(200);
        expect(res.body.access_token).toBeDefined();
        expect(res.body.refresh_token).toBeDefined();
    });

    it('POST /api/auth/login rejects invalid credentials', async () => {
        const res = await request(app)
            .post('/api/auth/login')
            .send({ username: 'testuser', password: 'wrongpass' });
        expect(res.status).toBe(401);
    });

    it('POST /api/auth/refresh returns new token pair', async () => {
        const login = await request(app)
            .post('/api/auth/login')
            .send({ username: 'testuser', password: 'password123' });
        const res = await request(app)
            .post('/api/auth/refresh')
            .send({ refresh_token: login.body.refresh_token });
        expect(res.status).toBe(200);
        expect(res.body.access_token).toBeDefined();
        expect(res.body.refresh_token).toBeDefined();
    });

    it('POST /api/auth/refresh rejects used token', async () => {
        const login = await request(app)
            .post('/api/auth/login')
            .send({ username: 'testuser', password: 'password123' });
        await request(app).post('/api/auth/refresh').send({ refresh_token: login.body.refresh_token });
        const res = await request(app).post('/api/auth/refresh').send({ refresh_token: login.body.refresh_token });
        expect(res.status).toBe(401);
    });

    it('protected route requires auth', async () => {
        const res = await request(app).get('/api/devices');
        expect(res.status).toBe(401);
    });

    it('health check works without auth', async () => {
        const res = await request(app).get('/api/health');
        expect(res.status).toBe(200);
        expect(res.body.status).toBe('ok');
    });
});
