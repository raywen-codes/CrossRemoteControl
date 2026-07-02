import { useState, useCallback } from 'react';
import { Table, Tag, Select, Button, Space, Typography, message } from 'antd';
import { ReloadOutlined, SyncOutlined } from '@ant-design/icons';
import { useQuery } from '@tanstack/react-query';
import client from '../api/client';

const { Text } = Typography;

interface LogEntry {
    id: number;
    timestamp: string;
    level: 'info' | 'warn' | 'error';
    message: string;
}

const LEVEL_COLORS: Record<string, string> = {
    info: '#1677ff',
    warn: '#faad14',
    error: '#ff4d4f',
};

const LEVEL_LABELS: Record<string, string> = {
    info: 'INFO',
    warn: 'WARN',
    error: 'ERROR',
};

export default function LogsPage() {
    const [level, setLevel] = useState<string | null>(null);
    const [autoRefresh, setAutoRefresh] = useState(true);

    const { data, isLoading, refetch } = useQuery({
        queryKey: ['server-logs', level],
        queryFn: () => client.get('/server/logs', {
            params: { limit: 500, level: level || undefined },
        }).then(r => r.data),
        refetchInterval: autoRefresh ? 5000 : false,
    });

    const handleClearFilter = useCallback(() => setLevel(null), []);

    const columns = [
        {
            title: '时间',
            dataIndex: 'timestamp',
            key: 'timestamp',
            width: 180,
            render: (ts: string) => {
                const d = new Date(ts);
                return d.toLocaleString('zh-CN', {
                    hour: '2-digit', minute: '2-digit', second: '2-digit',
                    fractionalSecond: '3',
                } as any);
            },
        },
        {
            title: '级别',
            dataIndex: 'level',
            key: 'level',
            width: 80,
            render: (lv: string) => (
                <Tag color={LEVEL_COLORS[lv] || 'default'}>
                    {LEVEL_LABELS[lv] || lv.toUpperCase()}
                </Tag>
            ),
        },
        {
            title: '消息',
            dataIndex: 'message',
            key: 'message',
            render: (msg: string, record: LogEntry) => (
                <Text
                    style={{
                        color: record.level === 'error' ? '#ff4d4f'
                             : record.level === 'warn' ? '#d48806'
                             : undefined,
                        fontFamily: 'Consolas, Monaco, "Courier New", monospace',
                        fontSize: 13,
                        whiteSpace: 'pre-wrap',
                        wordBreak: 'break-all',
                    }}
                >
                    {msg}
                </Text>
            ),
        },
    ];

    return (
        <div>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 16 }}>
                <h2 style={{ margin: 0 }}>服务端日志</h2>
                <Space>
                    <Select
                        allowClear
                        placeholder="日志级别"
                        style={{ width: 120 }}
                        value={level}
                        onChange={setLevel}
                        options={[
                            { value: 'info', label: 'INFO' },
                            { value: 'warn', label: 'WARN' },
                            { value: 'error', label: 'ERROR' },
                        ]}
                    />
                    <Button
                        icon={autoRefresh ? <SyncOutlined spin /> : <ReloadOutlined />}
                        onClick={() => setAutoRefresh(!autoRefresh)}
                        type={autoRefresh ? 'primary' : 'default'}
                    >
                        {autoRefresh ? '自动刷新中' : '手动刷新'}
                    </Button>
                    <Button icon={<ReloadOutlined />} onClick={() => refetch()}>
                        刷新
                    </Button>
                </Space>
            </div>
            <Table<LogEntry>
                dataSource={data?.entries || []}
                columns={columns}
                rowKey="id"
                size="small"
                loading={isLoading}
                pagination={{ pageSize: 50, showSizeChanger: true, showTotal: (t) => `共 ${t} 条` }}
                locale={{ emptyText: '暂无日志' }}
                scroll={{ y: 'calc(100vh - 280px)' }}
            />
        </div>
    );
}
