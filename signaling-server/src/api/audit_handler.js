const { getDb } = require('../db/connection');

exports.connections = (req, res) => {
    const db = getDb();
    const { limit = 50, offset = 0 } = req.query;
    const records = db.prepare(
        `SELECT c.*, u.username
         FROM connections c
         LEFT JOIN devices d ON d.id = c.from_device_id
         LEFT JOIN users u ON u.id = d.owner_user_id
         ORDER BY c.start_time DESC LIMIT ? OFFSET ?`
    ).all(parseInt(limit), parseInt(offset));
    const total = db.prepare('SELECT COUNT(*) as count FROM connections').get();
    res.json({ records, total: total.count });
};

exports.fileTransfers = (req, res) => {
    const db = getDb();
    const { limit = 50, offset = 0 } = req.query;
    const records = db.prepare(
        'SELECT * FROM file_transfers ORDER BY created_at DESC LIMIT ? OFFSET ?'
    ).all(parseInt(limit), parseInt(offset));
    const total = db.prepare('SELECT COUNT(*) as count FROM file_transfers').get();
    res.json({ records, total: total.count });
};
