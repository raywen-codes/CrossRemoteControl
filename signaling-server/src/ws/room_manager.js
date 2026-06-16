const { v4: uuidv4 } = require('uuid');

class Room {
    constructor(host_device_id, pin) {
        this.id = uuidv4();
        this.host = host_device_id;
        this.pin = pin;
        this.guests = new Map();  // device_id → { ws, username, deviceType }
        this.created_at = new Date();
        console.log('[Room] Create a new room by device ' + host_device_id + ', room_id=' + this.id)
    }

    addGuest(deviceId, ws, username, deviceType) {
        this.guests.set(deviceId, { ws, username, deviceType });
        console.log('[Room] Device ' + deviceId + ' join room ' + this.id)
    }

    removeGuest(deviceId) {
        this.guests.delete(deviceId);
        console.log('[Room] Device ' + deviceId + ' leave room ' + this.id)
    }

    get guestCount() {
        return this.guests.size;
    }
}

class RoomManager {
    constructor() {
        this.rooms = new Map();
    }

    // 为刚上线的设备自动创建 room（由 signaling.register 调用）
    createRoom(host_device_id, pin) {
        // 如果 host 已有 room，先移除旧的
        const existing = this.findByHost(host_device_id);
        if (existing) {
            console.log('[Room] Replace old room for device ' + host_device_id + ' old_room=' + existing.id);
            this.rooms.delete(existing.id);
        }

        const room = new Room(host_device_id, pin);
        this.rooms.set(room.id, room);
        return room;
    }

    // 更新设备对应 room 的 PIN
    updatePin(host_device_id, newPin) {
        const room = this.findByHost(host_device_id);
        if (!room) return null;
        room.pin = newPin;
        console.log('[Room] PIN updated for device ' + host_device_id + ' room=' + room.id);
        return room;
    }

    findRoom(room_id) {
        return this.rooms.get(room_id);
    }

    removeRoom(room_id) {
        this.rooms.delete(room_id);
    }

    findByHost(device_id) {
        for (const [id, room] of this.rooms) {
            if (room.host === device_id) return room;
        }
        return null;
    }

    findByGuest(device_id) {
        for (const [id, room] of this.rooms) {
            if (room.guests.has(device_id)) return room;
        }
        return null;
    }

    count() {
        return this.rooms.size;
    }
}

module.exports = new RoomManager();
