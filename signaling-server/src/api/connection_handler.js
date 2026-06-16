const { getDb } = require('../db/connection');

exports.create = (req, res) => {
    const db = getDb();
    const { from_device_id, to_device_id, connect_type } = req.body;
    if (!from_device_id || !to_device_id || !connect_type) {
        return res.status(400).json({ error: 'from_device_id, to_device_id, and connect_type required' });
    }
    const stmt = db.prepare(
        'INSERT INTO connections (from_device_id, to_device_id, connect_type, status) VALUES (?, ?, ?, \'requested\')'
    );
    const result = stmt.run(from_device_id, to_device_id, connect_type);

    // Create audit entry
    db.prepare(
        'INSERT INTO audit_sessions (connection_id, user_id, action, detail_json) VALUES (?, ?, \'connect\', ?)'
    ).run(result.lastInsertRowid, req.user.id, JSON.stringify({ from_device_id, to_device_id, connect_type }));

    res.status(201).json({ connection_id: result.lastInsertRowid });
};
