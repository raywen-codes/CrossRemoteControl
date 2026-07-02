const { schemas } = require('../../src/api/middleware/validate');

describe('Validation Schemas', () => {
    it('login requires username and password', () => {
        expect(schemas.login.validate({}).error).toBeDefined();
    });

    it('login passes with valid data', () => {
        expect(schemas.login.validate({ username: 'admin', password: '123456' }).error).toBeUndefined();
    });

    it('login rejects short password', () => {
        expect(schemas.login.validate({ username: 'admin', password: '12' }).error).toBeDefined();
    });

    it('createUser validates role enum', () => {
        expect(schemas.createUser.validate({ username: 'u', password: '123456', role: 'admin' }).error).toBeUndefined();
        expect(schemas.createUser.validate({ username: 'u', password: '123456', role: 'invalid' }).error).toBeDefined();
    });

    it('refresh requires refresh_token', () => {
        expect(schemas.refresh.validate({}).error).toBeDefined();
        expect(schemas.refresh.validate({ refresh_token: 'abc' }).error).toBeUndefined();
    });
});
