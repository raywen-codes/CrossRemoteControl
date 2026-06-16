import { Table, Tag, Button, message } from 'antd';
import { useQuery, useMutation, useQueryClient } from '@tanstack/react-query';
import client from '../api/client';
import type { Device } from '../types';

export default function DevicesPage() {
    const queryClient = useQueryClient();

    const { data, isLoading } = useQuery<Device[]>({
        queryKey: ['devices'],
        queryFn: () => client.get('/devices').then(r => r.data),
    });

    const deleteMutation = useMutation({
        mutationFn: (id: string) => client.delete(`/devices/${id}`),
        onSuccess: () => { message.success('设备已删除'); queryClient.invalidateQueries({ queryKey: ['devices'] }); },
        onError: () => message.error('删除失败'),
    });

    const columns = [
        { title: '名称', dataIndex: 'name', key: 'name' },
        { title: '设备ID', dataIndex: 'device_id', key: 'device_id', ellipsis: true },
        { title: '平台', dataIndex: 'platform', key: 'platform',
          render: (p: string) => <Tag color={p === 'windows' ? 'blue' : 'orange'}>{p === 'windows' ? 'Windows' : 'Linux'}</Tag> },
        { title: '版本', dataIndex: 'agent_version', key: 'version' },
        { title: '状态', dataIndex: 'online_status', key: 'status',
          render: (s: number) => <Tag color={s ? 'green' : 'red'}>{s ? '在线' : '离线'}</Tag> },
        { title: '最后在线', dataIndex: 'last_online_at', key: 'last_online', render: (t: string) => t ? new Date(t).toLocaleString() : '-' },
        { title: '操作', key: 'actions', render: (_: any, record: Device) => (
            <Button size="small" danger onClick={() => deleteMutation.mutate(record.device_id)}>删除</Button>
        )},
    ];

    return (
        <div>
            <h2>设备管理</h2>
            <Table dataSource={data} columns={columns} loading={isLoading} rowKey="device_id"
                pagination={{ pageSize: 20 }} />
        </div>
    );
}
