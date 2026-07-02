import { useState } from 'react';
import { Row, Col, Card, Statistic, Table, Tag, Button, Modal, message, Space } from 'antd';
import { DesktopOutlined, ApiOutlined, HistoryOutlined, CloudServerOutlined, ReloadOutlined, ExclamationCircleOutlined } from '@ant-design/icons';
import { useQuery, useMutation } from '@tanstack/react-query';
import client from '../api/client';
import type { Connection, RelayStats } from '../types';
import { formatBytes } from '../types';

export default function DashboardPage() {
    const [restartModalOpen, setRestartModalOpen] = useState(false);
    const user = JSON.parse(localStorage.getItem('user') || 'null');
    const isAdmin = user?.role === 'admin';

    const { data: devices } = useQuery({ queryKey: ['devices'], queryFn: () => client.get('/devices').then(r => r.data) });
    const { data: sessions } = useQuery({ queryKey: ['sessions'], queryFn: () => client.get('/sessions').then(r => r.data) });
    const { data: audit } = useQuery({ queryKey: ['audit-connections'], queryFn: () => client.get('/audit/connections?limit=10').then(r => r.data) });
    const { data: relayStats } = useQuery<RelayStats>({ queryKey: ['relay-stats'], queryFn: () => client.get('/stats/relay').then(r => r.data) });

    const restartMutation = useMutation({
        mutationFn: () => client.post('/server/restart'),
        onSuccess: () => {
            message.success('服务器正在重启，页面将在几秒后刷新...');
            setRestartModalOpen(false);
            // 轮询等待服务器恢复
            let attempts = 0;
            const checkInterval = setInterval(async () => {
                attempts++;
                try {
                    await client.get('/health');
                    clearInterval(checkInterval);
                    window.location.reload();
                } catch {
                    if (attempts > 60) {
                        clearInterval(checkInterval);
                        message.error('服务器重启超时，请手动刷新页面');
                    }
                }
            }, 2000);
        },
        onError: (err: any) => {
            message.error('重启失败: ' + (err.response?.data?.message || err.message));
            setRestartModalOpen(false);
        },
    });

    const onlineDevices = devices?.filter((d: any) => d.online_status).length || 0;
    const activeSessions = sessions?.length || 0;
    const totalConnections = audit?.total || 0;
    const relayBytesTotal = relayStats
        ? relayStats.total_relay_bytes_sent + relayStats.total_relay_bytes_recv
        : 0;

    const columns = [
        { title: '控制端', dataIndex: 'from_device_id', key: 'from' },
        { title: '被控端', dataIndex: 'to_device_id', key: 'to' },
        { title: '类型', dataIndex: 'connect_type', key: 'type',
          render: (t: string) => <Tag>{t === 'desktop' ? '远程桌面' : 'SSH'}</Tag> },
        { title: '状态', dataIndex: 'status', key: 'status',
          render: (s: string) => <Tag color={s === 'connected' ? 'green' : 'default'}>{s}</Tag> },
        { title: '时间', dataIndex: 'start_time', key: 'time' },
    ];

    return (
        <div>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 16 }}>
                <h2 style={{ margin: 0 }}>仪表盘</h2>
                {isAdmin && (
                    <Button
                        icon={<ReloadOutlined />}
                        danger
                        onClick={() => setRestartModalOpen(true)}
                    >
                        重启服务
                    </Button>
                )}
            </div>
            <Row gutter={16} style={{ marginBottom: 24 }}>
                <Col span={6}><Card><Statistic title="在线设备" value={onlineDevices} prefix={<DesktopOutlined />} valueStyle={{ color: '#3f8600' }} /></Card></Col>
                <Col span={6}><Card><Statistic title="活跃会话" value={activeSessions} prefix={<ApiOutlined />} valueStyle={{ color: '#1677ff' }} /></Card></Col>
                <Col span={6}><Card><Statistic title="今日连接" value={totalConnections} prefix={<HistoryOutlined />} /></Card></Col>
                <Col span={6}><Card><Statistic title="中继流量" value={formatBytes(relayBytesTotal)} prefix={<CloudServerOutlined />} /></Card></Col>
            </Row>
            <Card title="最近连接">
                <Table dataSource={audit?.records || []} columns={columns} rowKey="id" size="small" />
            </Card>
            <Modal
                title={<Space><ExclamationCircleOutlined style={{ color: '#faad14' }} /> 确认重启服务</Space>}
                open={restartModalOpen}
                onOk={() => restartMutation.mutate()}
                onCancel={() => setRestartModalOpen(false)}
                okText="确认重启"
                cancelText="取消"
                okButtonProps={{ danger: true, loading: restartMutation.isPending }}
            >
                <p>重启服务将断开所有当前连接（包括 WebSocket 和设备会话）。</p>
                <p>服务器将在几秒内自动恢复。确定要继续吗？</p>
            </Modal>
        </div>
    );
}
