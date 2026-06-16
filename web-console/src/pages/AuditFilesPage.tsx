import { Table } from 'antd';
import { useQuery } from '@tanstack/react-query';
import { useState } from 'react';
import client from '../api/client';

export default function AuditFilesPage() {
    const [page, setPage] = useState(1);

    const { data, isLoading } = useQuery({
        queryKey: ['audit-files', page],
        queryFn: () => client.get(`/audit/files?limit=20&offset=${(page - 1) * 20}`).then(r => r.data),
    });

    const columns = [
        { title: '发送方', dataIndex: 'from_device', key: 'from' },
        { title: '接收方', dataIndex: 'to_device', key: 'to' },
        { title: '文件名', dataIndex: 'file_path', key: 'file', ellipsis: true },
        { title: '大小', dataIndex: 'file_size', key: 'size', render: (s: number) => `${(s / 1024).toFixed(1)} KB` },
        { title: '状态', dataIndex: 'status', key: 'status' },
        { title: '时间', dataIndex: 'created_at', key: 'time', render: (t: string) => t ? new Date(t).toLocaleString() : '-' },
    ];

    return (
        <div>
            <h2>文件传输记录</h2>
            <Table dataSource={data?.records || []} columns={columns} loading={isLoading} rowKey="id"
                pagination={{
                    current: page, pageSize: 20, total: data?.total || 0,
                    onChange: (p) => setPage(p),
                }} />
        </div>
    );
}
