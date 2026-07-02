// IMPORTANT: Set env vars BEFORE any require that evaluates them.
// connection.js computes DB_PATH at module load time.
process.env.DB_PATH = ':memory:';
process.env.JWT_SECRET = 'test-secret';

const { getDb } = require('../src/db/connection');

function resetDb() {
    const db = getDb();
    db.exec('DELETE FROM refresh_tokens');
    db.exec('DELETE FROM audit_sessions');
    db.exec('DELETE FROM file_transfers');
    db.exec('DELETE FROM connections');
    db.exec('DELETE FROM credentials');
    db.exec('DELETE FROM devices');
    db.exec('DELETE FROM users');
}

module.exports = { resetDb, getDb };
