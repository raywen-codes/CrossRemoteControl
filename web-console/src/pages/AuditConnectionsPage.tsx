import { Table, Tag, DatePicker } from 'antd';
import { useQuery } from '@tanstack/react-query';
import { useState } from 'react';
import client from '../api/client';
import dayjs from 'dayjs';

export default function AuditConnectionsPage() {
    const [page, setPage] = useState(1);

    const { data, isLoading } = useQuery({
        queryKey: ['audit-connections', page],
        queryFn: () => client.get(`/audit/connections?limit=20&offset=${(page - 1) * 20}`).then(r => r.data),
    });

    const columns = [
        { title: '控制端', dataIndex: 'from_device_id', key: 'from' },
        { title: '被控端', dataIndex: 'to_device_id', key: 'to' },
        { title: '类型', dataIndex: 'connect_type', key: 'type',
          render: (t: string) => <Tag>{t === 'desktop' ? '远程桌面' : 'SSH'}</Tag> },
        { title: '状态', dataIndex: 'status', key: 'status',
          render: (s: string) => <Tag color={s === 'connected' ? 'green' : 'default'}>{s}</Tag> },
        { title: '开始时间', dataIndex: 'start_time', key: 'time', render: (t: string) => t ? new Date(t).toLocaleString() : '-' },
        { title: '中继', dataIndex: 'via_relay', key: 'relay', render: (r: number) => r ? '是' : '否' },
    ];

    return (
        <div>
            <h2>连接历史</h2>
            <Table dataSource={data?.records || []} columns={columns} loading={isLoading} rowKey="id"
                pagination={{
                    current: page, pageSize: 20, total: data?.total || 0,
                    onChange: (p) => setPage(p),
                }} />
        </div>
    );
}
