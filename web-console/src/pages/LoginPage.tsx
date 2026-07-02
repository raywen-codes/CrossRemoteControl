import { Form, Input, Button, Card, message } from 'antd';
import { UserOutlined, LockOutlined } from '@ant-design/icons';
import { useNavigate } from 'react-router-dom';
import { useAuthStore } from '../stores/auth_store';
import client from '../api/client';

export default function LoginPage() {
    const navigate = useNavigate();
    const login = useAuthStore((s) => s.login);

    const onFinish = async (values: { username: string; password: string }) => {
        try {
            const { data } = await client.post('/auth/login', values);
            login(data.user, data.access_token, data.refresh_token);
            message.success('登录成功');
            navigate('/');
        } catch {
            message.error('用户名或密码错误');
        }
    };

    return (
        <div style={{
            display: 'flex', justifyContent: 'center', alignItems: 'center',
            minHeight: '100vh', background: '#f0f2f5'
        }}>
            <Card title="CrossRemoteControl 管理端" style={{ width: 400 }}>
                <Form onFinish={onFinish} size="large">
                    <Form.Item name="username" rules={[{ required: true, message: '请输入用户名' }]}>
                        <Input prefix={<UserOutlined />} placeholder="用户名" />
                    </Form.Item>
                    <Form.Item name="password" rules={[{ required: true, message: '请输入密码' }]}>
                        <Input.Password prefix={<LockOutlined />} placeholder="密码" />
                    </Form.Item>
                    <Form.Item>
                        <Button type="primary" htmlType="submit" block>登录</Button>
                    </Form.Item>
                </Form>
            </Card>
        </div>
    );
}
