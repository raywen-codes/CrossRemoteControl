import { Layout as AntLayout, Menu, Button, Avatar, Dropdown, theme } from 'antd';
import { Outlet, useNavigate, useLocation } from 'react-router-dom';
import {
    DashboardOutlined, DesktopOutlined, ApiOutlined,
    HistoryOutlined, FileOutlined, UserOutlined,
    FileTextOutlined
} from '@ant-design/icons';
import { useAuthStore } from '../stores/auth_store';
import type { MenuProps } from 'antd';

const { Sider, Header, Content } = AntLayout;

export default function Layout() {
    const navigate = useNavigate();
    const location = useLocation();
    const { user, logout } = useAuthStore();
    const { token: { colorBgContainer } } = theme.useToken();

    const baseItems: MenuProps['items'] = [
        { key: '/', icon: <DashboardOutlined />, label: '仪表盘' },
        { key: '/devices', icon: <DesktopOutlined />, label: '设备管理' },
        { key: '/sessions', icon: <ApiOutlined />, label: '在线会话' },
        { key: '/audit/connections', icon: <HistoryOutlined />, label: '连接历史' },
        { key: '/audit/files', icon: <FileOutlined />, label: '文件记录' },
    ];

    if (user?.role === 'admin') {
        baseItems.push(
            { key: '/users', icon: <UserOutlined />, label: '用户管理' },
            { key: '/logs', icon: <FileTextOutlined />, label: '服务端日志' }
        );
    }

    const userMenuItems: MenuProps['items'] = [
        { key: 'logout', label: '退出登录', onClick: () => { logout(); navigate('/login'); } },
    ];

    return (
        <AntLayout style={{ minHeight: '100vh' }}>
            <Sider collapsible breakpoint="lg" theme="dark">
                <div style={{
                    color: '#fff', textAlign: 'center', padding: '16px',
                    fontSize: '15px', fontWeight: 'bold', whiteSpace: 'nowrap'
                }}>
                    CRC 管理端
                </div>
                <Menu theme="dark" mode="inline"
                    selectedKeys={[location.pathname]}
                    items={baseItems}
                    onClick={({ key }) => navigate(key)} />
            </Sider>
            <AntLayout>
                <Header style={{
                    background: colorBgContainer, padding: '0 24px',
                    display: 'flex', justifyContent: 'flex-end', alignItems: 'center'
                }}>
                    <Dropdown menu={{ items: userMenuItems }}>
                        <Button type="text" icon={<Avatar size="small" icon={<UserOutlined />} />}>
                            {user?.username || '用户'}
                        </Button>
                    </Dropdown>
                </Header>
                <Content style={{ margin: 16, padding: 24, background: colorBgContainer, borderRadius: 8 }}>
                    <Outlet />
                </Content>
            </AntLayout>
        </AntLayout>
    );
}
