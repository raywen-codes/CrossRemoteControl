import { Table, Tag, Space, Button, message } from 'antd';
import { useQuery } from '@tanstack/react-query';
import client from '../api/client';
import type { Connection } from '../types';
import { formatBytes } from '../types';

export default function SessionsPage() {
    const { data, isLoading, refetch } = useQuery<Connection[]>({
        queryKey: ['sessions'],
        queryFn: () => client.get('/sessions').then(r => r.data),
        refetchInterval: 10000,
    });

    const columns = [
        { title: '控制端', dataIndex: 'from_device_id', key: 'from' },
        { title: '被控端', dataIndex: 'to_device_id', key: 'to' },
        { title: '类型', dataIndex: 'connect_type', key: 'type',
          render: (t: string) => <Tag>{t === 'desktop' ? '远程桌面' : 'SSH'}</Tag> },
        { title: '状态', dataIndex: 'status', key: 'status',
          render: (s: string) => <Tag color={s === 'connected' ? 'green' : 'orange'}>{s}</Tag> },
        { title: '连接方式', dataIndex: 'via_relay', key: 'relay',
          render: (r: number) => r ? <Tag color="orange">中继</Tag> : <Tag color="green">P2P</Tag> },
        { title: '中继发送', dataIndex: 'relay_bytes_sent', key: 'relay_sent',
          render: (b: number) => b ? formatBytes(b) : '-' },
        { title: '中继接收', dataIndex: 'relay_bytes_recv', key: 'relay_recv',
          render: (b: number) => b ? formatBytes(b) : '-' },
        { title: '开始时间', dataIndex: 'start_time', key: 'time', render: (t: string) => new Date(t).toLocaleString() },
        { title: '操作', key: 'actions', render: () => <Button size="small" danger>断开</Button> },
    ];

    return (
        <div>
            <h2>在线会话</h2>
            <div style={{ marginBottom: 16 }}>
                <Button onClick={() => refetch()}>刷新</Button>
                <span style={{ marginLeft: 8, color: '#888' }}>自动刷新 (10s)</span>
            </div>
            <Table dataSource={data} columns={columns} loading={isLoading} rowKey="id" />
        </div>
    );
}
