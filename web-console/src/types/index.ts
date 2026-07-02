export interface User {
    id: number;
    username: string;
    role: 'admin' | 'operator' | 'user';
    created_at?: string;
}

export interface Device {
    id: number;
    device_id: string;
    name: string;
    platform: 'windows' | 'linux';
    hostname: string;
    agent_version: string;
    online_status: number;
    last_online_at: string;
    ssh_port: number;
}

export interface Connection {
    id: number;
    from_device_id: string;
    to_device_id: string;
    connect_type: 'desktop' | 'ssh';
    status: 'requested' | 'connected' | 'disconnected';
    start_time: string;
    end_time: string | null;
    via_relay: number;
    relay_bytes_sent: number;
    relay_bytes_recv: number;
}

export interface RelayStats {
    total_relay_bytes_sent: number;
    total_relay_bytes_recv: number;
    relay_connection_count: number;
    active_connection_count: number;
    per_user: Array<{
        user_id: number;
        username: string;
        total_relay_sent: number;
        total_relay_recv: number;
        relay_connection_count: number;
        total_connection_count: number;
    }>;
}

export function formatBytes(bytes: number): string {
    if (!bytes || bytes === 0) return '0 B';
    if (bytes >= 1073741824) return (bytes / 1073741824).toFixed(2) + ' GB';
    if (bytes >= 1048576) return (bytes / 1048576).toFixed(1) + ' MB';
    if (bytes >= 1024) return (bytes / 1024).toFixed(0) + ' KB';
    return bytes + ' B';
}

export interface FileTransfer {
    id: number;
    connection_id: number;
    from_device: string;
    to_device: string;
    file_path: string;
    file_size: number;
    transferred_size: number;
    status: string;
    created_at: string;
}
