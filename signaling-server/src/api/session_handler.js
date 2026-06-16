const { getDb } = require('../db/connection');

exports.list = (req, res) => {
    const db = getDb();
    const sessions = db.prepare(
        "SELECT * FROM connections WHERE status = 'connected' ORDER BY start_time DESC"
    ).all();
    res.json(sessions);
};
