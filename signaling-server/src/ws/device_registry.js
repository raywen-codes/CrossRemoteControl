class DeviceRegistry {
    constructor() {
        this.devices = new Map();
    }

    register(ws, info) {
        this.devices.set(info.device_id, { ws, info, connected_at: new Date() });
    }

    unregister(device_id) {
        this.devices.delete(device_id);
    }

    get(device_id) {
        return this.devices.get(device_id);
    }

    isOnline(device_id) {
        return this.devices.has(device_id);
    }

    allOnline() {
        const list = [];
        for (const [id, entry] of this.devices) {
            list.push({ device_id: id, ...entry.info });
        }
        return list;
    }

    count() {
        return this.devices.size;
    }
}

module.exports = new DeviceRegistry();
