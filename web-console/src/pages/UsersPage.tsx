import { Table, Button, Modal, Form, Input, Select, message, Space, Tag } from 'antd';
import { useQuery, useMutation, useQueryClient } from '@tanstack/react-query';
import { useState } from 'react';
import client from '../api/client';
import type { User } from '../types';

export default function UsersPage() {
    const queryClient = useQueryClient();
    const [modalOpen, setModalOpen] = useState(false);
    const [form] = Form.useForm();
    const [passwordModalOpen, setPasswordModalOpen] = useState(false);
    const [targetUser, setTargetUser] = useState<User | null>(null);
    const [passwordForm] = Form.useForm();

    const { data, isLoading } = useQuery<User[]>({
        queryKey: ['users'],
        queryFn: () => client.get('/users').then(r => r.data),
    });

    const createMutation = useMutation({
        mutationFn: (values: any) => client.post('/users', values),
        onSuccess: () => { message.success('用户已创建'); setModalOpen(false); form.resetFields(); queryClient.invalidateQueries({ queryKey: ['users'] }); },
        onError: (e: any) => message.error(e.response?.data?.error || '创建失败'),
    });

    const deleteMutation = useMutation({
        mutationFn: (id: number) => client.delete(`/users/${id}`),
        onSuccess: () => { message.success('用户已删除'); queryClient.invalidateQueries({ queryKey: ['users'] }); },
        onError: (e: any) => message.error(e.response?.data?.error || '删除失败'),
    });

    const resetPasswordMutation = useMutation({
        mutationFn: ({ id, password }: { id: number; password: string }) =>
            client.put(`/users/${id}/password`, { password }),
        onSuccess: () => {
            message.success('密码已重置');
            setPasswordModalOpen(false);
            passwordForm.resetFields();
            setTargetUser(null);
        },
        onError: (e: any) => message.error(e.response?.data?.error || '重置失败'),
    });

    const columns = [
        { title: '用户名', dataIndex: 'username', key: 'username' },
        { title: '角色', dataIndex: 'role', key: 'role',
          render: (r: string) => {
              const colors: Record<string, string> = { admin: 'red', operator: 'blue', user: 'default' };
              return <Tag color={colors[r]}>{r}</Tag>;
          }},
        { title: '创建时间', dataIndex: 'created_at', key: 'created_at', render: (t: string) => t ? new Date(t).toLocaleString() : '-' },
        { title: '操作', key: 'actions', render: (_: any, record: User) => (
            <Space>
                <Button size="small" type="link"
                    onClick={() => { setTargetUser(record); passwordForm.resetFields(); setPasswordModalOpen(true); }}>
                    重置密码
                </Button>
                <Button size="small" danger disabled={record.id === 1}
                    onClick={() => deleteMutation.mutate(record.id)}>删除</Button>
            </Space>
        )},
    ];

    return (
        <div>
            <h2>用户管理</h2>
            <Button type="primary" style={{ marginBottom: 16 }} onClick={() => setModalOpen(true)}>新建用户</Button>
            <Table dataSource={data} columns={columns} loading={isLoading} rowKey="id" />
            <Modal title="新建用户" open={modalOpen} onCancel={() => { setModalOpen(false); form.resetFields(); }}
                onOk={() => form.submit()}>
                <Form form={form} layout="vertical" onFinish={(v) => createMutation.mutate(v)}>
                    <Form.Item name="username" label="用户名" rules={[{ required: true }]}>
                        <Input />
                    </Form.Item>
                    <Form.Item name="password" label="密码" rules={[{ required: true, min: 6 }]}>
                        <Input.Password />
                    </Form.Item>
                    <Form.Item name="role" label="角色" initialValue="user">
                        <Select options={[
                            { label: '管理员 (admin)', value: 'admin' },
                            { label: '操作员 (operator)', value: 'operator' },
                            { label: '普通用户 (user)', value: 'user' },
                        ]} />
                    </Form.Item>
                </Form>
            </Modal>
            <Modal title="重置密码"
                open={passwordModalOpen}
                onCancel={() => { setPasswordModalOpen(false); passwordForm.resetFields(); setTargetUser(null); }}
                onOk={() => passwordForm.submit()}
                confirmLoading={resetPasswordMutation.isPending}
                destroyOnClose>
                <p style={{ marginBottom: 16 }}>
                    正在为 <strong>{targetUser?.username}</strong> 重置密码
                </p>
                <Form form={passwordForm} layout="vertical"
                    onFinish={(v) => {
                        if (targetUser) {
                            resetPasswordMutation.mutate({ id: targetUser.id, password: v.password });
                        }
                    }}>
                    <Form.Item name="password" label="新密码" rules={[{ required: true, min: 6, message: '密码至少 6 位' }]}>
                        <Input.Password />
                    </Form.Item>
                    <Form.Item name="confirm" label="确认密码"
                        dependencies={['password']}
                        rules={[
                            { required: true, message: '请确认密码' },
                            ({ getFieldValue }) => ({
                                validator(_, value) {
                                    if (!value || getFieldValue('password') === value) return Promise.resolve();
                                    return Promise.reject(new Error('两次输入的密码不一致'));
                                },
                            }),
                        ]}>
                        <Input.Password />
                    </Form.Item>
                </Form>
            </Modal>
        </div>
    );
}
