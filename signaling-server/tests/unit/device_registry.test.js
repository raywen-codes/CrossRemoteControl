const deviceRegistry = require('../../src/ws/device_registry');

describe('DeviceRegistry', () => {
    beforeEach(() => {
        for (const [id] of deviceRegistry.devices) {
            deviceRegistry.unregister(id);
        }
    });

    it('registers a device', () => {
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-1' });
        expect(deviceRegistry.isOnline('dev-1')).toBe(true);
        expect(deviceRegistry.count()).toBe(1);
    });

    it('unregisters a device', () => {
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-2' });
        deviceRegistry.unregister('dev-2');
        expect(deviceRegistry.isOnline('dev-2')).toBe(false);
    });

    it('get returns device entry', () => {
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-3', name: 'Test' });
        const entry = deviceRegistry.get('dev-3');
        expect(entry).toBeDefined();
        expect(entry.info.device_id).toBe('dev-3');
    });

    it('lists all online devices', () => {
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-4' });
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-5' });
        expect(deviceRegistry.allOnline().length).toBe(2);
    });

    it('handles duplicate registration', () => {
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-6' });
        deviceRegistry.register({ send: () => {} }, { device_id: 'dev-6' });
        expect(deviceRegistry.count()).toBe(1);
    });
});
