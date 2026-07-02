#include "main_window.h"
#include <spdlog/spdlog.h>
#include "../common/logger.h"
#include "layout_utils.h"
#include "theme.h"
#include "../controlled/signaling_client.h"
#include "../common/config.h"
#include "../common/http_client.h"
#include "../common/secure_store.h"
#include "rtc_core_api.h"
#include "change_password_dialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QComboBox>
#include <QListWidget>
#include <QMessageBox>
#include <QClipboard>
#include <QRandomGenerator>
#include <QJsonDocument>
#include <QJsonArray>
#include <QHostInfo>
#include <QButtonGroup>
#include <QFont>
#include <QScrollArea>
#include <QPainter>
#include <QStyleOptionComboBox>

// ============================================================================
// ArrowComboBox — QComboBox 子类，使用 lucide chevron-down.svg 绘制下拉箭头，
// 替代原生箭头（避免在 dark/light 主题下不可见）
// ============================================================================
class ArrowComboBox : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent* event) override {
        // 基类绘制所有内容（包括 QSS 样式）
        QComboBox::paintEvent(event);

        // 叠加 SVG 图标覆盖原生箭头区域
        QPainter painter(this);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        QRect arrowRect = style()->subControlRect(
            QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, this);
        // 留 padding 让图标居中
        int pad = qMax(2, (arrowRect.width() - 16) / 2);
        arrowRect = arrowRect.adjusted(pad, pad, -pad, -pad);
        QIcon(":/icons/chevron-down.svg").paint(&painter, arrowRect);
    }
};

// ============================================================================
// Connection Tab
// ============================================================================

QWidget* MainWindow::createConnectionTab() {
    auto* tab = new QWidget;
    auto* layout = Layout::vBox(tab, Theme::SpacingWide);
    layout->setContentsMargins(Theme::Sp40, Theme::Sp24, Theme::Sp40, Theme::Sp24);

    // ---- 允许连接到此设备（同行右侧显示服务器连接状态） ----
    auto* allowRow = Layout::hBoxTight(nullptr, Theme::SpacingTight);
    allow_connect_check_ = Layout::checkBox("允许连接到此设备", true);
    allow_connect_check_->setToolTip("取消勾选后，他人将无法连接到此设备");
    connect(allow_connect_check_, &QCheckBox::toggled, this, [this](bool checked) {
        is_hosting_ = checked;
        // room 由服务端自动管理，客户端只需控制是否响应 peer_joined 事件
    });
    allowRow->addWidget(allow_connect_check_);
    allowRow->addStretch();

    server_status_label_ = new QLabel(QString::fromUtf8("未登录"));
    server_status_label_->setStyleSheet(QStringLiteral(
        "color: red; font-weight: bold; font-size: %1px; background: transparent;"
    ).arg(Theme::FontSizeBody));
    allowRow->addWidget(server_status_label_);

    layout->addLayout(allowRow);

    // ---- 本机信息 ----
    auto* infoGroup = Layout::section("本机信息");
    auto* infoForm = Layout::form(infoGroup);

    // 设备 ID 行（带复制按钮）
    auto* idRow = Layout::hBoxTight(nullptr, Theme::SpacingTight);
    device_id_label_ = new QLabel("--");
    device_id_label_->setStyleSheet(QStringLiteral(
        "font-size: 18px; font-weight: bold; color: %1; background: transparent;"
    ).arg(Theme::color().primary));
    device_id_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    idRow->addWidget(device_id_label_);

    copy_id_btn_ = Layout::iconButton();
    copy_id_btn_->setIcon(QIcon(":/icons/copy.svg"));
    copy_id_btn_->setToolTip("复制设备 ID");
    connect(copy_id_btn_, &QPushButton::clicked, this, &MainWindow::onCopyDeviceId);
    idRow->addWidget(copy_id_btn_);
    idRow->addStretch();

    infoForm->addRow("设备识别码:", idRow);

    // 设备密码行（可编辑 + 随机生成 + 可见切换）
    auto* passRow = Layout::hBoxTight(nullptr, Theme::SpacingTight);

    device_pass_input_ = new QLineEdit;
    device_pass_input_->setEchoMode(QLineEdit::Password);
    device_pass_input_->setFixedHeight(Theme::InputHeight);
    device_pass_input_->setStyleSheet(QStringLiteral(
        "font-size: %1px; color: %2; background: transparent;"
    ).arg(Theme::FontSizeH2).arg(Theme::color().textPrimary));
    device_pass_input_->setPlaceholderText("设备密码");
    connect(device_pass_input_, &QLineEdit::editingFinished,
            this, &MainWindow::onDevicePassEdited);
    passRow->addWidget(device_pass_input_);

    eye_btn_ = Layout::iconButton();
    eye_btn_->setIcon(QIcon(":/icons/eye-off.svg"));
    eye_btn_->setToolTip("显示/隐藏密码");
    connect(eye_btn_, &QPushButton::clicked, this, &MainWindow::onTogglePassword);
    passRow->addWidget(eye_btn_);

    random_pass_btn_ = Layout::iconButton();
    random_pass_btn_->setIcon(QIcon(":/icons/refresh-cw.svg"));
    random_pass_btn_->setToolTip("随机生成新密码");
    connect(random_pass_btn_, &QPushButton::clicked, this, &MainWindow::onGeneratePassword);
    passRow->addWidget(random_pass_btn_);

    infoForm->addRow("设备密码:", passRow);
    layout->addWidget(infoGroup);

    // ---- 连接远程设备 ----
    auto* connGroup = Layout::section("连接远程设备");
    auto* connLayout = Layout::vBoxTight(connGroup);

    recent_combo_ = new ArrowComboBox;
    recent_combo_->setEditable(true);
    recent_combo_->setInsertPolicy(QComboBox::NoInsert);
    recent_combo_->setPlaceholderText("输入设备ID建立连接");
    recent_combo_->lineEdit()->setPlaceholderText("输入对方设备ID");
    connLayout->addWidget(recent_combo_);

    auto* pinRow = Layout::hBoxTight(nullptr, Theme::SpacingRelaxed);
    auto* pinInput = Layout::lineEdit("输入对方设备密码");
    pinInput->setObjectName("remote_pin");
    pinInput->setEchoMode(QLineEdit::Password);
    pinRow->addWidget(pinInput);

    // 选择最近连接设备时自动填充已缓存的 PIN
    connect(recent_combo_, &QComboBox::currentTextChanged, this, [this](const QString& text) {
        QString deviceId = text.trimmed();
        if (!deviceId.isEmpty()) {
            QString cachedPin = SecureStore::readDevicePin(deviceId);
            auto* pinField = findChild<QLineEdit*>("remote_pin");
            if (pinField) {
                pinField->setText(cachedPin);
            }
        }
    });

    connect_btn_ = Layout::primaryButton("连接");
    connect_btn_->setFixedWidth(100);
    connect(connect_btn_, &QPushButton::clicked, this, &MainWindow::onConnect);
    pinRow->addWidget(connect_btn_);
    connLayout->addLayout(pinRow);

    layout->addWidget(connGroup);

    layout->addStretch();

    return tab;
}

// ============================================================================
// My Tab
// ============================================================================

QWidget* MainWindow::createMyTab() {
    auto* tab = new QWidget;
    auto* root = new QHBoxLayout(tab);
    root->setContentsMargins(Theme::Sp24, Theme::Sp24, Theme::Sp24, Theme::Sp24);
    root->setSpacing(Theme::Sp16);

    // ---- 左侧：设备列表 ----
    auto* leftPanel = new QWidget;
    leftPanel->setFixedWidth(200);
    auto* leftLayout = Layout::vBoxTight(leftPanel, Theme::SpacingDefault);

    auto* listGroup = Layout::section("设备列表");
    auto* listGroupLayout = Layout::vBoxTight(listGroup, Theme::SpacingTight);

    device_list_widget_ = new QListWidget;
    device_list_widget_->setProperty("class", "device-list");
    device_list_widget_->setFrameShape(QFrame::NoFrame);
    connect(device_list_widget_, &QListWidget::currentRowChanged,
            this, &MainWindow::onDeviceSelected);
    listGroupLayout->addWidget(device_list_widget_);

    refresh_devices_btn_ = Layout::flatButton("刷新设备列表");
    refresh_devices_btn_->setIcon(QIcon(":/icons/refresh-cw.svg"));
    refresh_devices_btn_->setIconSize(QSize(Theme::IconSm, Theme::IconSm));
    connect(refresh_devices_btn_, &QPushButton::clicked,
            this, &MainWindow::refreshDeviceList);
    listGroupLayout->addWidget(refresh_devices_btn_);

    leftLayout->addWidget(listGroup);

    // ---- 右侧：设备详情 + 账户操作 ----
    auto* rightPanel = new QWidget;
    auto* rightLayout = Layout::vBox(rightPanel, Theme::SpacingWide);
    rightLayout->setContentsMargins(0, 0, 0, 0);

    auto* detailGroup = Layout::section("设备详情");
    auto* detailLayout = Layout::form(detailGroup);

    // Row 0: 设备 ID（左侧）+ 在线状态（右侧）
    {
        auto* idStatusRow = new QWidget;
        auto* rowLayout = new QHBoxLayout(idStatusRow);
        rowLayout->setContentsMargins(0, 0, 0, 0);

        device_id_in_detail_label_ = new QLabel("请选择设备");
        device_id_in_detail_label_->setStyleSheet(QStringLiteral(
            "font-size: 18px; font-weight: bold; color: %1; background: transparent;"
        ).arg(Theme::color().primary));
        device_id_in_detail_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        rowLayout->addWidget(device_id_in_detail_label_);
        rowLayout->addStretch();

        device_status_label_ = new QLabel;
        rowLayout->addWidget(device_status_label_);

        detailLayout->insertRow(0, idStatusRow);
    }

    // Row 1+: 设备详细信息
    device_detail_label_ = new QLabel("请在左侧选择一个设备");
    device_detail_label_->setWordWrap(true);
    device_detail_label_->setStyleSheet(QStringLiteral(
        "color: %1; font-size: %2px; background: transparent;"
    ).arg(Theme::color().textSecondary).arg(Theme::FontSizeBody));
    detailLayout->addRow(device_detail_label_);

    // 快速连接
    auto* quickGroup = Layout::section("快速连接");
    quick_connect_group_ = quickGroup;  // 保存引用，用于本机时隐藏
    auto* quickLayout = Layout::vBoxTight(quickGroup, Theme::SpacingTight);

    auto* quickPinRow = Layout::hBoxTight(nullptr, Theme::SpacingRelaxed);
    quick_pin_input_ = Layout::lineEdit("输入对方设备PIN（可选）");
    quick_pin_input_->setEchoMode(QLineEdit::Password);
    quick_pin_input_->setEnabled(false);
    quickPinRow->addWidget(quick_pin_input_);

    quick_connect_btn_ = Layout::primaryButton("连接到此设备");
    quick_connect_btn_->setEnabled(false);
    quick_connect_btn_->setCursor(Qt::PointingHandCursor);
    connect(quick_connect_btn_, &QPushButton::clicked, this, [this]() {
        if (selected_device_row_ < 0 || selected_device_row_ >= device_list_widget_->count()) return;
        auto* item = device_list_widget_->item(selected_device_row_);
        QString deviceId = item->data(Qt::UserRole).toString();
        if (deviceId.isEmpty() || deviceId == localDeviceId_) return;

        // 去重：若已有此设备的活跃会话窗口，直接置前
        if (activateExistingSession(deviceId)) {
            return;
        }

        QString pin = quick_pin_input_->text().trimmed();
        if (!signaling_->isConnected()) {
            QMessageBox::warning(this, QString::fromUtf8("未连接"),
                                 QString::fromUtf8("信令服务器未连接，请稍后重试。"));
            return;
        }

        SPDLOG_INFO("快速连接: device={}", deviceId.toStdString());
        currentConnectPin_ = pin;
        signaling_->joinRoom(deviceId, pin);

        addRecentConnection(deviceId);
    });
    quickPinRow->addWidget(quick_connect_btn_);
    quickLayout->addLayout(quickPinRow);
    detailLayout->addWidget(quickGroup);

    rightLayout->addWidget(detailGroup);

    // 账户操作（同一行）
    auto* accountGroup = Layout::section("账户");
    auto* accountRow = Layout::hBoxTight(nullptr, Theme::SpacingRelaxed);

    change_pass_btn_ = Layout::flatButton("修改密码");
    change_pass_btn_->setIcon(QIcon(":/icons/key.svg"));
    change_pass_btn_->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    connect(change_pass_btn_, &QPushButton::clicked,
            this, &MainWindow::onChangePasswordClicked);
    accountRow->addWidget(change_pass_btn_);

    logout_btn_ = Layout::dangerButton("退出登录");
    logout_btn_->setIcon(QIcon(":/icons/log-out.svg"));
    logout_btn_->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    connect(logout_btn_, &QPushButton::clicked, this, &MainWindow::onLogout);
    accountRow->addWidget(logout_btn_);

    accountRow->addStretch();
    auto* accountGroupLayout = Layout::vBoxTight(accountGroup, 0);
    accountGroupLayout->addLayout(accountRow);
    rightLayout->addWidget(accountGroup);

    rightLayout->addStretch();

    // 拼装
    root->addWidget(leftPanel);
    root->addWidget(rightPanel, 1);

    return tab;
}

void MainWindow::refreshDeviceList() {
    device_list_widget_->clear();
    // 始终显示本机
    auto* localItem = new QListWidgetItem(
        QIcon(":/icons/monitor.svg"),
        QString::fromUtf8("%1（本机）").arg(localDeviceId_));
    localItem->setData(Qt::UserRole, localDeviceId_);
    localItem->setData(Qt::UserRole + 1, QHostInfo::localHostName());
    localItem->setData(Qt::UserRole + 2, "Windows");
    localItem->setData(Qt::UserRole + 3, "1.0.0");
    localItem->setData(Qt::UserRole + 4, 1);  // 本机始终在线
    device_list_widget_->addItem(localItem);

    // 从服务端拉取设备列表
    if (http_ && http_->isLoggedIn()) {
        http_->getJson("/api/my/devices",
            [this](const QJsonObject& resp) {
                QJsonArray devices = resp["devices"].toArray();
                for (const auto& val : devices) {
                    QJsonObject dev = val.toObject();
                    QString devId = dev["device_id"].toString();
                    if (devId.isEmpty() || devId == localDeviceId_) continue;
                    // 避免重复
                    bool dup = false;
                    for (int j = 0; j < device_list_widget_->count(); ++j) {
                        if (device_list_widget_->item(j)->data(Qt::UserRole).toString() == devId) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    auto* item = new QListWidgetItem(
                        QIcon(":/icons/monitor.svg"), devId);
                    item->setData(Qt::UserRole, devId);
                    item->setData(Qt::UserRole + 1, dev["name"].toString());
                    item->setData(Qt::UserRole + 2, dev["platform"].toString());
                    item->setData(Qt::UserRole + 3, dev["agent_version"].toString());
                    item->setData(Qt::UserRole + 4, dev["online_status"].toInt(0));
                    device_list_widget_->addItem(item);
                }
            },
            [this](const QString& err) {
                // 静默忽略（用户角色可能没有设备列表权限）
                Q_UNUSED(err)
            });
    }

    if (device_list_widget_->count() > 0) {
        device_list_widget_->setCurrentRow(0);
    }
}

void MainWindow::onDeviceSelected(int row) {
    if (row < 0 || row >= device_list_widget_->count()) {
        device_id_in_detail_label_->setText("请选择设备");
        device_detail_label_->setText("请在左侧选择一个设备");
        device_status_label_->setText("");
        return;
    }
    auto* item = device_list_widget_->item(row);
    QString deviceId = item->data(Qt::UserRole).toString();
    QString name = item->data(Qt::UserRole + 1).toString();
    QString platform = item->data(Qt::UserRole + 2).toString();
    QString version = item->data(Qt::UserRole + 3).toString();
    int onlineStatus = item->data(Qt::UserRole + 4).toInt(0);

    if (name.isEmpty()) name = QString::fromUtf8("未知");
    if (platform.isEmpty()) platform = QString::fromUtf8("未知");
    if (version.isEmpty()) version = QString::fromUtf8("未知");

    // Row 0 左: 设备 ID
    device_id_in_detail_label_->setText(deviceId);

    // Row 0 右: 在线状态（服务器查询结果）
    bool isOnline = (onlineStatus == 1);
    device_status_label_->setText(isOnline
        ? QString::fromUtf8("● 在线")
        : QString::fromUtf8("● 离线"));
    device_status_label_->setStyleSheet(QStringLiteral(
        "color: %1; font-weight: bold; font-size: %2px; background: transparent;"
    ).arg(isOnline ? QStringLiteral("#4CAF82") : QStringLiteral("#E0556A"))
     .arg(Theme::FontSizeSmall));

    // Row 1+: 名称 / 平台 / 版本
    device_detail_label_->setText(QString(
        QString::fromUtf8("名称: %1\n平台: %2\n版本: %3")
    ).arg(name, platform, version));

    // 更新快速连接区域：本机时隐藏，否则显示
    selected_device_row_ = row;
    bool isLocal = (deviceId == localDeviceId_);
    quick_connect_group_->setVisible(!isLocal);
    if (!isLocal) {
        quick_pin_input_->setEnabled(true);
        quick_connect_btn_->setEnabled(true);
        quick_connect_btn_->setText(QString::fromUtf8("连接到此设备"));
        QString cachedPin = SecureStore::readDevicePin(deviceId);
        quick_pin_input_->setText(cachedPin);
        if (!cachedPin.isEmpty()) {
            quick_pin_input_->setPlaceholderText(QString::fromUtf8("已保存PIN（可修改）"));
        } else {
            quick_pin_input_->setPlaceholderText(QString::fromUtf8("输入对方设备PIN（可选）"));
        }
    }
}

// ============================================================================
// Recent Connection Management
// ============================================================================

void MainWindow::addRecentConnection(const QString& deviceId) {
    if (!recent_combo_) return;

    // 移除旧位置的重复项，再插入到顶部
    int idx = recent_combo_->findText(deviceId);
    if (idx >= 0) {
        recent_combo_->removeItem(idx);
    }
    recent_combo_->insertItem(0, deviceId);
    recent_combo_->setCurrentIndex(0);

    saveRecentDevices();
}

void MainWindow::removeRecentConnection(const QString& deviceId) {
    SecureStore::deleteDevicePin(deviceId);

    // 同时从 combo 移除
    if (recent_combo_) {
        int idx = recent_combo_->findText(deviceId);
        if (idx >= 0) recent_combo_->removeItem(idx);
    }

    saveRecentDevices();
}

void MainWindow::saveRecentDevices() {
    if (!recent_combo_) return;
    QStringList ids;
    for (int i = 0; i < recent_combo_->count(); ++i) {
        QString id = recent_combo_->itemText(i).trimmed();
        if (!id.isEmpty() && id != localDeviceId_) {
            ids.append(id);
        }
    }
    SecureStore::writeRecentDevices(ids);
}

void MainWindow::loadRecentDevices() {
    if (!recent_combo_) return;
    QStringList ids = SecureStore::readRecentDevices();
    for (const QString& id : ids) {
        if (id != localDeviceId_ && recent_combo_->findText(id) < 0) {
            recent_combo_->addItem(id);
        }
    }
    if (recent_combo_->count() > 0) {
        recent_combo_->setCurrentIndex(0);
        // 自动填充第一个设备的缓存 PIN
        QString firstId = recent_combo_->currentText().trimmed();
        if (!firstId.isEmpty()) {
            QString cachedPin = SecureStore::readDevicePin(firstId);
            auto* pinField = findChild<QLineEdit*>("remote_pin");
            if (pinField && !cachedPin.isEmpty()) {
                pinField->setText(cachedPin);
            }
        }
    }
}

// ============================================================================
// Settings Tab
// ============================================================================

QWidget* MainWindow::createSettingsTab() {
    auto* tab = new QWidget;
    auto* layout = Layout::vBox(tab, Theme::SpacingWide);
    layout->setContentsMargins(Theme::Sp40, Theme::Sp24, Theme::Sp40, Theme::Sp24);

    // ---- 主题切换 ----
    auto* themeGroup = Layout::section("主题");
    auto* themeLayout = Layout::vBoxTight(themeGroup, Theme::SpacingRelaxed);

    auto* themeRow = Layout::hBoxTight(nullptr, Theme::SpacingDefault);

    theme_group_ = new QButtonGroup(this);
    theme_group_->setExclusive(true);

    light_btn_ = new QPushButton(QIcon(":/icons/sun.svg"), QString::fromUtf8("  浅色模式"));
    light_btn_->setProperty("class", "theme-btn");
    light_btn_->setCheckable(true);
    light_btn_->setCursor(Qt::PointingHandCursor);
    light_btn_->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    theme_group_->addButton(light_btn_, 0);

    dark_btn_ = new QPushButton(QIcon(":/icons/moon.svg"), QString::fromUtf8("  深色模式"));
    dark_btn_->setProperty("class", "theme-btn");
    dark_btn_->setCheckable(true);
    dark_btn_->setCursor(Qt::PointingHandCursor);
    dark_btn_->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    theme_group_->addButton(dark_btn_, 1);

    // 恢复当前主题状态
    ThemeMode currentMode = ThemeManager::instance()->mode();
    if (currentMode == ThemeMode::Dark) {
        dark_btn_->setChecked(true);
    } else {
        light_btn_->setChecked(true);
    }

    connect(theme_group_, &QButtonGroup::idClicked, this, &MainWindow::onThemeChanged);

    themeRow->addWidget(light_btn_);
    themeRow->addWidget(dark_btn_);
    themeRow->addStretch();
    themeLayout->addLayout(themeRow);
    layout->addWidget(themeGroup);

    // ---- 日志等级 ----
    auto* logGroup = Layout::section("日志等级");
    auto* logLayout = Layout::vBoxTight(logGroup, Theme::SpacingRelaxed);

    auto* levelRow = Layout::hBoxTight(nullptr, Theme::SpacingTight);

    level_group_ = new QButtonGroup(this);
    level_group_->setExclusive(true);

    struct LevelInfo {
        QString label;
        QString levelProp;
        int value;
    };
    const LevelInfo levels[] = {
        {"TRACE", "trace", 0},
        {"DEBUG", "debug", 1},
        {"INFO",  "info",  2},
        {"WARN",  "warn",  3},
        {"ERROR", "error", 4},
    };

    for (const auto& lv : levels) {
        auto* btn = new QPushButton(lv.label);
        btn->setProperty("class", "level-btn");
        btn->setProperty("level", lv.levelProp);
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        level_group_->addButton(btn, lv.value);
        levelRow->addWidget(btn);

        // Set checked state based on current config
        if (lv.value == Config::instance().logLevel()) {
            btn->setChecked(true);
        }

        // Store pointer for later access
        switch (lv.value) {
            case 0: trace_btn_ = btn; break;
            case 1: debug_btn_ = btn; break;
            case 2: info_btn_  = btn; break;
            case 3: warn_btn_  = btn; break;
            case 4: error_btn_ = btn; break;
        }
    }

    connect(level_group_, &QButtonGroup::idClicked, this, &MainWindow::onLogLevelChanged);

    logLayout->addLayout(levelRow);
    layout->addWidget(logGroup);

    layout->addStretch();

    return tab;
}

// ============================================================================
// Connection Actions
// ============================================================================

void MainWindow::onTogglePassword() {
    bool hidden = (device_pass_input_->echoMode() == QLineEdit::Password);
    device_pass_input_->setEchoMode(hidden ? QLineEdit::Normal : QLineEdit::Password);
    eye_btn_->setIcon(QIcon(hidden ? ":/icons/eye.svg" : ":/icons/eye-off.svg"));
}

void MainWindow::onConnect() {
    QString peerId = recent_combo_->currentText().trimmed();
    if (peerId.isEmpty()) {
        QMessageBox::warning(this, "错误", "请输入对方设备ID");
        return;
    }

    // 去重：若已有此设备的活跃会话窗口，直接置前
    if (activateExistingSession(peerId)) {
        return;
    }

    auto* pinInput = findChild<QLineEdit*>("remote_pin");
    QString pin = pinInput ? pinInput->text().trimmed() : "";

    if (!signaling_->isConnected()) {
        connectSignaling();
        recent_combo_->setProperty("pending_join_id", peerId);
        if (!pin.isEmpty()) recent_combo_->setProperty("pending_join_pin", pin);
        SPDLOG_INFO("正在连接 {}...", peerId.toStdString());
        return;
    }

    SPDLOG_INFO("正在连接 {}...", peerId.toStdString());
    currentConnectPin_ = pin;
    signaling_->joinRoom(peerId, pin);

    addRecentConnection(peerId);
}

// ============================================================================
// My Tab Actions
// ============================================================================

void MainWindow::onChangePasswordClicked() {
    ChangePasswordDialog dlg(http_.get(), this);
    dlg.exec();
}

void MainWindow::onRefreshDevices() {
    refreshDeviceList();
}

void MainWindow::onLogout() {
    SecureStore::deleteAllTokens();
    rc_shutdown();
    close();
    QApplication::exit(42);
}

void MainWindow::onGeneratePassword() {
    QString newPass = generateRandomPassword();
    devicePassword_ = newPass;
    device_pass_input_->setText(newPass);
    SecureStore::writeDevicePass(newPass);

    if (is_hosting_ && signaling_->isConnected()) {
        signaling_->updatePin(newPass);
    }

    SPDLOG_INFO("设备密码已更新");
}

void MainWindow::onDevicePassEdited() {
    QString newPass = device_pass_input_->text().trimmed();
    if (newPass.length() >= 6 && newPass != devicePassword_) {
        devicePassword_ = newPass;
        SecureStore::writeDevicePass(newPass);
        SPDLOG_INFO("设备密码已保存");
    }
}

void MainWindow::onCopyDeviceId() {
    QApplication::clipboard()->setText(localDeviceId_);
    SPDLOG_INFO("设备 ID 已复制到剪贴板");
}
