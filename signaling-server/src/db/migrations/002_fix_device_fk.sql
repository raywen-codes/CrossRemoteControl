-- Fix: devices.owner_user_id FK should allow NULL and survive user deletion
-- Drop and recreate the FK with ON DELETE SET NULL

-- SQLite doesn't support ALTER TABLE DROP CONSTRAINT.
-- Use the table-rebuild pattern.

CREATE TABLE IF NOT EXISTS devices_new (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id TEXT UNIQUE NOT NULL,
    name TEXT NOT NULL,
    platform TEXT NOT NULL,
    hostname TEXT,
    agent_version TEXT,
    owner_user_id INTEGER REFERENCES users(id) ON DELETE SET NULL,
    online_status INTEGER DEFAULT 0,
    last_online_at DATETIME,
    ssh_port INTEGER DEFAULT 22,
    created_at DATETIME DEFAULT CURRENT_TIMESTAMP
);

-- Copy existing data (safe: same column order)
INSERT OR IGNORE INTO devices_new SELECT * FROM devices;

-- Swap tables
DROP TABLE devices;
ALTER TABLE devices_new RENAME TO devices;
