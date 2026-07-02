const roomManager = require('../../src/ws/room_manager');

describe('RoomManager', () => {
    beforeEach(() => {
        for (const [id] of roomManager.rooms) {
            roomManager.removeRoom(id);
        }
    });

    it('creates a room', () => {
        const room = roomManager.createRoom('device-1', '1234');
        expect(room).toBeDefined();
        expect(room.host).toBe('device-1');
        expect(room.pin).toBe('1234');
        expect(room.guest).toBeNull();
    });

    it('creates room without pin', () => {
        const room = roomManager.createRoom('device-2');
        expect(room.pin).toBeUndefined();
    });

    it('finds room by id', () => {
        const room = roomManager.createRoom('device-3');
        const found = roomManager.findRoom(room.id);
        expect(found).toBeDefined();
        expect(found.host).toBe('device-3');
    });

    it('finds room by host', () => {
        roomManager.createRoom('device-4');
        const found = roomManager.findByHost('device-4');
        expect(found).toBeDefined();
    });

    it('returns undefined for unknown room', () => {
        expect(roomManager.findRoom('nonexistent')).toBeUndefined();
    });

    it('overwrites existing room for same host', () => {
        const first = roomManager.createRoom('device-5', '1111');
        const second = roomManager.createRoom('device-5', '2222');
        expect(second.pin).toBe('2222');
        expect(roomManager.findRoom(first.id)).toBeUndefined();
    });

    it('removes room', () => {
        const room = roomManager.createRoom('device-6');
        roomManager.removeRoom(room.id);
        expect(roomManager.findRoom(room.id)).toBeUndefined();
    });

    it('counts rooms', () => {
        expect(roomManager.count()).toBe(0);
        roomManager.createRoom('device-7');
        expect(roomManager.count()).toBe(1);
    });

    it('cleans up stale rooms', () => {
        const room = roomManager.createRoom('device-9');
        room.created_at = new Date(Date.now() - 20 * 60 * 1000);
        roomManager.cleanupStale(10 * 60 * 1000);
        expect(roomManager.findRoom(room.id)).toBeUndefined();
    });

    it('does not clean up fresh rooms', () => {
        const room = roomManager.createRoom('device-10');
        roomManager.cleanupStale(10 * 60 * 1000);
        expect(roomManager.findRoom(room.id)).toBeDefined();
    });
});
