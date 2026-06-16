const { getDb } = require('../db/connection');

exports.relayTraffic = (req, res) => {
    const db = getDb();

    // Per-user aggregate relay traffic across all connections
    const perUser = db.prepare(`
        SELECT
            u.id as user_id,
            u.username,
            COALESCE(SUM(c.relay_bytes_sent), 0) as total_relay_sent,
            COALESCE(SUM(c.relay_bytes_recv), 0) as total_relay_recv,
            COUNT(CASE WHEN c.via_relay = 1 THEN 1 END) as relay_connection_count,
            COUNT(*) as total_connection_count
        FROM users u
        JOIN devices d ON d.owner_user_id = u.id
        JOIN connections c ON (c.from_device_id = d.device_id OR c.to_device_id = d.device_id)
        GROUP BY u.id, u.username
        ORDER BY total_relay_sent DESC
    `).all();

    // Total relay traffic (active connections only)
    const totals = db.prepare(`
        SELECT
            COALESCE(SUM(relay_bytes_sent), 0) as total_sent,
            COALESCE(SUM(relay_bytes_recv), 0) as total_recv,
            COUNT(CASE WHEN via_relay = 1 THEN 1 END) as relay_count,
            COUNT(*) as total_count
        FROM connections
        WHERE status = 'connected'
    `).get();

    res.json({
        total_relay_bytes_sent: totals.total_sent,
        total_relay_bytes_recv: totals.total_recv,
        relay_connection_count: totals.relay_count,
        active_connection_count: totals.total_count,
        per_user: perUser,
    });
};
