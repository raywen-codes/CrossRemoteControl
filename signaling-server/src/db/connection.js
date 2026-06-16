const Database = require('better-sqlite3');
const path = require('path');

const DB_PATH = process.env.DB_PATH || path.join(__dirname, '../../data/crc.db');

let db;

function getDb() {
    if (!db) {
        const fs = require('fs');
        fs.mkdirSync(path.dirname(DB_PATH), { recursive: true });
        db = new Database(DB_PATH);
        db.pragma('journal_mode = WAL');
        db.pragma('foreign_keys = ON');
        runMigrations(db);
    }
    return db;
}

function runMigrations(db) {
    db.exec(`
        CREATE TABLE IF NOT EXISTS migrations (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT UNIQUE NOT NULL,
            applied_at DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    const migrationDir = path.join(__dirname, 'migrations');
    const fs = require('fs');
    const files = fs.readdirSync(migrationDir).sort();

    for (const file of files) {
        const exists = db.prepare('SELECT 1 FROM migrations WHERE name = ?').get(file);
        if (!exists) {
            const sql = fs.readFileSync(path.join(migrationDir, file), 'utf-8');
            db.exec(sql);
            db.prepare('INSERT INTO migrations (name) VALUES (?)').run(file);
            console.log(`Migration applied: ${file}`);
        }
    }
}

module.exports = { getDb };
