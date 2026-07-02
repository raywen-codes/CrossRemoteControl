import { BrowserRouter, Routes, Route, Navigate } from 'react-router-dom';
import { QueryClient, QueryClientProvider } from '@tanstack/react-query';
import { ConfigProvider } from 'antd';
import zhCN from 'antd/locale/zh_CN';
import Layout from './components/Layout';
import LoginPage from './pages/LoginPage';
import DashboardPage from './pages/DashboardPage';
import DevicesPage from './pages/DevicesPage';
import SessionsPage from './pages/SessionsPage';
import AuditConnectionsPage from './pages/AuditConnectionsPage';
import AuditFilesPage from './pages/AuditFilesPage';
import UsersPage from './pages/UsersPage';
import LogsPage from './pages/LogsPage';

const queryClient = new QueryClient();

function PrivateRoute({ children }: { children: React.ReactNode }) {
    const token = localStorage.getItem('access_token');
    const user = JSON.parse(localStorage.getItem('user') || 'null');
    if (!token) return <Navigate to="/login" replace />;
    // 普通用户(user)不可访问 Web 管理端
    if (user?.role === 'user') {
        localStorage.removeItem('access_token');
        localStorage.removeItem('refresh_token');
        localStorage.removeItem('user');
        return <Navigate to="/login" replace />;
    }
    return <>{children}</>;
}

function AdminRoute({ children }: { children: React.ReactNode }) {
    const user = JSON.parse(localStorage.getItem('user') || 'null');
    if (user?.role !== 'admin') return <Navigate to="/" replace />;
    return <>{children}</>;
}

export default function App() {
    return (
        <QueryClientProvider client={queryClient}>
            <ConfigProvider locale={zhCN}>
                <BrowserRouter>
                    <Routes>
                        <Route path="/login" element={<LoginPage />} />
                        <Route path="/" element={<PrivateRoute><Layout /></PrivateRoute>}>
                            <Route index element={<DashboardPage />} />
                            <Route path="devices" element={<DevicesPage />} />
                            <Route path="sessions" element={<SessionsPage />} />
                            <Route path="audit/connections" element={<AuditConnectionsPage />} />
                            <Route path="audit/files" element={<AuditFilesPage />} />
                            <Route path="users" element={<AdminRoute><UsersPage /></AdminRoute>} />
                            <Route path="logs" element={<AdminRoute><LogsPage /></AdminRoute>} />
                        </Route>
                    </Routes>
                </BrowserRouter>
            </ConfigProvider>
        </QueryClientProvider>
    );
}
