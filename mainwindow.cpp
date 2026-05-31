#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "network/websocketclient.h"
#include "services/chatservice.h"
#include "services/databasemanager.h"
#include "services/cryptoservice.h"
#include "services/fileservice.h"
#include "services/grouprepository.h"
#include "services/messagerepository.h"
#include "services/userrepository.h"
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialog>
#include <QEvent>
#include <QJsonArray>
#include <QByteArray>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QIcon>
#include <QProcess>
#include <QPushButton>
#include <QPoint>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QTcpSocket>
#include <QTimer>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <QAbstractItemView>
#include <QDebug>
#include <QMessageBox>
#include <QSettings>
#include <algorithm>
#include <functional>

namespace {

constexpr qint64 kRecallWindowMs = 2 * 60 * 1000;
constexpr int ConversationUserIdRole = Qt::UserRole + 20;
constexpr int ContactUserIdRole = Qt::UserRole + 21;
constexpr int ConversationIsGroupRole = Qt::UserRole + 22;
constexpr int ContactIsGroupRole = Qt::UserRole + 23;
constexpr int RecentMessageLoadLimit = 80;
constexpr int ConversationDisplayNameRole = Qt::UserRole + 24;
constexpr int ConversationPreviewRole = Qt::UserRole + 25;
constexpr int ContactDisplayNameRole = Qt::UserRole + 26;
constexpr int ContactStatusRole = Qt::UserRole + 27;

QString escapeHtmlPreservingBreaks(const QString &value)
{
    QString escaped = value.toHtmlEscaped();
    escaped.replace(QStringLiteral("\n"), QStringLiteral("<br/>"));
    return escaped;
}

class MessageBubbleWidget : public QWidget
{
public:
    MessageBubbleWidget(const QString &sender,
                        const QString &message,
                        const QString &messageType,
                        const QString &fileName,
                        const QString &filePath,
                        const QString &timeText,
                        const QString &status,
                        std::function<void()> openFileAction,
                        bool isOutgoing,
                        QWidget *parent = nullptr)
        : QWidget(parent)
    {
        auto *rootLayout = new QHBoxLayout(this);
        rootLayout->setContentsMargins(12, 8, 12, 8);

        if (isOutgoing) {
            rootLayout->addStretch();
        }

        auto *bubbleFrame = new QFrame(this);
        bubbleFrame->setObjectName("bubbleFrame");
        bubbleFrame->setMaximumWidth(360);

        bubbleFrame->setStyleSheet(isOutgoing
                                       ? "QFrame#bubbleFrame {"
                                         "background-color: #dbeafe;"
                                         "border: 1px solid #bfdbfe;"
                                         "border-radius: 16px;"
                                         "}"
                                       : "QFrame#bubbleFrame {"
                                         "background-color: #ffffff;"
                                         "border: 1px solid #e2e8f0;"
                                         "border-radius: 16px;"
                                         "}");

        auto *bubbleLayout = new QVBoxLayout(bubbleFrame);
        bubbleLayout->setSpacing(6);
        bubbleLayout->setContentsMargins(14, 12, 14, 12);

        auto *senderLabel = new QLabel(sender, bubbleFrame);
        senderLabel->setStyleSheet(isOutgoing
                                       ? "color: #1d4ed8; font-weight: 700; background: transparent;"
                                       : "color: #334155; font-weight: 700; background: transparent;");
        bubbleLayout->addWidget(senderLabel);

        auto *messageLabel = new QLabel(bubbleFrame);
        m_messageLabel = messageLabel;
        messageLabel->setWordWrap(true);
        messageLabel->setTextFormat(Qt::RichText);
        messageLabel->setStyleSheet("color: #0f172a; font-size: 14px; background: transparent;");

        if (messageType == QStringLiteral("file")) {
            if (!fileName.isEmpty()) {
                messageLabel->setText(message);
            }

            auto *openButton = new QPushButton(QObject::tr("Open File"), bubbleFrame);
            openButton->setCursor(Qt::PointingHandCursor);
            openButton->setStyleSheet(
                "QPushButton {"
                "background-color: #eff6ff;"
                "border: 1px solid #93c5fd;"
                "border-radius: 10px;"
                "padding: 6px 10px;"
                "color: #1d4ed8;"
                "font-weight: 600;"
                "}"
                "QPushButton:hover {"
                "background-color: #dbeafe;"
                "}");

            if (filePath.isEmpty() || !QFileInfo::exists(filePath) || !openFileAction) {
                openButton->setEnabled(false);
                openButton->setText(QObject::tr("File Missing"));
            } else {
                QObject::connect(openButton,
                                 &QPushButton::clicked,
                                 openButton,
                                 [openFileAction = std::move(openFileAction)]() {
                                     openFileAction();
                                 });
            }

            bubbleLayout->addWidget(messageLabel);
            bubbleLayout->addWidget(openButton, 0, Qt::AlignLeft);
        } else {
            messageLabel->setText(message);
            bubbleLayout->addWidget(messageLabel);
        }

        QString metaColor = QStringLiteral("#64748b");
        if (status.contains(QStringLiteral("failed"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#dc2626");
        } else if (status.contains(QStringLiteral("sending"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#d97706");
        } else if (status.contains(QStringLiteral("delivered"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#2563eb");
        } else if (status.contains(QStringLiteral("read"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#16a34a");
        }

        const QString metaText =
            status.isEmpty() ? timeText : QStringLiteral("%1 - %2").arg(timeText, status);
        m_timeText = timeText;
        m_timeLabel = new QLabel(metaText, bubbleFrame);
        m_timeLabel->setAlignment(Qt::AlignRight);
        m_timeLabel->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px; font-weight: 600; background: transparent;").arg(metaColor));
        bubbleLayout->addWidget(m_timeLabel);

        rootLayout->addWidget(bubbleFrame);

        if (!isOutgoing) {
            rootLayout->addStretch();
        }
    }

    void setStatusText(const QString &status)
    {
        if (!m_timeLabel) {
            return;
        }

        QString metaColor = QStringLiteral("#64748b");
        if (status.contains(QStringLiteral("failed"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#dc2626");
        } else if (status.contains(QStringLiteral("sending"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#d97706");
        } else if (status.contains(QStringLiteral("delivered"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#2563eb");
        } else if (status.contains(QStringLiteral("read"), Qt::CaseInsensitive)) {
            metaColor = QStringLiteral("#16a34a");
        }

        m_timeLabel->setText(status.isEmpty()
                                 ? m_timeText
                                 : QStringLiteral("%1 - %2").arg(m_timeText, status));
        m_timeLabel->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px; font-weight: 600; background: transparent;").arg(metaColor));
    }

    void setMessageText(const QString &message)
    {
        if (m_messageLabel) {
            m_messageLabel->setText(message);
        }
    }

private:
    QLabel *m_messageLabel = nullptr;
    QLabel *m_timeLabel = nullptr;
    QString m_timeText;
};

class TwoLineListItemWidget : public QWidget
{
public:
    TwoLineListItemWidget(const QString &title,
                          const QString &subtitle,
                          const QString &badgeText,
                          QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TranslucentBackground);

        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(12, 8, 12, 8);
        layout->setSpacing(10);

        auto *avatarLabel = new QLabel(title.left(1).toUpper(), this);
        avatarLabel->setFixedSize(34, 34);
        avatarLabel->setAlignment(Qt::AlignCenter);
        avatarLabel->setStyleSheet(
            "background-color: #e0ecff;"
            "border-radius: 17px;"
            "color: #1d4ed8;"
            "font-weight: 700;");
        layout->addWidget(avatarLabel);

        auto *textLayout = new QVBoxLayout();
        textLayout->setContentsMargins(0, 0, 0, 0);
        textLayout->setSpacing(4);

        auto *titleLabel = new QLabel(title, this);
        titleLabel->setTextInteractionFlags(Qt::NoTextInteraction);
        titleLabel->setStyleSheet("color: #0f172a; font-size: 14px; font-weight: 700;");
        textLayout->addWidget(titleLabel);

        auto *subtitleLabel = new QLabel(subtitle, this);
        subtitleLabel->setTextInteractionFlags(Qt::NoTextInteraction);
        subtitleLabel->setWordWrap(false);
        subtitleLabel->setStyleSheet("color: #64748b; font-size: 12px;");
        textLayout->addWidget(subtitleLabel);

        layout->addLayout(textLayout, 1);

        if (!badgeText.isEmpty()) {
            auto *badgeLabel = new QLabel(badgeText, this);
            badgeLabel->setAlignment(Qt::AlignCenter);
            badgeLabel->setMinimumWidth(24);
            badgeLabel->setStyleSheet(
                "background-color: #2563eb;"
                "border-radius: 10px;"
                "color: white;"
                "font-size: 11px;"
                "font-weight: 700;"
                "padding: 2px 7px;");
            layout->addWidget(badgeLabel);
        }
    }
};

void applyTwoLineItemWidget(QListWidget *list,
                            QListWidgetItem *item,
                            const QString &title,
                            const QString &subtitle,
                            const QString &badgeText = QString())
{
    if (!list || !item) {
        return;
    }

    item->setSizeHint(QSize(0, 64));
    item->setText(QString());
    list->setItemWidget(item, new TwoLineListItemWidget(title, subtitle, badgeText, list));
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_webSocketClient(new WebSocketClient(this))
    , m_reconnectTimer(new QTimer(this))
    , m_typingThrottleTimer(new QTimer(this))
    , m_typingIndicatorTimer(new QTimer(this))
    , m_trayFlashTimer(new QTimer(this))
    , m_typingIndicatorLabel(new QLabel(this))
{
    ui->setupUi(this);
    initializeWindow();
}

MainWindow::~MainWindow()
{
    if (m_trayFlashTimer) {
        m_trayFlashTimer->stop();
    }
    if (m_trayIcon) {
        m_trayIcon->setContextMenu(nullptr);
        m_trayIcon->hide();
    }
    if (m_database.isValid() && m_database.isOpen()) {
        m_database.close();
    }
    FileService::cleanupTemporaryFiles();
    delete ui;
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    event->accept();
    QMainWindow::closeEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == ui->messageInputPlaceholder &&
        (event->type() == QEvent::KeyPress || event->type() == QEvent::InputMethod) &&
        !m_currentConversation.isEmpty()) {
        sendTypingEvent();
    }

    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::initializeWindow()
{
    setWindowTitle(tr("PulseIM Widgets"));
    setWindowIcon(QIcon(QStringLiteral(":/app_icon.ico")));
    setMinimumSize(1080, 680);
    if (ui->menubar) {
        ui->menubar->hide();
    }
    if (statusBar()) {
        statusBar()->hide();
    }
    applyLaunchWindowOffset();

    loadAppSettings();
    initializeDatabase();
    initializeLoginPage();
    initializeNavigation();
    initializeNetwork();
    populateMockData();
    initializeContactsPage();
    initializeChatPage();

   
}

void MainWindow::applyLaunchWindowOffset()
{
    QSettings settings(QStringLiteral("PulseIM"), QStringLiteral("PulseIM Widgets"));
    const int launchIndex =
        (settings.value(QStringLiteral("windowLaunchIndex"), -1).toInt() + 1) % 8;
    settings.setValue(QStringLiteral("windowLaunchIndex"), launchIndex);

    const QPoint basePosition(120, 120);
    const QPoint offset(36 * launchIndex, 28 * launchIndex);
    move(basePosition + offset);
}

void MainWindow::loadAppSettings()
{
    QSettings settings(QStringLiteral("PulseIM"), QStringLiteral("PulseIM Widgets"));
    m_closeToTrayEnabled = false;
    settings.setValue(QStringLiteral("closeToTrayEnabled"), false);
}

QUrl MainWindow::configuredServerUrl() const
{
    return QUrl(QStringLiteral("ws://127.0.0.1:8765"));
}

bool MainWindow::isLocalServerReachable() const
{
    const QUrl serverUrl = configuredServerUrl();
    if (!serverUrl.isValid() || serverUrl.scheme() != QStringLiteral("ws")) {
        return false;
    }

    QTcpSocket probeSocket;
    probeSocket.connectToHost(serverUrl.host(), serverUrl.port(8765));
    const bool connected = probeSocket.waitForConnected(400);
    if (connected) {
        probeSocket.disconnectFromHost();
    }
    return connected;
}

bool MainWindow::startBundledLocalServer()
{
    const QString serverExePath =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("PulseIMServer.exe"));
    if (!QFileInfo::exists(serverExePath)) {
        return false;
    }

    const bool started = QProcess::startDetached(serverExePath, QStringList());
    if (started) {
        appendLogEntry(QStringLiteral("local_server_started path=%1").arg(serverExePath));
        statusBar()->showMessage(tr("Starting local server..."), 2500);
    }
    return started;
}

void MainWindow::ensureLocalServerRunning()
{
    if (m_attemptedBundledServerLaunch) {
        return;
    }

    m_attemptedBundledServerLaunch = true;
    if (!startBundledLocalServer()) {
        appendLogEntry(QStringLiteral("local_server_not_found"));
        return;
    }

    appendLogEntry(QStringLiteral("local_server_launch_requested"));
}

void MainWindow::connectToConfiguredServer()
{
    if (m_webSocketClient->isConnected()) {
        return;
    }

    ensureLocalServerRunning();
    m_webSocketClient->connectToServer(configuredServerUrl());
}

void MainWindow::initializeDatabase()
{
    const QString connectionName = QStringLiteral("pulseim_widgets_connection");
    QString errorMessage;
    m_database = DatabaseManager::openDatabase(connectionName, &errorMessage);
    if (!m_database.isOpen()) {
        statusBar()->showMessage(tr("Database open failed: %1").arg(errorMessage), 5000);
        return;
    }

    if (!createTables(&errorMessage)) {
        statusBar()->showMessage(tr("Database migration failed: %1").arg(errorMessage), 8000);
        appendLogEntry(QStringLiteral("database_migration_failed reason=%1").arg(errorMessage));
        return;
    }
    ensureDefaultUsers();
    ensureDefaultGroups();
//     statusBar()->showMessage(databaseFilePath(), 10000);
// QMessageBox::information(this, "Database Path", databaseFilePath());

}

bool MainWindow::createTables(QString *errorMessage)
{
    return DatabaseManager::ensureSchema(m_database, errorMessage);
}

void MainWindow::ensureDefaultUsers()
{
    static const QStringList defaultUsers = {
        QStringLiteral("Lin"),
        QStringLiteral("Alex"),
        QStringLiteral("Cindy"),
        QStringLiteral("pulseim")
    };
    UserRepository::ensureDefaultUsers(m_database, defaultUsers);
}

void MainWindow::ensureDefaultGroups()
{
    GroupRepository::ensureDefaultGroups(m_database, availableUserIds());
}

void MainWindow::seedConversationIfNeeded(const QString &conversation)
{
    Q_UNUSED(conversation);
}

void MainWindow::saveConversationDraft(const QString &conversation, const QString &draftText)
{
    MessageRepository::saveConversationDraft(
        m_database, effectiveOwnerUserId(), conversation, draftText);
}

QString MainWindow::loadConversationDraft(const QString &conversation) const
{
    return MessageRepository::loadConversationDraft(
        m_database, effectiveOwnerUserId(), conversation);
}

QStringList MainWindow::availableUserIds() const
{
    return UserRepository::availableUserIds(m_database);
}

QStringList MainWindow::availableGroupConversations() const
{
    return GroupRepository::availableGroupConversations(m_database, effectiveOwnerUserId());
}

QStringList MainWindow::groupMemberUserIds(const QString &conversation) const
{
    if (!isGroupConversation(conversation)) {
        return QStringList();
    }

    return GroupRepository::groupMemberUserIds(m_database, conversation);
}

bool MainWindow::isGroupConversation(const QString &conversation) const
{
    return conversation.startsWith(QStringLiteral("group:"));
}

QString MainWindow::conversationDisplayName(const QString &conversation) const
{
    if (conversation.isEmpty()) {
        return QString();
    }

    if (conversation == QStringLiteral("group:general")) {
        return tr("General Group");
    }
    if (conversation == QStringLiteral("group:project")) {
        return tr("Project Group");
    }
    if (conversation == QStringLiteral("group:announcements")) {
        return tr("Announcements");
    }

    if (isGroupConversation(conversation)) {
        const QString groupName = GroupRepository::groupDisplayName(m_database, conversation);
        if (!groupName.isEmpty()) {
            return groupName;
        }

        QString fallbackName = conversation.section(':', 1);
        fallbackName.replace('_', ' ');
        if (!fallbackName.isEmpty()) {
            fallbackName[0] = fallbackName.at(0).toUpper();
        }
        return fallbackName;
    }

    return displayNameForUserId(conversation);
}

bool MainWindow::createGroupConversation(const QString &groupName,
                                         const QStringList &memberUserIds,
                                         QString *conversationId,
                                         QString *errorMessage)
{
    return GroupRepository::createGroupConversation(m_database,
                                                    effectiveOwnerUserId(),
                                                    groupName,
                                                    memberUserIds,
                                                    conversationId,
                                                    errorMessage);
}

bool MainWindow::addMembersToGroupConversation(const QString &conversation,
                                               const QStringList &memberUserIds,
                                               QStringList *addedUserIds,
                                               QString *errorMessage)
{
    return GroupRepository::addMembersToGroupConversation(m_database,
                                                          effectiveOwnerUserId(),
                                                          conversation,
                                                          memberUserIds,
                                                          addedUserIds,
                                                          errorMessage);
}

bool MainWindow::removeMembersFromGroupConversation(const QString &conversation,
                                                    const QStringList &memberUserIds,
                                                    QStringList *removedUserIds,
                                                    QString *errorMessage)
{
    return GroupRepository::removeMembersFromGroupConversation(m_database,
                                                               effectiveOwnerUserId(),
                                                               conversation,
                                                               memberUserIds,
                                                               removedUserIds,
                                                               errorMessage);
}

bool MainWindow::leaveGroupConversation(const QString &conversation, QString *errorMessage)
{
    return GroupRepository::leaveGroupConversation(
        m_database, effectiveOwnerUserId(), conversation, errorMessage);
}

bool MainWindow::dissolveGroupConversation(const QString &conversation, QString *errorMessage)
{
    return GroupRepository::dissolveGroupConversation(
        m_database, effectiveOwnerUserId(), conversation, errorMessage);
}

void MainWindow::showCreateGroupDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Create Group"));
    dialog.setModal(true);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(12);

    auto *titleLabel = new QLabel(tr("Create a new group conversation"), &dialog);
    titleLabel->setStyleSheet("font-size: 18px; font-weight: 700; color: #0f172a;");
    layout->addWidget(titleLabel);

    auto *groupNameEdit = new QLineEdit(&dialog);
    groupNameEdit->setPlaceholderText(tr("Group name"));
    layout->addWidget(groupNameEdit);

    auto *membersLabel = new QLabel(tr("Members"), &dialog);
    membersLabel->setStyleSheet("font-weight: 600; color: #0f172a;");
    layout->addWidget(membersLabel);

    auto *memberList = new QListWidget(&dialog);
    memberList->setSelectionMode(QAbstractItemView::NoSelection);
    memberList->setMinimumHeight(180);
    const QString selfUserId = effectiveOwnerUserId();
    const QStringList users = availableUserIds();
    for (const QString &userId : users) {
        if (userId == selfUserId) {
            continue;
        }

        auto *item = new QListWidgetItem(memberList);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        item->setData(Qt::UserRole, userId);
        item->setText(conversationDisplayName(userId));
    }
    layout->addWidget(memberList);

    auto *feedbackLabel = new QLabel(&dialog);
    feedbackLabel->setStyleSheet("color: #dc2626;");
    feedbackLabel->hide();
    layout->addWidget(feedbackLabel);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->addStretch();
    auto *cancelButton = new QPushButton(tr("Cancel"), &dialog);
    auto *createButton = new QPushButton(tr("Create Group"), &dialog);
    createButton->setDefault(true);
    buttonRow->addWidget(cancelButton);
    buttonRow->addWidget(createButton);
    layout->addLayout(buttonRow);

    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(createButton, &QPushButton::clicked, &dialog, [&, this]() {
        QStringList memberUserIds;
        for (int index = 0; index < memberList->count(); ++index) {
            QListWidgetItem *item = memberList->item(index);
            if (item && item->checkState() == Qt::Checked) {
                memberUserIds.append(item->data(Qt::UserRole).toString());
            }
        }

        QString conversationId;
        QString errorMessage;
        if (!createGroupConversation(groupNameEdit->text(),
                                     memberUserIds,
                                     &conversationId,
                                     &errorMessage)) {
            feedbackLabel->setText(errorMessage);
            feedbackLabel->show();
            return;
        }

        sendGroupSystemMessage(
            conversationId,
            tr("%1 created the group.").arg(
                m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName));
        notifyGroupMembershipChange(conversationId,
                                    QStringLiteral("added"),
                                    groupMemberUserIds(conversationId),
                                    groupMemberUserIds(conversationId));
        refreshDemoUserLists();
        joinConversationRoom(conversationId);
        openConversation(conversationId, currentConversationPresenceText(conversationId));
        statusBar()->showMessage(tr("Group created"), 3000);
        appendLogEntry(QStringLiteral("group_created id=%1").arg(conversationId));
        dialog.accept();
    });

    dialog.exec();
}

void MainWindow::showAddGroupMembersDialog(const QString &conversation)
{
    if (!isGroupConversation(conversation)) {
        statusBar()->showMessage(tr("Open a group conversation first"), 3000);
        return;
    }

    const QStringList existingMemberList = groupMemberUserIds(conversation);
    const QSet<QString> existingMembers(existingMemberList.begin(), existingMemberList.end());

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add Group Members"));
    dialog.setModal(true);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(12);

    auto *titleLabel =
        new QLabel(tr("Add members to %1").arg(conversationDisplayName(conversation)), &dialog);
    titleLabel->setStyleSheet("font-size: 18px; font-weight: 700; color: #0f172a;");
    layout->addWidget(titleLabel);

    auto *memberList = new QListWidget(&dialog);
    memberList->setSelectionMode(QAbstractItemView::NoSelection);
    memberList->setMinimumHeight(180);

    const QStringList users = availableUserIds();
    for (const QString &userId : users) {
        if (existingMembers.contains(userId)) {
            continue;
        }

        auto *item = new QListWidgetItem(memberList);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        item->setData(Qt::UserRole, userId);
        item->setText(conversationDisplayName(userId));
    }
    layout->addWidget(memberList);

    auto *feedbackLabel = new QLabel(&dialog);
    feedbackLabel->setStyleSheet("color: #dc2626;");
    feedbackLabel->hide();
    layout->addWidget(feedbackLabel);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->addStretch();
    auto *cancelButton = new QPushButton(tr("Cancel"), &dialog);
    auto *addButton = new QPushButton(tr("Add Members"), &dialog);
    addButton->setDefault(true);
    addButton->setEnabled(memberList->count() > 0);
    buttonRow->addWidget(cancelButton);
    buttonRow->addWidget(addButton);
    layout->addLayout(buttonRow);

    if (memberList->count() == 0) {
        feedbackLabel->setText(tr("Everyone available is already in this group."));
        feedbackLabel->show();
    }

    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(addButton, &QPushButton::clicked, &dialog, [&, this]() {
        QStringList selectedUserIds;
        for (int index = 0; index < memberList->count(); ++index) {
            QListWidgetItem *item = memberList->item(index);
            if (item && item->checkState() == Qt::Checked) {
                selectedUserIds.append(item->data(Qt::UserRole).toString());
            }
        }

        QStringList addedUserIds;
        QString errorMessage;
        if (!addMembersToGroupConversation(conversation,
                                           selectedUserIds,
                                           &addedUserIds,
                                           &errorMessage)) {
            feedbackLabel->setText(errorMessage);
            feedbackLabel->show();
            return;
        }

        const QString actorName =
            m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName;
        QStringList addedNames;
        for (const QString &userId : std::as_const(addedUserIds)) {
            addedNames.append(conversationDisplayName(userId));
        }
        sendGroupSystemMessage(conversation,
                               tr("%1 added %2 to the group.")
                                   .arg(actorName, addedNames.join(QStringLiteral(", "))));
        notifyGroupMembershipChange(conversation,
                                    QStringLiteral("added"),
                                    addedUserIds,
                                    groupMemberUserIds(conversation));
        refreshDemoUserLists();
        if (conversation == m_currentConversation) {
            openConversation(conversation, currentConversationPresenceText(conversation));
        }
        statusBar()->showMessage(tr("Group members updated"), 3000);
        appendLogEntry(QStringLiteral("group_members_added id=%1 count=%2")
                           .arg(conversation)
                           .arg(addedUserIds.size()));
        dialog.accept();
    });

    dialog.exec();
}

void MainWindow::showRemoveGroupMembersDialog(const QString &conversation)
{
    if (!isGroupConversation(conversation)) {
        statusBar()->showMessage(tr("Open a group conversation first"), 3000);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Remove Group Members"));
    dialog.setModal(true);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(12);

    auto *titleLabel =
        new QLabel(tr("Remove members from %1").arg(conversationDisplayName(conversation)), &dialog);
    titleLabel->setStyleSheet("font-size: 18px; font-weight: 700; color: #0f172a;");
    layout->addWidget(titleLabel);

    auto *memberList = new QListWidget(&dialog);
    memberList->setSelectionMode(QAbstractItemView::NoSelection);
    memberList->setMinimumHeight(180);

    const QString selfUserId = effectiveOwnerUserId();
    const QStringList members = groupMemberUserIds(conversation);
    for (const QString &userId : members) {
        if (userId == selfUserId) {
            continue;
        }

        auto *item = new QListWidgetItem(memberList);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        item->setData(Qt::UserRole, userId);
        item->setText(conversationDisplayName(userId));
    }
    layout->addWidget(memberList);

    auto *feedbackLabel = new QLabel(&dialog);
    feedbackLabel->setStyleSheet("color: #dc2626;");
    feedbackLabel->hide();
    layout->addWidget(feedbackLabel);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->addStretch();
    auto *cancelButton = new QPushButton(tr("Cancel"), &dialog);
    auto *removeButton = new QPushButton(tr("Remove Members"), &dialog);
    removeButton->setDefault(true);
    removeButton->setEnabled(memberList->count() > 0);
    buttonRow->addWidget(cancelButton);
    buttonRow->addWidget(removeButton);
    layout->addLayout(buttonRow);

    if (memberList->count() == 0) {
        feedbackLabel->setText(tr("There are no removable members in this group."));
        feedbackLabel->show();
    }

    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(removeButton, &QPushButton::clicked, &dialog, [&, this]() {
        QStringList selectedUserIds;
        for (int index = 0; index < memberList->count(); ++index) {
            QListWidgetItem *item = memberList->item(index);
            if (item && item->checkState() == Qt::Checked) {
                selectedUserIds.append(item->data(Qt::UserRole).toString());
            }
        }

        QStringList removedUserIds;
        QString errorMessage;
        if (!removeMembersFromGroupConversation(conversation,
                                                selectedUserIds,
                                                &removedUserIds,
                                                &errorMessage)) {
            feedbackLabel->setText(errorMessage);
            feedbackLabel->show();
            return;
        }

        const QString actorName =
            m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName;
        QStringList removedNames;
        for (const QString &userId : std::as_const(removedUserIds)) {
            removedNames.append(conversationDisplayName(userId));
        }
        sendGroupSystemMessage(conversation,
                               tr("%1 removed %2 from the group.")
                                   .arg(actorName, removedNames.join(QStringLiteral(", "))));
        notifyGroupMembershipChange(conversation,
                                    QStringLiteral("removed"),
                                    removedUserIds,
                                    groupMemberUserIds(conversation));
        refreshDemoUserLists();
        if (conversation == m_currentConversation) {
            openConversation(conversation, currentConversationPresenceText(conversation));
        }
        statusBar()->showMessage(tr("Group members updated"), 3000);
        appendLogEntry(QStringLiteral("group_members_removed id=%1 count=%2")
                           .arg(conversation)
                           .arg(removedUserIds.size()));
        dialog.accept();
    });

    dialog.exec();
}

void MainWindow::sendGroupSystemMessage(const QString &conversation, const QString &body)
{
    if (!isGroupConversation(conversation) || body.trimmed().isEmpty()) {
        return;
    }

    const QString localId =
        QStringLiteral("local-system-%1").arg(QDateTime::currentMSecsSinceEpoch());
    const QString timeText = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));

    saveMessageToDatabase(conversation,
                          localId,
                          QString(),
                          QString(),
                          tr("System"),
                          body.trimmed(),
                          QStringLiteral("system"),
                          QString(),
                          QString(),
                          timeText,
                          QStringLiteral("success"),
                          false);

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.message"));
    payload.insert(QStringLiteral("localId"), localId);
    payload.insert(QStringLiteral("conversation"), conversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(conversation));
    payload.insert(QStringLiteral("senderId"), QStringLiteral("system"));
    payload.insert(QStringLiteral("sender"), tr("System"));
    payload.insert(QStringLiteral("body"), body.trimmed());
    payload.insert(QStringLiteral("messageType"), QStringLiteral("system"));
    payload.insert(QStringLiteral("timeText"), timeText);

    if (m_webSocketClient->isConnected()) {
        m_webSocketClient->sendJson(payload);
    }

    refreshConversationPreviewFromDatabase(conversation, conversation == m_currentConversation);
    if (conversation == m_currentConversation) {
        loadConversationMessages(conversation);
    }
}

void MainWindow::notifyGroupMembershipChange(const QString &conversation,
                                             const QString &action,
                                             const QStringList &memberUserIds,
                                             const QStringList &currentMemberUserIds)
{
    if (!m_webSocketClient->isConnected() || !isGroupConversation(conversation) ||
        memberUserIds.isEmpty()) {
        return;
    }

    QJsonArray membersArray;
    for (const QString &userId : memberUserIds) {
        if (!userId.trimmed().isEmpty()) {
            membersArray.append(userId.trimmed());
        }
    }

    if (membersArray.isEmpty()) {
        return;
    }

    QJsonArray currentMembersArray;
    const QStringList effectiveCurrentMembers =
        currentMemberUserIds.isEmpty() ? groupMemberUserIds(conversation) : currentMemberUserIds;
    for (const QString &userId : effectiveCurrentMembers) {
        if (!userId.trimmed().isEmpty()) {
            currentMembersArray.append(userId.trimmed());
        }
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("group.membership"));
    payload.insert(QStringLiteral("conversation"), conversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(conversation));
    payload.insert(QStringLiteral("action"), action);
    payload.insert(QStringLiteral("memberUserIds"), membersArray);
    payload.insert(QStringLiteral("currentMemberUserIds"), currentMembersArray);
    payload.insert(QStringLiteral("actorUserId"), effectiveOwnerUserId());
    payload.insert(QStringLiteral("actorDisplayName"),
                   m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName);
    m_webSocketClient->sendJson(payload);
}

bool MainWindow::authenticateUser(const QString &username, const QString &password)
{
    return UserRepository::authenticateUser(m_database, username, password);
}

bool MainWindow::userExists(const QString &username) const
{
    return UserRepository::userExists(m_database, username);
}

bool MainWindow::registerUser(const QString &username,
                              const QString &displayName,
                              const QString &password,
                              QString *errorMessage)
{
    return UserRepository::registerUser(
        m_database, username, displayName, password, errorMessage);
}

QString MainWindow::displayNameForUserId(const QString &userId) const
{
    return UserRepository::displayNameForUserId(m_database, userId);
}

void MainWindow::showRegisterDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Create Account"));
    dialog.setModal(true);
    dialog.setMinimumWidth(460);
    dialog.setStyleSheet(
        "QDialog { background-color: #f6f8fb; }"
        "QLabel { background: transparent; border: none; color: #334155; }"
        "QLineEdit { border: 1px solid #cbd5e1; border-radius: 10px; padding: 0 12px; "
        "background: #ffffff; color: #0f172a; min-height: 38px; }"
        "QLineEdit:focus { border: 1px solid #2563eb; }"
        "QPushButton { border-radius: 10px; padding: 9px 16px; font-weight: 700; min-width: 110px; }");

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(28, 26, 28, 24);
    layout->setSpacing(14);

    auto *titleLabel = new QLabel(tr("Create a new PulseIM account"), &dialog);
    titleLabel->setStyleSheet("font-size: 22px; font-weight: 800; color: #0f172a;");
    layout->addWidget(titleLabel);

    auto *hintLabel = new QLabel(tr("Usernames are used for login and chat identity."), &dialog);
    hintLabel->setStyleSheet("color: #64748b; font-size: 13px;");
    hintLabel->setWordWrap(true);
    layout->addWidget(hintLabel);

    auto *formLayout = new QFormLayout();
    formLayout->setLabelAlignment(Qt::AlignLeft);
    formLayout->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    formLayout->setHorizontalSpacing(18);
    formLayout->setVerticalSpacing(12);

    auto *usernameEdit = new QLineEdit(&dialog);
    usernameEdit->setPlaceholderText(tr("Username"));
    auto *displayNameEdit = new QLineEdit(&dialog);
    displayNameEdit->setPlaceholderText(tr("Display name"));
    auto *passwordEdit = new QLineEdit(&dialog);
    passwordEdit->setEchoMode(QLineEdit::Password);
    passwordEdit->setPlaceholderText(tr("Password"));
    auto *confirmPasswordEdit = new QLineEdit(&dialog);
    confirmPasswordEdit->setEchoMode(QLineEdit::Password);
    confirmPasswordEdit->setPlaceholderText(tr("Confirm password"));

    formLayout->addRow(tr("Username"), usernameEdit);
    formLayout->addRow(tr("Display Name"), displayNameEdit);
    formLayout->addRow(tr("Password"), passwordEdit);
    formLayout->addRow(tr("Confirm Password"), confirmPasswordEdit);
    layout->addLayout(formLayout);

    auto *feedbackLabel = new QLabel(&dialog);
    feedbackLabel->setStyleSheet("color: #dc2626;");
    feedbackLabel->hide();
    layout->addWidget(feedbackLabel);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->addStretch();
    auto *cancelButton = new QPushButton(tr("Cancel"), &dialog);
    auto *createButton = new QPushButton(tr("Create Account"), &dialog);
    cancelButton->setCursor(Qt::PointingHandCursor);
    createButton->setCursor(Qt::PointingHandCursor);
    cancelButton->setStyleSheet(
        "QPushButton { background: #eef2f7; color: #0f172a; border: 1px solid #dbe4ee; }"
        "QPushButton:hover { background: #e2e8f0; }");
    createButton->setStyleSheet(
        "QPushButton { background: #2563eb; color: #ffffff; border: none; }"
        "QPushButton:hover { background: #1d4ed8; }");
    createButton->setDefault(true);
    buttonRow->addWidget(cancelButton);
    buttonRow->addWidget(createButton);
    layout->addLayout(buttonRow);

    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(createButton, &QPushButton::clicked, &dialog, [&, this]() {
        const QString username = usernameEdit->text().trimmed();
        const QString displayName = displayNameEdit->text().trimmed();
        const QString password = passwordEdit->text();
        const QString confirmPassword = confirmPasswordEdit->text();

        if (password != confirmPassword) {
            feedbackLabel->setText(tr("Passwords do not match."));
            feedbackLabel->show();
            return;
        }

        QString errorMessage;
        if (!registerUser(username, displayName, password, &errorMessage)) {
            feedbackLabel->setText(errorMessage);
            feedbackLabel->show();
            return;
        }

        ui->usernameLineEdit->setText(username);
        ui->passwordLineEdit->setText(password);
        ui->loginHintLabel->setText(tr("Account created. You can sign in now."));
        statusBar()->showMessage(tr("Registration successful"), 3000);
        appendLogEntry(QStringLiteral("register_success user=%1").arg(username));
        refreshDemoUserLists();
        dialog.accept();
    });

    dialog.exec();
}

void MainWindow::clearConversationDraft(const QString &conversation)
{
    MessageRepository::clearConversationDraft(
        m_database, effectiveOwnerUserId(), conversation);
}

void MainWindow::upsertConversationSessionKey(const QString &roomId, const QString &sessionKey)
{
    MessageRepository::upsertConversationSessionKey(
        m_database, effectiveOwnerUserId(), roomId, sessionKey);
}

QString MainWindow::conversationSessionKey(const QString &roomId) const
{
    return MessageRepository::conversationSessionKey(
        m_database, effectiveOwnerUserId(), roomId);
}

void MainWindow::initializeLoginPage()
{
    ui->loginPage->setStyleSheet("QWidget#loginPage { background-color: #f6f8fb; }");
    ui->loginPageLayout->setContentsMargins(0, 0, 0, 0);
    ui->loginPageLayout->setSpacing(0);
    ui->loginPageLayout->setAlignment(Qt::AlignCenter);
    ui->loginHeroFrame->hide();
    ui->loginHeroFrame->setMinimumWidth(0);
    ui->loginHeroFrame->setMaximumWidth(0);
    ui->loginHeroFrame->setStyleSheet(
        "QFrame#loginHeroFrame {"
        "background-color: #111827;"
        "border-radius: 16px;"
        "color: #f8fafc;"
        "}");
    ui->loginBrandLabel->setText(tr("PulseIM"));
    ui->loginBrandLabel->setStyleSheet(
        "background: transparent; border: none; font-size: 34px; font-weight: 800; color: #ffffff;");
    ui->loginIntroLabel->setText(tr("Messages, groups, files, and local history."));
    ui->loginIntroLabel->setStyleSheet(
        "background: transparent; border: none; font-size: 15px; color: #cbd5e1; line-height: 135%;");
    ui->loginFeatureFrame->hide();
    ui->loginCardFrame->setMinimumWidth(430);
    ui->loginCardFrame->setMaximumWidth(480);
    ui->loginCardFrame->setStyleSheet(
        "QFrame#loginCardFrame {"
        "background-color: #ffffff;"
        "border: 1px solid #dbe4ee;"
        "border-radius: 16px;"
        "}"
        "QFrame#loginCardFrame QLabel {"
        "background-color: transparent;"
        "border: none;"
        "}"
        "QFrame#loginCardFrame QCheckBox {"
        "background-color: transparent;"
        "border: none;"
        "}");
    ui->loginCardLayout->setContentsMargins(38, 36, 38, 34);
    ui->loginCardLayout->setSpacing(10);
    ui->loginTitleLabel->setText(tr("PulseIM"));
    ui->loginTitleLabel->setStyleSheet(
        "background-color: transparent; border: none; font-size: 30px; font-weight: 800; color: #0f172a;");
    ui->loginSubtitleLabel->setText(tr("Sign in to continue to your conversations."));
    ui->loginSubtitleLabel->setStyleSheet(
        "background-color: transparent; border: none; font-size: 15px; color: #64748b;");
    ui->usernameLabel->setStyleSheet(
        "background-color: transparent; border: none; font-weight: 700; color: #334155;");
    ui->passwordLabel->setStyleSheet(
        "background-color: transparent; border: none; font-weight: 700; color: #334155;");
    ui->usernameLineEdit->setStyleSheet(
        "QLineEdit { border: 1px solid #cbd5e1; border-radius: 10px; padding: 0 12px; "
        "background: #ffffff; color: #0f172a; }"
        "QLineEdit:focus { border: 1px solid #2563eb; }");
    ui->passwordLineEdit->setStyleSheet(ui->usernameLineEdit->styleSheet());
    ui->loginButton->setCursor(Qt::PointingHandCursor);
    ui->registerButton->setCursor(Qt::PointingHandCursor);
    ui->loginButton->setFocusPolicy(Qt::NoFocus);
    ui->registerButton->setFocusPolicy(Qt::NoFocus);
    ui->loginButton->setStyleSheet(
        "QPushButton { background-color: #2563eb; color: #ffffff; border: none; "
        "border-radius: 10px; font-weight: 700; padding: 10px 16px; }"
        "QPushButton:hover { background-color: #1d4ed8; }");
    ui->registerButton->setStyleSheet(
        "QPushButton { background-color: #eef2f7; color: #0f172a; border: 1px solid #dbe4ee; "
        "border-radius: 10px; font-weight: 700; padding: 10px 16px; }"
        "QPushButton:hover { background-color: #e2e8f0; }");

    QSettings settings(QStringLiteral("PulseIM"), QStringLiteral("PulseIM Widgets"));
    const bool rememberPassword =
        settings.value(QStringLiteral("rememberPassword"), true).toBool();
    ui->usernameLineEdit->setText(
        settings.value(QStringLiteral("lastUsername"), QStringLiteral("pulseim")).toString());
    ui->passwordLineEdit->setText(
        rememberPassword
            ? settings.value(QStringLiteral("lastPassword"), QStringLiteral("123456")).toString()
            : QString());
    ui->rememberPasswordCheckBox->setChecked(rememberPassword);
    ui->rememberPasswordCheckBox->setCursor(Qt::PointingHandCursor);
    ui->rememberPasswordCheckBox->setFocusPolicy(Qt::StrongFocus);
    ui->rememberPasswordCheckBox->setStyleSheet(
        "QCheckBox { background-color: transparent; border: none; color: #0f172a; spacing: 8px; padding: 4px 0; }"
        "QCheckBox::indicator { width: 18px; height: 18px; }");
    ui->loginHintLabel->setText(tr("Ready."));
    ui->loginHintLabel->setStyleSheet(
        "background-color: transparent; border: none; color: #64748b;");

    connect(ui->loginButton, &QPushButton::clicked, this, [this]() {
        attemptLogin();
    });

    connect(ui->registerButton, &QPushButton::clicked, this, [this]() {
        showRegisterDialog();
    });

    connect(ui->passwordLineEdit, &QLineEdit::returnPressed, this, [this]() {
        attemptLogin();
    });

    connect(ui->rememberPasswordCheckBox, &QCheckBox::toggled, this, [this](bool checked) {
        QSettings settings(QStringLiteral("PulseIM"), QStringLiteral("PulseIM Widgets"));
        settings.setValue(QStringLiteral("rememberPassword"), checked);
        if (!checked) {
            settings.remove(QStringLiteral("lastPassword"));
        }
    });
}

void MainWindow::initializeNavigation()
{
    ui->navigationFrame->setMinimumWidth(220);
    ui->navigationFrame->setMaximumWidth(240);
    ui->navigationFrame->setStyleSheet(
        "QFrame#navigationFrame { background-color: #18202b; color: #f9fafb; }");
    ui->brandLabel->setStyleSheet("font-size: 24px; font-weight: 800; color: #ffffff;");
    ui->brandSubtitleLabel->setStyleSheet(
        "background-color: rgba(255,255,255,0.08);"
        "border: 1px solid rgba(255,255,255,0.08);"
        "border-radius: 12px;"
        "padding: 10px 12px;"
        "color: #e5edf7;"
        "font-size: 13px;"
        "line-height: 135%;");
    ui->footerLabel->setStyleSheet("color: #a8b3c3; font-size: 12px;");
    const QString navButtonStyle =
        "QPushButton {"
        "border: none;"
        "border-radius: 10px;"
        "padding: 10px 14px;"
        "text-align: left;"
        "background-color: transparent;"
        "color: #d7dee9;"
        "font-weight: 600;"
        "}"
        "QPushButton:hover { background-color: rgba(255,255,255,0.075); }"
        "QPushButton:checked { background-color: #2f6fed; color: #ffffff; }";
    ui->navChatsButton->setStyleSheet(navButtonStyle);
    ui->navContactsButton->setStyleSheet(navButtonStyle);
    ui->navSettingsButton->setStyleSheet(navButtonStyle);
    ui->navChatsButton->setFocusPolicy(Qt::NoFocus);
    ui->navContactsButton->setFocusPolicy(Qt::NoFocus);
    ui->navSettingsButton->setFocusPolicy(Qt::NoFocus);
    ui->navChatsButton->setCursor(Qt::PointingHandCursor);
    ui->navContactsButton->setCursor(Qt::PointingHandCursor);
    ui->navSettingsButton->setCursor(Qt::PointingHandCursor);

    ui->listFrame->setMinimumWidth(340);
    ui->listFrame->setMaximumWidth(400);
    ui->listFrame->setStyleSheet(
        "QFrame#listFrame { background-color: #f6f8fb; border-right: 1px solid #e2e8f0; }");
    ui->listSectionTitleLabel->setStyleSheet("font-size: 19px; font-weight: 800; color: #0f172a;");
    ui->searchLineEdit->setStyleSheet(
        "QLineEdit { border: 1px solid #d0dae6; border-radius: 10px; padding: 0 12px; "
        "background: #ffffff; color: #0f172a; }"
        "QLineEdit:focus { border: 1px solid #2563eb; }");
    ui->conversationListWidget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    ui->conversationListWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->conversationListWidget->setFrameShape(QFrame::NoFrame);
    ui->conversationListWidget->setFocusPolicy(Qt::NoFocus);
    ui->conversationListWidget->setSpacing(4);
    ui->conversationListWidget->setStyleSheet(
        "QListWidget { background: transparent; border: none; }"
        "QListWidget::item { border-radius: 10px; margin: 2px 4px; }"
        "QListWidget::item:selected { background: #dbeafe; }"
        "QListWidget::item:hover { background: #eef6ff; }"
        "QScrollBar:vertical { background: transparent; width: 8px; margin: 4px 0; }"
        "QScrollBar::handle:vertical { background: #cbd5e1; border-radius: 4px; min-height: 32px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }");
    ui->contactsListWidget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    ui->contactsListWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->contactsListWidget->setFrameShape(QFrame::NoFrame);
    ui->contactsListWidget->setFocusPolicy(Qt::NoFocus);
    ui->contactsListWidget->setSpacing(4);
    ui->contactsListWidget->setStyleSheet(ui->conversationListWidget->styleSheet());

    ui->navChatsButton->setChecked(true);
    ui->contentStack->setCurrentIndex(0);
    ui->listSectionTitleLabel->setText(tr("Recent Conversations"));
    ui->chatTitleLabel->setText(tr("Select a conversation"));
    ui->chatSubtitleLabel->setText(tr("Choose a conversation to start chatting."));

    connect(ui->navChatsButton, &QPushButton::clicked, this, [this]() {
        ui->contentStack->setCurrentIndex(0);
        ui->listSectionTitleLabel->setText(tr("Recent Conversations"));
        statusBar()->showMessage(tr("Switched to recent conversations"), 3000);
    });

    connect(ui->navContactsButton, &QPushButton::clicked, this, [this]() {
        ui->contentStack->setCurrentIndex(1);
        ui->listSectionTitleLabel->setText(tr("Contacts"));
        statusBar()->showMessage(tr("Switched to contacts"), 3000);
    });

    connect(ui->navSettingsButton, &QPushButton::clicked, this, [this]() {
        openSettingsDialog();
    });

    connect(ui->conversationListWidget, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) {
                if (!item) {
                    return;
                }

                const QString conversationUserId =
                    item->data(ConversationUserIdRole).toString().trimmed();
                if (conversationUserId.isEmpty()) {
                    return;
                }

                openConversation(conversationUserId,
                                 tr("Conversation selected from recent conversations."));
            });

    ui->searchLineEdit->setPlaceholderText(tr("Search conversations or contacts"));
    connect(ui->searchLineEdit, &QLineEdit::textChanged, this, [this]() {
        applySearchFilter();
    });
}

void MainWindow::initializeNetwork()
{
    m_reconnectTimer->setInterval(2000);
    m_reconnectTimer->setSingleShot(false);
    m_typingThrottleTimer->setInterval(1200);
    m_typingThrottleTimer->setSingleShot(true);
    connect(m_typingThrottleTimer, &QTimer::timeout, this, [this]() {
        m_typingEventArmed = true;
    });

    m_typingIndicatorTimer->setInterval(2500);
    m_typingIndicatorTimer->setSingleShot(true);
    connect(m_typingIndicatorTimer, &QTimer::timeout, this, [this]() {
        ui->chatSubtitleLabel->setText(isGroupConversation(m_currentConversation)
                                           ? groupPresenceText(m_currentConversation)
                                           : m_currentChatSubtitleBase);
        ui->messageBubbleBodyLabel->setText(m_currentPreviewBubbleBase);
        m_typingIndicatorLabel->hide();
    });

    connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
        if (m_webSocketClient->isConnected()) {
            m_reconnectTimer->stop();
            return;
        }

        statusBar()->showMessage(tr("Trying to reconnect to WebSocket server..."), 2000);
        connectToConfiguredServer();
    });

    connect(m_webSocketClient, &WebSocketClient::connected, this, [this]() {
        m_reconnectTimer->stop();
        statusBar()->showMessage(tr("WebSocket connected"), 3000);
        if (m_waitingForLoginAck && !m_pendingLoginUserId.isEmpty()) {
            sendHello(m_pendingLoginUserId, m_pendingLoginDisplayName);
            return;
        }
        if (!m_currentUserId.isEmpty()) {
            sendHello();
            joinAllDemoConversationRooms();
            resendFailedMessages();
        }
    });

    connect(m_webSocketClient, &WebSocketClient::disconnected, this, [this]() {
        m_joinedRooms.clear();
        if (m_suspendReconnectOnLogout) {
            m_suspendReconnectOnLogout = false;
            statusBar()->showMessage(tr("WebSocket disconnected"), 3000);
            return;
        }
        statusBar()->showMessage(tr("WebSocket disconnected. Reconnecting..."), 3000);
        if (!m_reconnectTimer->isActive()) {
            m_reconnectTimer->start();
        }
    });

    connect(m_webSocketClient,
            &WebSocketClient::jsonReceived,
            this,
            &MainWindow::handleIncomingJson);

    connect(m_webSocketClient,
            &WebSocketClient::errorOccurred,
            this,
            &MainWindow::handleNetworkError);
}

void MainWindow::populateMockData()
{
    refreshDemoUserLists();
}

void MainWindow::refreshDemoUserLists()
{
    const QString selfUserId = effectiveOwnerUserId();
    const QStringList demoUsers = availableUserIds();
    const QStringList groupConversations = availableGroupConversations();
    const QString selectedConversation = m_currentConversation;
    ui->conversationListWidget->clear();
    ui->contactsListWidget->clear();

    for (const QString &userId : demoUsers) {
        if (userId == selfUserId) {
            continue;
        }

        const QString displayName = conversationDisplayName(userId);
        auto *conversationItem = new QListWidgetItem();
        conversationItem->setData(ConversationUserIdRole, userId);
        conversationItem->setData(ConversationIsGroupRole, false);
        conversationItem->setData(ConversationDisplayNameRole, displayName);
        conversationItem->setData(ConversationPreviewRole, tr("No messages yet"));
        ui->conversationListWidget->addItem(conversationItem);
        applyTwoLineItemWidget(ui->conversationListWidget,
                               conversationItem,
                               displayName,
                               tr("No messages yet"));

        const QString avatar = displayName.left(1).toUpper();
        const QString statusText = m_onlineUsers.contains(userId) ? tr("Online") : tr("Offline");
        auto *contactItem = new QListWidgetItem();
        contactItem->setData(ContactUserIdRole, userId);
        contactItem->setData(ContactIsGroupRole, false);
        contactItem->setData(ContactDisplayNameRole, displayName);
        contactItem->setData(ContactStatusRole, statusText);
        ui->contactsListWidget->addItem(contactItem);
        applyTwoLineItemWidget(ui->contactsListWidget,
                               contactItem,
                               displayName,
                               statusText);
    }

    for (const QString &conversation : groupConversations) {
        const QString displayName = conversationDisplayName(conversation);
        auto *conversationItem = new QListWidgetItem();
        conversationItem->setData(ConversationUserIdRole, conversation);
        conversationItem->setData(ConversationIsGroupRole, true);
        conversationItem->setData(ConversationDisplayNameRole, displayName);
        conversationItem->setData(ConversationPreviewRole, tr("No messages yet"));
        ui->conversationListWidget->addItem(conversationItem);
        applyTwoLineItemWidget(ui->conversationListWidget,
                               conversationItem,
                               displayName,
                               tr("No messages yet"));

        auto *contactItem = new QListWidgetItem();
        contactItem->setData(ContactUserIdRole, conversation);
        contactItem->setData(ContactIsGroupRole, true);
        contactItem->setData(ContactDisplayNameRole, displayName);
        contactItem->setData(ContactStatusRole, tr("Group chat"));
        ui->contactsListWidget->addItem(contactItem);
        applyTwoLineItemWidget(ui->contactsListWidget,
                               contactItem,
                               displayName,
                               tr("Group chat"));
    }

    if (ui->conversationListWidget->count() > 0) {
        bool restoredSelection = false;
        for (int index = 0; index < ui->conversationListWidget->count(); ++index) {
            QListWidgetItem *item = ui->conversationListWidget->item(index);
            if (!item) {
                continue;
            }

            const QString conversationUserId = item->data(ConversationUserIdRole).toString().trimmed();
            if (conversationUserId == selectedConversation) {
                ui->conversationListWidget->setCurrentRow(index);
                restoredSelection = true;
                break;
            }
        }

        if (!restoredSelection) {
            ui->conversationListWidget->setCurrentRow(0);
        }
    }

    for (const QString &userId : demoUsers) {
        if (userId != selfUserId) {
            refreshConversationPreviewFromDatabase(userId, userId == selectedConversation);
        }
    }

    for (const QString &conversation : groupConversations) {
        refreshConversationPreviewFromDatabase(conversation, conversation == selectedConversation);
    }

    applySearchFilter();
}

void MainWindow::joinAllDemoConversationRooms()
{
    if (m_currentUserId.isEmpty()) {
        return;
    }

    const QStringList demoUsers = availableUserIds();
    for (const QString &userId : demoUsers) {
        if (userId == m_currentUserId) {
            continue;
        }

        joinConversationRoom(userId);
    }

    const QStringList groupConversations = availableGroupConversations();
    for (const QString &conversation : groupConversations) {
        joinConversationRoom(conversation);
    }
}

void MainWindow::initializeContactsPage()
{
    connect(ui->contactsListWidget, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) {
                if (!item) {
                    return;
                }

                const QString userId = item->data(ContactUserIdRole).toString().trimmed();
                if (userId.isEmpty()) {
                    return;
                }
                const QString displayName = conversationDisplayName(userId);

                ui->navChatsButton->setChecked(true);
                ui->contentStack->setCurrentIndex(0);
                ui->listSectionTitleLabel->setText(tr("Recent Conversations"));

                openConversation(userId, currentConversationPresenceText(userId));
                statusBar()->showMessage(
                    tr("Opened conversation: %1").arg(displayName), 3000);
            });
}

void MainWindow::initializeChatPage()
{
    ui->chatFrame->setStyleSheet("QFrame#chatFrame { background-color: #ffffff; }");
    ui->chatHeaderFrame->setStyleSheet(
        "QFrame#chatHeaderFrame { background-color: #ffffff; border-bottom: 1px solid #e5ebf2; }");
    ui->chatTitleLabel->setStyleSheet("font-size: 22px; font-weight: 800; color: #0f172a;");
    ui->chatSubtitleLabel->setStyleSheet("color: #64748b; font-size: 13px;");
    ui->chatSubtitleLabel->setWordWrap(true);
    ui->chatInfoFrame->setVisible(false);
    ui->composerPlaceholderFrame->setStyleSheet(
        "QFrame#composerPlaceholderFrame { background-color: #ffffff; border-top: 1px solid #e5ebf2; }");
    ui->messageListWidget->setSpacing(6);
    ui->messageListWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    ui->messageListWidget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    ui->messageListWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->messageListWidget->setFrameShape(QFrame::NoFrame);
    ui->messageListWidget->setFocusPolicy(Qt::NoFocus);
    ui->messageListWidget->setStyleSheet(
        "QListWidget { background-color: #f6f8fb; border: none; padding: 10px; }"
        "QListWidget::item { border: none; background: transparent; }"
        "QScrollBar:vertical { background: transparent; width: 8px; margin: 4px 0; }"
        "QScrollBar::handle:vertical { background: #cbd5e1; border-radius: 4px; min-height: 32px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }");
    if (!m_chatSearchLineEdit) {
        m_chatSearchLineEdit = new QLineEdit(ui->chatHeaderFrame);
        m_chatSearchLineEdit->setObjectName(QStringLiteral("chatSearchLineEdit"));
        m_chatSearchLineEdit->setPlaceholderText(
            tr("Search messages in this conversation"));
        m_chatSearchLineEdit->setClearButtonEnabled(true);
        m_chatSearchLineEdit->setStyleSheet(
            "QLineEdit {"
            "border: 1px solid #dbe4ee;"
            "border-radius: 10px;"
            "padding: 8px 12px;"
            "background-color: #f8fafc;"
            "color: #0f172a;"
            "}");
        if (ui->chatHeaderLayout) {
            ui->chatHeaderLayout->addWidget(m_chatSearchLineEdit);
        }
        connect(m_chatSearchLineEdit, &QLineEdit::textChanged, this, [this]() {
            if (!m_currentConversation.isEmpty()) {
                loadConversationMessages(m_currentConversation);
            }
        });
    }
    ui->messageInputPlaceholder->setPlaceholderText(
        tr("Type a message here. Press Enter or click Send."));
    ui->messageInputPlaceholder->installEventFilter(this);
    ui->messageInputPlaceholder->setStyleSheet(
        "QLineEdit { border: 1px solid #d0dae6; border-radius: 18px; padding: 0 14px; "
        "background: #ffffff; color: #0f172a; }"
        "QLineEdit:focus { border: 1px solid #2563eb; }");
    ui->sendButtonPlaceholder->setText(tr("Send"));
    ui->fileButtonPlaceholder->setText(tr("File"));
    ui->sendButtonPlaceholder->setCursor(Qt::PointingHandCursor);
    ui->fileButtonPlaceholder->setCursor(Qt::PointingHandCursor);
    ui->sendButtonPlaceholder->setFocusPolicy(Qt::NoFocus);
    ui->fileButtonPlaceholder->setFocusPolicy(Qt::NoFocus);
    ui->sendButtonPlaceholder->setStyleSheet(
        "QPushButton { background-color: #2563eb; color: #ffffff; border: none; "
        "border-radius: 18px; font-weight: 700; padding: 8px 18px; }"
        "QPushButton:hover { background-color: #1d4ed8; }");
    ui->fileButtonPlaceholder->setStyleSheet(
        "QPushButton { background-color: #eef2f7; color: #0f172a; border: 1px solid #dbe4ee; "
        "border-radius: 18px; font-weight: 700; padding: 8px 16px; }"
        "QPushButton:hover { background-color: #e2e8f0; }");
    m_typingIndicatorLabel->setParent(ui->messageListWidget);
    m_typingIndicatorLabel->setStyleSheet(
        "QLabel {"
        "color: #64748b;"
        "background-color: #eef2f7;"
        "border: 1px solid #dbe4ee;"
        "border-radius: 12px;"
        "padding: 6px 10px;"
        "font-size: 12px;"
        "}");
    m_typingIndicatorLabel->move(18, ui->messageListWidget->height() - 44);
    m_typingIndicatorLabel->hide();

    connect(ui->fileButtonPlaceholder, &QPushButton::clicked, this, [this]() {
        sendFileMessage();
    });

    connect(ui->sendButtonPlaceholder, &QPushButton::clicked, this, [this]() {
        sendCurrentMessage();
    });

    connect(ui->messageInputPlaceholder, &QLineEdit::returnPressed, this, [this]() {
        sendCurrentMessage();
    });

    connect(ui->messageInputPlaceholder, &QLineEdit::textEdited, this, [this](const QString &text) {
        if (!m_currentConversation.isEmpty()) {
            saveConversationDraft(m_currentConversation, text);
        }
        if (!text.trimmed().isEmpty()) {
            sendTypingEvent();
        }
    });

    connect(ui->messageListWidget,
            &QListWidget::customContextMenuRequested,
            this,
            &MainWindow::showMessageContextMenu);
}

void MainWindow::initializeTrayIcon()
{
    // Tray hiding/notifications are intentionally disabled because tray availability
    // is not reliable across the target Windows environments for this project.
}

void MainWindow::attemptLogin()
{
    const QString username = ui->usernameLineEdit->text().trimmed();
    const QString password = ui->passwordLineEdit->text();

    if (username.isEmpty() || password.isEmpty()) {
        ui->loginHintLabel->setText(tr("Username and password cannot be empty."));
        statusBar()->showMessage(tr("Login failed: empty credentials"), 3000);
        return;
    }

    if (authenticateUser(username, password)) {
        QSettings settings(QStringLiteral("PulseIM"), QStringLiteral("PulseIM Widgets"));
        settings.setValue(QStringLiteral("lastUsername"), username);
        settings.setValue(QStringLiteral("rememberPassword"),
                          ui->rememberPasswordCheckBox->isChecked());
        if (ui->rememberPasswordCheckBox->isChecked()) {
            settings.setValue(QStringLiteral("lastPassword"), password);
        } else {
            settings.remove(QStringLiteral("lastPassword"));
        }
        appendLogEntry(QStringLiteral("login_success user=%1").arg(username));
        ui->loginHintLabel->setText(tr("Connecting to your messaging workspace..."));
        m_pendingLoginUserId = username;
        m_pendingLoginDisplayName = displayNameForUserId(username);
        m_waitingForLoginAck = true;
        m_suspendReconnectOnLogout = false;
        if (!m_webSocketClient->isConnected()) {
            connectToConfiguredServer();
        } else {
            sendHello(m_pendingLoginUserId, m_pendingLoginDisplayName);
        }
        return;
    }

    appendLogEntry(QStringLiteral("login_failed user=%1").arg(username));
    ui->loginHintLabel->setText(tr("Incorrect username or password."));
    statusBar()->showMessage(tr("Login failed: incorrect username or password"), 3000);
}

void MainWindow::showMainWorkspace(const QString &username)
{
    m_currentUserId = username;
    m_currentDisplayName = displayNameForUserId(username);
    m_pendingLoginUserId.clear();
    m_pendingLoginDisplayName.clear();
    m_waitingForLoginAck = false;
    removeSelfConversationArtifacts();
    cleanupPlaceholderConversationArtifacts();
    refreshUnreadCountsFromDatabase();
    refreshDemoUserLists();
    ui->rootStackedWidget->setCurrentWidget(ui->workspacePage);
    ui->brandSubtitleLabel->setText(
        tr("Signed in\n%1\n@%2").arg(m_currentDisplayName, username));
    statusBar()->showMessage(tr("Login successful"), 3000);

    QString preferredConversation;
    for (int index = 0; index < ui->conversationListWidget->count(); ++index) {
        QListWidgetItem *item = ui->conversationListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString conversationUserId = item->data(ConversationUserIdRole).toString().trimmed();
        if (!conversationUserId.isEmpty() && conversationUserId != username) {
            preferredConversation = conversationUserId;
            break;
        }
    }

    if (preferredConversation.isEmpty()) {
        preferredConversation = username == QStringLiteral("pulseim")
                                    ? QStringLiteral("Lin")
                                    : QStringLiteral("pulseim");
    }

    openConversation(preferredConversation,
                     currentConversationPresenceText(preferredConversation));
    joinAllDemoConversationRooms();
}

void MainWindow::openConversation(const QString &displayName, const QString &subtitle)
{
    if (displayName.isEmpty() ||
        (!isGroupConversation(displayName) && displayName == effectiveOwnerUserId())) {
        statusBar()->showMessage(tr("Cannot open a conversation with yourself"), 3000);
        return;
    }

    if (!m_currentConversation.isEmpty() && m_currentConversation != displayName) {
        saveConversationDraft(m_currentConversation, ui->messageInputPlaceholder->text());
    }

    m_currentConversation = displayName;
    markConversationMessagesReadLocally(displayName);
    m_unreadCounts.remove(displayName);
    m_currentChatSubtitleBase = subtitle;
    m_typingIndicatorTimer->stop();
    m_typingIndicatorLabel->hide();
    if (m_chatSearchLineEdit) {
        const QSignalBlocker blocker(m_chatSearchLineEdit);
        m_chatSearchLineEdit->clear();
    }

    const QString conversationName = conversationDisplayName(displayName);
    ui->chatTitleLabel->setText(conversationName);
    ui->chatInfoFrame->setVisible(false);
    if (isGroupConversation(displayName)) {
        const QStringList memberIds = groupMemberUserIds(displayName);
        QStringList memberNames;
        for (const QString &memberId : memberIds) {
            memberNames.append(conversationDisplayName(memberId));
        }

        QString memberSummary = memberNames.join(QStringLiteral(", "));
        if (memberSummary.isEmpty()) {
            memberSummary = tr("No members");
        }

        ui->chatSubtitleLabel->setText(groupPresenceText(displayName));

        ui->chatPlaceholderBodyLabel->setText(
            tr("Members (%1): %2")
                .arg(memberNames.size())
                .arg(memberSummary));
    } else {
        ui->chatSubtitleLabel->setText(m_currentChatSubtitleBase);
        ui->chatPlaceholderBodyLabel->setText(
            tr("Direct conversation with %1. Message history, files, and status updates stay synced locally.")
                .arg(conversationName));
    }
    m_currentPreviewBubbleBase =
        isGroupConversation(displayName)
            ? tr("Group activity, member changes, and encrypted message history stay available here.")
            : tr("Encrypted messages, files, and delivery state stay available on this device.");
    ui->messageBubbleBodyLabel->setText(m_currentPreviewBubbleBase);

    joinConversationRoom(displayName);
    loadConversationMessages(displayName);
    sendReadReceiptsForConversation(displayName);
    refreshCurrentConversationPresence();
    refreshConversationPreviewFromDatabase(displayName, true);
    ui->messageInputPlaceholder->setText(loadConversationDraft(displayName));
}

void MainWindow::addMessageBubble(const QString &localId,
                                  const QString &sender,
                                  const QString &message,
                                  const QString &messageType,
                                  const QString &fileName,
                                  const QString &filePath,
                                  const QString &timeText,
                                  const QString &status,
                                  bool isOutgoing)
{
    auto *item = new QListWidgetItem(ui->messageListWidget);
    std::function<void()> openFileAction;
    if (messageType == QStringLiteral("file") && !filePath.isEmpty()) {
        const QString conversation = m_currentConversation;
        openFileAction = [this, conversation, filePath, fileName]() {
            openStoredFileForConversation(conversation, filePath, fileName);
        };
    }
    auto *bubble =
        new MessageBubbleWidget(sender,
                                message,
                                messageType,
                                fileName,
                                filePath,
                                timeText,
                                status,
                                std::move(openFileAction),
                                isOutgoing,
                                ui->messageListWidget);

    item->setSizeHint(QSize(0, bubble->sizeHint().height() + 8));
    item->setData(Qt::UserRole, localId);
    item->setData(Qt::UserRole + 1, status);
    ui->messageListWidget->addItem(item);
    ui->messageListWidget->setItemWidget(item, bubble);

    if (!localId.isEmpty()) {
        m_messageItemsByLocalId.insert(localId, item);
    }
}

void MainWindow::updateMessageStatus(const QString &localId, const QString &status)
{
    if (localId.isEmpty() || !m_messageItemsByLocalId.contains(localId)) {
        return;
    }

    updateMessageStatusInDatabase(localId, status);

    QListWidgetItem *item = m_messageItemsByLocalId.value(localId);
    if (!item) {
        return;
    }

    item->setData(Qt::UserRole + 1, status);
    if (auto *bubble = dynamic_cast<MessageBubbleWidget *>(
            ui->messageListWidget->itemWidget(item))) {
        bubble->setStatusText(statusDisplayText(status, QString(), QString()));
    }
}

void MainWindow::updateVisibleMessageStatus(const QString &localId,
                                            const QString &messageId,
                                            const QString &status,
                                            const QString &deliveredAt,
                                            const QString &readAt)
{
    QListWidgetItem *item = nullptr;
    if (!localId.isEmpty()) {
        item = m_messageItemsByLocalId.value(localId, nullptr);
    }
    if (!item && !messageId.isEmpty()) {
        item = m_messageItemsByLocalId.value(messageId, nullptr);
    }

    if (!item && !messageId.isEmpty() && m_database.isOpen()) {
        const QString resolvedLocalId =
            MessageRepository::localIdForMessageId(m_database, effectiveOwnerUserId(), messageId);
        item = m_messageItemsByLocalId.value(resolvedLocalId, nullptr);
        if (item) {
            m_messageItemsByLocalId.insert(messageId, item);
        }
    }

    if (!item) {
        return;
    }

    item->setData(Qt::UserRole + 1, status);
    if (!messageId.isEmpty()) {
        m_messageItemsByLocalId.insert(messageId, item);
    }
    if (auto *bubble = dynamic_cast<MessageBubbleWidget *>(
            ui->messageListWidget->itemWidget(item))) {
        bubble->setStatusText(statusDisplayText(status, deliveredAt, readAt));
    }
}

void MainWindow::updateMessageAckInDatabase(const QString &localId,
                                            const QString &messageId,
                                            const QString &status)
{
    MessageRepository::updateMessageAck(
        m_database, effectiveOwnerUserId(), localId, messageId, status);
}

void MainWindow::loadConversationMessages(const QString &displayName)
{
    ui->messageListWidget->clear();
    m_messageItemsByLocalId.clear();
    const QString searchKeyword = m_chatSearchLineEdit ? m_chatSearchLineEdit->text().trimmed()
                                                       : ui->searchLineEdit->text().trimmed();
    const QString loweredSearchKeyword = searchKeyword.toLower();

    if (!m_database.isOpen()) {
        addMessageBubble(QString(),
                         displayName,
                         tr("Database is not available, so history cannot be loaded."),
                         QStringLiteral("text"),
                         QString(),
                         QString(),
                         tr("--:--"),
                         QStringLiteral("failed"),
                         false);
        return;
    }

    seedConversationIfNeeded(displayName);

    const QList<MessageRepository::MessageRecord> messages =
        MessageRepository::conversationMessages(m_database,
                                                effectiveOwnerUserId(),
                                                displayName,
                                                loweredSearchKeyword.isEmpty()
                                                    ? RecentMessageLoadLimit
                                                    : 0);

    for (const MessageRepository::MessageRecord &message : messages) {
        const QString localId = message.localId;
        const QString messageId = message.messageId;
        const QString senderUserId = message.senderUserId;
        const QString sender = message.sender;
        const QString body = message.body;
        const QString messageType = message.messageType;
        const QString fileName =
            FileService::decryptFileName(fileEncryptionKeyForConversation(displayName),
                                         message.fileName);
        const QString filePath = message.filePath;
        const QString timeText = message.timeText;
        const QString status = message.status;
        const QString deliveredAt = message.deliveredAt;
        const QString readAt = message.readAt;
        const bool isOutgoing = message.isOutgoing;
        const bool isRecalled = message.isRecalled;
        const QString displaySender =
            isOutgoing ? tr("Me")
                       : (senderUserId.isEmpty() ? sender : conversationDisplayName(senderUserId));
        const QString displayBody = isRecalled ? tr("[Message recalled]")
                                               : displayMessageBody(displayName,
                                                                    messageType,
                                                                    body,
                                                                    fileName);
        if (!loweredSearchKeyword.isEmpty()) {
            const QString searchableText =
                QStringLiteral("%1 %2 %3")
                    .arg(displaySender, displayBody, isRecalled ? QString() : fileName)
                    .toLower();
            if (!searchableText.contains(loweredSearchKeyword)) {
                continue;
            }
        }

        addMessageBubble(localId.isEmpty() ? messageId : localId,
                         displaySender,
                         highlightSearchMatches(displayBody, searchKeyword),
                         isRecalled ? QStringLiteral("text")
                                    : (messageType.isEmpty() ? QStringLiteral("text")
                                                             : messageType),
                         isRecalled ? QString() : fileName,
                         isRecalled ? QString() : filePath,
                         timeText,
                         statusDisplayText(status, deliveredAt, readAt),
                         isOutgoing);
    }

    ui->messageListWidget->scrollToBottom();
    if (ui->messageListWidget->count() == 0 && !loweredSearchKeyword.isEmpty()) {
        addMessageBubble(QString(),
                         displayName,
                         tr("No messages match \"%1\".").arg(searchKeyword),
                         QStringLiteral("text"),
                         QString(),
                         QString(),
                         tr("--:--"),
                         QString(),
                         false);
    }
}

void MainWindow::sendCurrentMessage()
{
    if (m_currentConversation.isEmpty()) {
        statusBar()->showMessage(tr("Please open a conversation first"), 3000);
        return;
    }

    const QString message = ui->messageInputPlaceholder->text().trimmed();
    if (message.isEmpty()) {
        statusBar()->showMessage(tr("Cannot send an empty message"), 3000);
        return;
    }

    const QString timeText = QDateTime::currentDateTime().toString("HH:mm");
    const QString localId =
        QStringLiteral("local-%1").arg(QDateTime::currentMSecsSinceEpoch());
    const QString senderId =
        m_currentUserId.isEmpty() ? QStringLiteral("pulseim") : m_currentUserId;
    const QString senderName =
        m_currentDisplayName.isEmpty() ? senderId : m_currentDisplayName;

    const QString encryptedMessage =
        encryptMessageBodyForConversation(m_currentConversation, message);

    addMessageBubble(localId,
                     tr("Me"),
                     message,
                     QStringLiteral("text"),
                     QString(),
                     QString(),
                     timeText,
                     QStringLiteral("sending"),
                     true);
    saveMessageToDatabase(m_currentConversation,
                          localId,
                          QString(),
                          senderId,
                          tr("Me"),
                          encryptedMessage,
                          QStringLiteral("text"),
                          QString(),
                          QString(),
                          timeText,
                          QStringLiteral("sending"),
                          true);

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.message"));
    payload.insert(QStringLiteral("localId"), localId);
    payload.insert(QStringLiteral("conversation"), m_currentConversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(m_currentConversation));
    payload.insert(QStringLiteral("senderId"), senderId);
    payload.insert(QStringLiteral("sender"), senderName);
    payload.insert(QStringLiteral("body"), encryptedMessage);
    payload.insert(QStringLiteral("messageType"), QStringLiteral("text"));
    payload.insert(QStringLiteral("timeText"), timeText);

    if (!m_webSocketClient->sendJson(payload)) {
        updateMessageStatus(localId, QStringLiteral("failed"));
    } else {
        upsertConversationPreview(m_currentConversation, message, true);
        appendLogEntry(
            QStringLiteral("send_text conversation=%1 localId=%2").arg(m_currentConversation, localId));
    }

    clearConversationDraft(m_currentConversation);
    ui->messageInputPlaceholder->clear();
    ui->messageListWidget->scrollToBottom();
    statusBar()->showMessage(tr("Message queued for WebSocket sending"), 3000);
}

void MainWindow::sendFileMessage()
{
    if (m_currentConversation.isEmpty()) {
        statusBar()->showMessage(tr("Please open a conversation first"), 3000);
        return;
    }

    const QString sourcePath =
        QFileDialog::getOpenFileName(this, tr("Select a file to send"), QDir::homePath());
    if (sourcePath.isEmpty()) {
        return;
    }

    QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists() || !sourceInfo.isFile()) {
        statusBar()->showMessage(tr("Selected file is not available"), 3000);
        return;
    }

    QDir uploadsDir(FileService::uploadsDirectoryPath());
    if (!uploadsDir.exists() && !uploadsDir.mkpath(QStringLiteral("."))) {
        statusBar()->showMessage(tr("Failed to create uploads directory"), 3000);
        return;
    }

    const QString uniqueName = QStringLiteral("%1_%2")
                                   .arg(QDateTime::currentMSecsSinceEpoch())
                                   .arg(CryptoService::randomSessionKey().left(16));
    const QString targetPath = uploadsDir.filePath(uniqueName + QStringLiteral(".bin"));
    if (QFile::exists(targetPath)) {
        QFile::remove(targetPath);
    }
    if (!FileService::encryptFile(fileEncryptionKeyForConversation(m_currentConversation),
                                  sourcePath,
                                  targetPath)) {
        statusBar()->showMessage(tr("Failed to encrypt file into uploads"), 3000);
        return;
    }

    const QString timeText = QDateTime::currentDateTime().toString("HH:mm");
    const QString localId =
        QStringLiteral("local-file-%1").arg(QDateTime::currentMSecsSinceEpoch());
    const QString senderId =
        m_currentUserId.isEmpty() ? QStringLiteral("pulseim") : m_currentUserId;
    const QString senderName =
        m_currentDisplayName.isEmpty() ? senderId : m_currentDisplayName;
    const QString body =
        previewTextForMessage(QStringLiteral("file"), QString(), sourceInfo.fileName());
    const QString encryptedBody =
        encryptMessageBodyForConversation(m_currentConversation, body);
    const QString encryptedFileName =
        FileService::encryptFileName(fileEncryptionKeyForConversation(m_currentConversation),
                                     sourceInfo.fileName());

    addMessageBubble(localId,
                     tr("Me"),
                     body,
                     QStringLiteral("file"),
                     sourceInfo.fileName(),
                     targetPath,
                     timeText,
                     QStringLiteral("sending"),
                     true);
    saveMessageToDatabase(m_currentConversation,
                          localId,
                          QString(),
                          senderId,
                          tr("Me"),
                          encryptedBody,
                          QStringLiteral("file"),
                          encryptedFileName,
                          targetPath,
                          timeText,
                          QStringLiteral("sending"),
                          true);

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.message"));
    payload.insert(QStringLiteral("localId"), localId);
    payload.insert(QStringLiteral("conversation"), m_currentConversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(m_currentConversation));
    payload.insert(QStringLiteral("senderId"), senderId);
    payload.insert(QStringLiteral("sender"), senderName);
    payload.insert(QStringLiteral("body"), encryptedBody);
    payload.insert(QStringLiteral("messageType"), QStringLiteral("file"));
    payload.insert(QStringLiteral("fileName"), encryptedFileName);
    payload.insert(QStringLiteral("filePath"), targetPath);
    payload.insert(QStringLiteral("timeText"), timeText);

    if (!m_webSocketClient->sendJson(payload)) {
        updateMessageStatus(localId, QStringLiteral("failed"));
    } else {
        upsertConversationPreview(m_currentConversation, body, true);
        appendLogEntry(QStringLiteral("send_file conversation=%1 localId=%2 extension=%3")
                           .arg(m_currentConversation, localId, sourceInfo.suffix().toLower()));
    }

    clearConversationDraft(m_currentConversation);
    ui->messageListWidget->scrollToBottom();
    statusBar()->showMessage(tr("File queued for WebSocket sending"), 3000);
}

void MainWindow::saveMessageToDatabase(const QString &conversation,
                                       const QString &localId,
                                       const QString &messageId,
                                       const QString &senderUserId,
                                       const QString &sender,
                                       const QString &message,
                                       const QString &messageType,
                                       const QString &fileName,
                                       const QString &filePath,
                                       const QString &timeText,
                                       const QString &status,
                                       bool isOutgoing)
{
    MessageRepository::saveMessage(m_database,
                                   effectiveOwnerUserId(),
                                   conversation,
                                   localId,
                                   messageId,
                                   senderUserId,
                                   sender,
                                   message,
                                   messageType,
                                   fileName,
                                   filePath,
                                   timeText,
                                   status,
                                   isOutgoing);
}

void MainWindow::updateMessageStatusInDatabase(const QString &localId, const QString &status)
{
    MessageRepository::updateMessageStatus(
        m_database, effectiveOwnerUserId(), localId, status);
}

void MainWindow::updateMessageReadByMessageId(const QString &messageId,
                                              const QString &status,
                                              const QString &readAt)
{
    MessageRepository::updateMessageReadByMessageId(
        m_database, effectiveOwnerUserId(), messageId, status, readAt);
}

void MainWindow::updateMessageDeliveredByMessageId(const QString &messageId,
                                                   const QString &status,
                                                   const QString &deliveredAt)
{
    MessageRepository::updateMessageDeliveredByMessageId(
        m_database, effectiveOwnerUserId(), messageId, status, deliveredAt);
}

void MainWindow::updateMessageDeliveredByIds(const QString &localId,
                                             const QString &messageId,
                                             const QString &status,
                                             const QString &deliveredAt)
{
    MessageRepository::updateMessageDeliveredByIds(m_database,
                                                   effectiveOwnerUserId(),
                                                   localId,
                                                   messageId,
                                                   status,
                                                   deliveredAt);
}

void MainWindow::handleIncomingJson(const QJsonObject &payload)
{
    const QString type = payload.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("server.welcome")) {
        m_clientId = payload.value(QStringLiteral("clientId")).toString();
        return;
    }

    if (type == QStringLiteral("hello.ack")) {
        const QString userId = payload.value(QStringLiteral("userId")).toString();
        const QString displayName = payload.value(QStringLiteral("displayName")).toString();
        if (!userId.isEmpty()) {
            m_currentUserId = userId;
        }
        if (!displayName.isEmpty()) {
            m_currentDisplayName = displayName;
        }
        statusBar()->showMessage(tr("Hello acknowledged as %1").arg(
                                     m_currentDisplayName.isEmpty() ? tr("unknown")
                                                                    : m_currentDisplayName),
                                 3000);
        if (m_waitingForLoginAck) {
            showMainWorkspace(m_currentUserId);
            resendFailedMessages();
        }
        return;
    }

    if (type == QStringLiteral("error")) {
        const QString code = payload.value(QStringLiteral("code")).toString();
        const QString message = payload.value(QStringLiteral("message")).toString();

        if (code == QStringLiteral("duplicate_login")) {
            const QString userId = payload.value(QStringLiteral("userId")).toString();
            ui->loginHintLabel->setText(
                tr("This account is already signed in on another client. Sign out there first."));
            statusBar()->showMessage(message.isEmpty() ? tr("Duplicate login blocked") : message,
                                     5000);
            m_waitingForLoginAck = false;
            m_pendingLoginUserId.clear();
            m_pendingLoginDisplayName.clear();
            if (m_webSocketClient->isConnected()) {
                m_suspendReconnectOnLogout = true;
                m_webSocketClient->disconnectFromServer();
            }
            m_currentConversation.clear();
            m_currentUserId.clear();
            m_currentDisplayName.clear();
            m_joinedRooms.clear();
            m_unreadCounts.clear();
            m_onlineUsers.clear();
            ui->messageInputPlaceholder->clear();
            ui->messageListWidget->clear();
            ui->conversationListWidget->clear();
            ui->contactsListWidget->clear();
            populateMockData();
            refreshDemoUserLists();
            ui->usernameLineEdit->setText(userId);
            ui->rootStackedWidget->setCurrentWidget(ui->loginPage);
            appendLogEntry(QStringLiteral("duplicate_login_blocked user=%1").arg(userId));
            return;
        }

        statusBar()->showMessage(message.isEmpty() ? tr("Server returned an error") : message,
                                 4000);
        return;
    }

    if (type == QStringLiteral("room.joined")) {
        const QString roomId = payload.value(QStringLiteral("roomId")).toString();
        const QString sessionKey = payload.value(QStringLiteral("sessionKey")).toString();
        if (!roomId.isEmpty()) {
            if (!sessionKey.isEmpty()) {
                upsertConversationSessionKey(roomId, sessionKey);
            }
            m_joinedRooms.insert(roomId);
            statusBar()->showMessage(tr("Joined room: %1").arg(roomId), 3000);
        }
        return;
    }

    if (type == QStringLiteral("presence.snapshot")) {
        const QJsonArray users = payload.value(QStringLiteral("users")).toArray();
        m_onlineUsers.clear();
        for (const QJsonValue &value : users) {
            const QJsonObject userObject = value.toObject();
            const QString userId = userObject.value(QStringLiteral("userId")).toString();
            if (!userId.isEmpty()) {
                m_onlineUsers.insert(userId);
            }
        }
        refreshDemoUserLists();
        refreshContactsPresence();
        refreshCurrentConversationPresence();
        statusBar()->showMessage(tr("Presence updated: %1 client(s) online").arg(users.size()),
                                 3000);
        return;
    }

    if (type == QStringLiteral("group.membership")) {
        const QString conversation = payload.value(QStringLiteral("conversation")).toString();
        const QString action = payload.value(QStringLiteral("action")).toString();
        const QJsonArray members = payload.value(QStringLiteral("memberUserIds")).toArray();
        QStringList memberUserIds;
        for (const QJsonValue &value : members) {
            const QString userId = value.toString().trimmed();
            if (!userId.isEmpty()) {
                memberUserIds.append(userId);
            }
        }

        if (conversation.isEmpty() || memberUserIds.isEmpty()) {
            return;
        }

        const QString selfUserId = effectiveOwnerUserId();
        if (action == QStringLiteral("added") && memberUserIds.contains(selfUserId)) {
            joinConversationRoom(conversation);
            refreshDemoUserLists();
            refreshContactsPresence();
            if (m_currentConversation.isEmpty()) {
                openConversation(conversation, currentConversationPresenceText(conversation));
            } else if (m_currentConversation == conversation) {
                openConversation(conversation, currentConversationPresenceText(conversation));
            }
            statusBar()->showMessage(tr("You were added to %1")
                                         .arg(conversationDisplayName(conversation)),
                                     3500);
            return;
        }

        if (action == QStringLiteral("removed") && memberUserIds.contains(selfUserId)) {
            leaveConversationRoom(conversation);
            refreshDemoUserLists();
            refreshContactsPresence();
            if (m_currentConversation == conversation) {
                m_currentConversation.clear();
                ui->messageInputPlaceholder->clear();
                ui->messageListWidget->clear();
                if (ui->conversationListWidget->count() > 0) {
                    QListWidgetItem *firstItem = ui->conversationListWidget->item(0);
                    if (firstItem) {
                        const QString conversationUserId =
                            firstItem->data(ConversationUserIdRole).toString().trimmed();
                        if (!conversationUserId.isEmpty()) {
                            openConversation(conversationUserId,
                                             currentConversationPresenceText(conversationUserId));
                        }
                    }
                }
            }
            statusBar()->showMessage(tr("You were removed from %1")
                                         .arg(conversationDisplayName(conversation)),
                                     3500);
            return;
        }

        if (action == QStringLiteral("dissolved")) {
            leaveConversationRoom(conversation);
            refreshDemoUserLists();
            refreshContactsPresence();
            if (m_currentConversation == conversation) {
                m_currentConversation.clear();
                ui->messageInputPlaceholder->clear();
                ui->messageListWidget->clear();
                if (ui->conversationListWidget->count() > 0) {
                    QListWidgetItem *firstItem = ui->conversationListWidget->item(0);
                    if (firstItem) {
                        const QString conversationUserId =
                            firstItem->data(ConversationUserIdRole).toString().trimmed();
                        if (!conversationUserId.isEmpty()) {
                            openConversation(conversationUserId,
                                             currentConversationPresenceText(conversationUserId));
                        }
                    }
                }
            }
            statusBar()->showMessage(tr("%1 was dissolved")
                                         .arg(conversationDisplayName(conversation)),
                                     3500);
            return;
        }

        refreshDemoUserLists();
        refreshContactsPresence();
        if (m_currentConversation == conversation) {
            openConversation(conversation, currentConversationPresenceText(conversation));
        }
        return;
    }

    if (type == QStringLiteral("chat.ack")) {
        const QString localId = payload.value(QStringLiteral("localId")).toString();
        const QString messageId = payload.value(QStringLiteral("messageId")).toString();
        const QString status =
            payload.value(QStringLiteral("status")).toString(QStringLiteral("success"));
        updateMessageAckInDatabase(localId, messageId, status);
        updateMessageStatus(localId, status);
        updateVisibleMessageStatus(localId, messageId, status);
        return;
    }

    if (type == QStringLiteral("chat.delivered")) {
        const QString localId = payload.value(QStringLiteral("localId")).toString();
        const QString messageId = payload.value(QStringLiteral("messageId")).toString();
        const QString deliveredAt = payload.value(QStringLiteral("deliveredAt")).toString();
        qDebug() << "Received chat.delivered"
                 << "localId=" << localId
                 << "messageId=" << messageId
                 << "deliveredAt=" << deliveredAt;
        if (!localId.isEmpty() || !messageId.isEmpty()) {
            updateMessageDeliveredByIds(localId,
                                        messageId,
                                        QStringLiteral("delivered"),
                                        deliveredAt);
            updateVisibleMessageStatus(localId,
                                       messageId,
                                       QStringLiteral("delivered"),
                                       deliveredAt);
            statusBar()->showMessage(
                tr("Delivered receipt received for %1")
                    .arg(localId.isEmpty() ? messageId : localId),
                2500);
        }
        return;
    }

    if (type == QStringLiteral("chat.recall")) {
        const QString localId = payload.value(QStringLiteral("localId")).toString();
        const QString messageId = payload.value(QStringLiteral("messageId")).toString();
        const QString conversation = payload.value(QStringLiteral("conversation")).toString();
        applyRecallToMessage(localId, messageId);
        refreshConversationPreviewFromDatabase(conversation, conversation == m_currentConversation);
        statusBar()->showMessage(tr("A message was recalled"), 2500);
        return;
    }

    if (type == QStringLiteral("room.history")) {
        const QString roomId = payload.value(QStringLiteral("roomId")).toString();
        const QString sessionKey = payload.value(QStringLiteral("sessionKey")).toString();
        if (!roomId.isEmpty() && !sessionKey.isEmpty()) {
            upsertConversationSessionKey(roomId, sessionKey);
        }
        const QJsonArray messages = payload.value(QStringLiteral("messages")).toArray();
        for (const QJsonValue &value : messages) {
            const QJsonObject historyMessage = value.toObject();
            if (!historyMessage.isEmpty()) {
                const QString historyType = historyMessage.value(QStringLiteral("type")).toString();
                if (historyType == QStringLiteral("chat.message")) {
                    handleIncomingChatMessage(historyMessage, true);
                } else if (historyType == QStringLiteral("chat.read")) {
                    const QString messageId =
                        historyMessage.value(QStringLiteral("messageId")).toString();
                    const QString readAt =
                        historyMessage.value(QStringLiteral("readAt")).toString();
                    if (!messageId.isEmpty()) {
                        updateMessageReadByMessageId(messageId,
                                                     QStringLiteral("read"),
                                                     readAt);
                    }
                } else if (historyType == QStringLiteral("chat.delivered")) {
                    const QString localId =
                        historyMessage.value(QStringLiteral("localId")).toString();
                    const QString messageId =
                        historyMessage.value(QStringLiteral("messageId")).toString();
                    const QString deliveredAt =
                        historyMessage.value(QStringLiteral("deliveredAt")).toString();
                    if (!localId.isEmpty() || !messageId.isEmpty()) {
                        updateMessageDeliveredByIds(localId,
                                                    messageId,
                                                    QStringLiteral("delivered"),
                                                    deliveredAt);
                    }
                } else if (historyType == QStringLiteral("chat.recall")) {
                    const QString localId =
                        historyMessage.value(QStringLiteral("localId")).toString();
                    const QString messageId =
                        historyMessage.value(QStringLiteral("messageId")).toString();
                    applyRecallToMessage(localId, messageId);
                }
            }
        }

        if (roomId == roomIdForConversation(m_currentConversation)) {
            loadConversationMessages(m_currentConversation);
            statusBar()->showMessage(
                tr("History synced for room: %1").arg(roomId.isEmpty() ? tr("unknown") : roomId),
                3000);
        }
        return;
    }

    if (type == QStringLiteral("chat.typing")) {
        const QString roomId = payload.value(QStringLiteral("roomId")).toString();
        const QString senderId = payload.value(QStringLiteral("senderId")).toString();
        const QString sender = payload.value(QStringLiteral("sender")).toString(senderId);
        QString conversation = payload.value(QStringLiteral("conversation")).toString();
        if (!roomId.isEmpty()) {
            conversation = conversationForRoom(roomId, senderId);
        }
        if (senderId == effectiveOwnerUserId()) {
            return;
        }
        showTypingIndicator(conversation, sender);
        return;
    }

    if (type == QStringLiteral("chat.read")) {
        const QString readerId = payload.value(QStringLiteral("readerId")).toString();
        const QString messageId = payload.value(QStringLiteral("messageId")).toString();
        const QString readAt = payload.value(QStringLiteral("readAt")).toString();
        if (readerId != effectiveOwnerUserId() && !messageId.isEmpty()) {
            updateMessageReadByMessageId(messageId, QStringLiteral("read"), readAt);
            updateVisibleMessageStatus(QString(),
                                       messageId,
                                       QStringLiteral("read"),
                                       QString(),
                                       readAt);
        }
        return;
    }

    if (type != QStringLiteral("chat.message")) {
        return;
    }

    handleIncomingChatMessage(payload, false);
}

void MainWindow::handleIncomingChatMessage(const QJsonObject &payload, bool isHistoryMessage)
{
    const QString senderId = payload.value(QStringLiteral("senderId")).toString();
    const QString roomId = payload.value(QStringLiteral("roomId")).toString();
    QString conversation = payload.value(QStringLiteral("conversation")).toString();
    if (!roomId.isEmpty()) {
        conversation = conversationForRoom(roomId, senderId);
    }
    const QString sender = payload.value(QStringLiteral("sender")).toString();
    const QString body = payload.value(QStringLiteral("body")).toString();
    const QString messageType =
        payload.value(QStringLiteral("messageType")).toString(QStringLiteral("text"));
    const QString encryptedFileName = payload.value(QStringLiteral("fileName")).toString();
    const QString fileName =
        FileService::decryptFileName(fileEncryptionKeyForConversation(conversation),
                                     encryptedFileName);
    const QString filePath = payload.value(QStringLiteral("filePath")).toString();
    const QString timeText = payload.value(QStringLiteral("timeText")).toString(
        QDateTime::currentDateTime().toString("HH:mm"));
    const QString localId = payload.value(QStringLiteral("localId")).toString();
    const QString messageId = payload.value(QStringLiteral("messageId")).toString();
    const bool alreadyExists = messageExists(localId, messageId);
    const bool isCurrentConversation = (conversation == m_currentConversation);

    if (!alreadyExists) {
        saveMessageToDatabase(conversation,
                              localId,
                              messageId,
                              senderId,
                              sender,
                              body,
                              messageType,
                              encryptedFileName,
                              filePath,
                              timeText,
                              QStringLiteral("success"),
                              false);
    }

    if (!isHistoryMessage && !messageId.isEmpty()) {
        qDebug() << "Sending chat.delivered"
                 << "localId=" << localId
                 << "messageId=" << messageId
                 << "conversation=" << conversation;
        QJsonObject deliveredPayload;
        deliveredPayload.insert(QStringLiteral("type"), QStringLiteral("chat.delivered"));
        deliveredPayload.insert(QStringLiteral("localId"), localId);
        deliveredPayload.insert(QStringLiteral("conversation"), conversation);
        deliveredPayload.insert(QStringLiteral("roomId"),
                                roomId.isEmpty() ? roomIdForConversation(conversation) : roomId);
        deliveredPayload.insert(QStringLiteral("messageId"), messageId);
        deliveredPayload.insert(QStringLiteral("recipientId"), effectiveOwnerUserId());
        deliveredPayload.insert(QStringLiteral("deliveredAt"),
                                QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
        m_webSocketClient->sendJson(deliveredPayload);
        statusBar()->showMessage(tr("Delivered receipt sent"), 1500);
    }

    const bool windowHiddenToTray = !isVisible() || isMinimized();
    const bool shouldNotifyInTray =
        !alreadyExists && !isHistoryMessage &&
        (conversation != m_currentConversation || windowHiddenToTray);

    if (!alreadyExists && !isHistoryMessage && conversation != m_currentConversation) {
        m_unreadCounts.insert(conversation, m_unreadCounts.value(conversation, 0) + 1);
        startTrayAttention();
    }

    if (shouldNotifyInTray) {
        const QString senderDisplayName =
            senderId.isEmpty() ? sender : conversationDisplayName(senderId);
        appendLogEntry(
            QStringLiteral("tray_notify conversation=%1 sender=%2")
                .arg(conversation, senderDisplayName));
        showTrayNotification(tr("New message from %1").arg(senderDisplayName),
                             displayMessageBody(conversation, messageType, body, fileName));
    }

    if (!alreadyExists) {
        refreshConversationPreviewFromDatabase(conversation,
                                              conversation == m_currentConversation);
    }

    if (!alreadyExists && !isHistoryMessage && conversation == m_currentConversation) {
        loadConversationMessages(m_currentConversation);
        sendReadReceiptsForConversation(m_currentConversation);
        const QString senderDisplayName =
            senderId.isEmpty() ? sender : conversationDisplayName(senderId);
        statusBar()->showMessage(tr("New message from %1").arg(senderDisplayName), 3000);
    }
}

void MainWindow::handleNetworkError(const QString &message)
{
    statusBar()->showMessage(tr("WebSocket: %1").arg(message), 5000);
}

void MainWindow::sendTypingEvent()
{
    if (!m_webSocketClient->isConnected() || m_currentConversation.isEmpty() || !m_typingEventArmed) {
        return;
    }

    m_typingEventArmed = false;
    m_typingThrottleTimer->start();

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.typing"));
    payload.insert(QStringLiteral("conversation"), m_currentConversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(m_currentConversation));
    payload.insert(QStringLiteral("senderId"), effectiveOwnerUserId());
    payload.insert(QStringLiteral("sender"),
                   m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName);
    m_webSocketClient->sendJson(payload);
}

void MainWindow::sendReadReceiptsForConversation(const QString &conversation)
{
    if (!m_database.isOpen() || !m_webSocketClient->isConnected() || conversation.isEmpty()) {
        return;
    }

    const QStringList messageIds =
        MessageRepository::incomingMessageIdsForConversation(m_database,
                                                             effectiveOwnerUserId(),
                                                             conversation);
    for (const QString &messageId : messageIds) {
        sendReadReceipt(conversation, messageId);
    }
}

void MainWindow::showTypingIndicator(const QString &conversation, const QString &sender)
{
    if (conversation != m_currentConversation) {
        return;
    }

    ui->chatSubtitleLabel->setText(tr("%1 is typing...").arg(sender));
    ui->messageBubbleBodyLabel->setText(tr("%1 is typing a message...").arg(sender));
    m_typingIndicatorLabel->setText(tr("%1 is typing...").arg(sender));
    m_typingIndicatorLabel->adjustSize();
    m_typingIndicatorLabel->move(18,
                                 std::max(18,
                                          ui->messageListWidget->viewport()->height() -
                                              m_typingIndicatorLabel->height() - 18));
    m_typingIndicatorLabel->show();
    m_typingIndicatorLabel->raise();
    statusBar()->showMessage(tr("%1 is typing...").arg(sender), 2000);
    m_typingIndicatorTimer->start();
}

void MainWindow::sendReadReceipt(const QString &conversation, const QString &messageId)
{
    if (!m_webSocketClient->isConnected() || conversation.isEmpty() || messageId.isEmpty()) {
        return;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.read"));
    payload.insert(QStringLiteral("conversation"), conversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(conversation));
    payload.insert(QStringLiteral("messageId"), messageId);
    payload.insert(QStringLiteral("readerId"), effectiveOwnerUserId());
    payload.insert(QStringLiteral("reader"),
                   m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName);
    payload.insert(QStringLiteral("readAt"),
                   QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    m_webSocketClient->sendJson(payload);
}

void MainWindow::sendHello()
{
    sendHello(m_currentUserId, m_currentDisplayName);
}

void MainWindow::sendHello(const QString &userId, const QString &displayName)
{
    if (!m_webSocketClient->isConnected() || userId.isEmpty()) {
        return;
    }

    const QString resolvedDisplayName =
        displayName.isEmpty() ? userId : displayName;

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("hello"));
    payload.insert(QStringLiteral("userId"), userId);
    payload.insert(QStringLiteral("displayName"), resolvedDisplayName);
    m_webSocketClient->sendJson(payload);
    statusBar()->showMessage(tr("Hello sent as %1").arg(resolvedDisplayName), 3000);
}

void MainWindow::joinConversationRoom(const QString &conversation)
{
    const QString roomId = roomIdForConversation(conversation);
    if (m_currentUserId.isEmpty() || conversation.isEmpty() || roomId.isEmpty() ||
        m_joinedRooms.contains(roomId) ||
        !m_webSocketClient->isConnected()) {
        return;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("room.join"));
    payload.insert(QStringLiteral("roomId"), roomId);
    payload.insert(QStringLiteral("conversation"), conversation);

    if (m_webSocketClient->sendJson(payload)) {
        m_joinedRooms.insert(roomId);
    }
}

void MainWindow::leaveConversationRoom(const QString &conversation)
{
    if (conversation.isEmpty() || !m_webSocketClient->isConnected()) {
        return;
    }

    const QString roomId = roomIdForConversation(conversation);
    if (roomId.isEmpty()) {
        return;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("room.leave"));
    payload.insert(QStringLiteral("roomId"), roomId);
    payload.insert(QStringLiteral("conversation"), conversation);
    m_webSocketClient->sendJson(payload);
    m_joinedRooms.remove(roomId);
}

void MainWindow::upsertConversationPreview(const QString &conversation,
                                           const QString &preview,
                                           bool makeCurrent)
{
    if (conversation.isEmpty()) {
        return;
    }

    const int unreadCount = m_unreadCounts.value(conversation, 0);
    const QString displayName = conversationDisplayName(conversation);
    const QString previewText = preview.isEmpty() ? tr("No messages yet") : preview;
    const QString badgeText = unreadCount > 0 ? QString::number(unreadCount) : QString();
    const QString searchableText =
        QStringLiteral("%1 %2").arg(displayName, previewText);

    QListWidgetItem *targetItem = nullptr;
    for (int index = 0; index < ui->conversationListWidget->count(); ++index) {
        QListWidgetItem *item = ui->conversationListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString existingUserId = item->data(ConversationUserIdRole).toString().trimmed();
        if (existingUserId == conversation) {
            targetItem = item;
            break;
        }
    }

    if (!targetItem) {
        targetItem = new QListWidgetItem();
        targetItem->setData(ConversationUserIdRole, conversation);
        targetItem->setData(ConversationIsGroupRole, isGroupConversation(conversation));
    }

    targetItem->setData(ConversationDisplayNameRole, displayName);
    targetItem->setData(ConversationPreviewRole, previewText);
    targetItem->setText(searchableText);

    const int existingRow = ui->conversationListWidget->row(targetItem);
    if (existingRow >= 0) {
        ui->conversationListWidget->takeItem(existingRow);
    }
    ui->conversationListWidget->insertItem(0, targetItem);
    applyTwoLineItemWidget(ui->conversationListWidget,
                           targetItem,
                           displayName,
                           previewText,
                           badgeText);

    if (makeCurrent) {
        ui->conversationListWidget->setCurrentItem(targetItem);
    }
}

void MainWindow::refreshContactsPresence()
{
    for (int index = 0; index < ui->contactsListWidget->count(); ++index) {
        QListWidgetItem *item = ui->contactsListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString userId = item->data(ContactUserIdRole).toString().trimmed();
        const QString displayName = conversationDisplayName(userId);
        const bool isGroup = item->data(ContactIsGroupRole).toBool();
        const QString statusText =
            isGroup ? tr("Group chat")
                    : (m_onlineUsers.contains(userId) ? tr("Online") : tr("Offline"));
        item->setData(ContactDisplayNameRole, displayName);
        item->setData(ContactStatusRole, statusText);
        applyTwoLineItemWidget(ui->contactsListWidget,
                               item,
                               displayName,
                               statusText);
    }
}

void MainWindow::refreshCurrentConversationPresence()
{
    if (m_currentConversation.isEmpty()) {
        return;
    }

    if (ui->chatSubtitleLabel->text().contains(QStringLiteral("typing"), Qt::CaseInsensitive)) {
        return;
    }

    m_currentChatSubtitleBase = currentConversationPresenceText(m_currentConversation);
    if (isGroupConversation(m_currentConversation)) {
        ui->chatSubtitleLabel->setText(groupPresenceText(m_currentConversation));
        return;
    }

    ui->chatSubtitleLabel->setText(m_currentChatSubtitleBase);
}

void MainWindow::refreshUnreadCountsFromDatabase()
{
    m_unreadCounts.clear();
    if (!m_database.isOpen()) {
        return;
    }

    const QString ownerUserId = effectiveOwnerUserId();
    const QHash<QString, int> unreadCounts =
        MessageRepository::unreadCountsByConversation(m_database, ownerUserId);
    for (auto it = unreadCounts.constBegin(); it != unreadCounts.constEnd(); ++it) {
        const QString conversation = it.key();
        if (conversation == effectiveOwnerUserId()) {
            continue;
        }
        m_unreadCounts.insert(conversation, it.value());
    }
}

void MainWindow::removeSelfConversationArtifacts()
{
    const QString selfUserId = effectiveOwnerUserId();
    if (selfUserId.isEmpty()) {
        return;
    }

    MessageRepository::deleteConversationMessages(m_database, selfUserId, selfUserId);

    m_unreadCounts.remove(selfUserId);

    for (int index = ui->conversationListWidget->count() - 1; index >= 0; --index) {
        QListWidgetItem *item = ui->conversationListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString conversationUserId = item->data(ConversationUserIdRole).toString().trimmed();
        if (conversationUserId == selfUserId) {
            delete ui->conversationListWidget->takeItem(index);
        }
    }

    for (int index = ui->contactsListWidget->count() - 1; index >= 0; --index) {
        QListWidgetItem *item = ui->contactsListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString contactUserId = item->data(ContactUserIdRole).toString().trimmed();
        if (contactUserId == selfUserId) {
            delete ui->contactsListWidget->takeItem(index);
        }
    }

    if (m_currentConversation == selfUserId) {
        m_currentConversation.clear();
    }
}

void MainWindow::cleanupPlaceholderConversationArtifacts()
{
    if (!m_database.isOpen()) {
        return;
    }

    MessageRepository::deletePlaceholderIncomingMessages(
        m_database, effectiveOwnerUserId(), tr("Conversation opened"));
}

void MainWindow::applySearchFilter()
{
    const QString keyword = ui->searchLineEdit->text().trimmed();
    const QString loweredKeyword = keyword.toLower();

    QListWidgetItem *firstVisibleConversation = nullptr;
    for (int index = 0; index < ui->conversationListWidget->count(); ++index) {
        QListWidgetItem *item = ui->conversationListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString conversation = item->data(ConversationUserIdRole).toString().trimmed();
        const QString displayName =
            item->data(ConversationDisplayNameRole).toString().trimmed();
        const QString previewText =
            item->data(ConversationPreviewRole).toString().trimmed();
        const bool matches = loweredKeyword.isEmpty() ||
                             displayName.toLower().contains(loweredKeyword) ||
                             previewText.toLower().contains(loweredKeyword) ||
                             conversationMatchesGlobalMessageSearch(conversation, keyword);
        item->setHidden(!matches);
        if (matches && !firstVisibleConversation) {
            firstVisibleConversation = item;
        }
    }

    for (int index = 0; index < ui->contactsListWidget->count(); ++index) {
        QListWidgetItem *item = ui->contactsListWidget->item(index);
        if (!item) {
            continue;
        }

        const QString displayName =
            item->data(ContactDisplayNameRole).toString().trimmed();
        const QString statusText =
            item->data(ContactStatusRole).toString().trimmed();
        const bool matches = loweredKeyword.isEmpty() ||
                             displayName.toLower().contains(loweredKeyword) ||
                             statusText.toLower().contains(loweredKeyword);
        item->setHidden(!matches);
    }

    if (ui->contentStack->currentIndex() == 0 && firstVisibleConversation &&
        (!ui->conversationListWidget->currentItem() ||
         ui->conversationListWidget->currentItem()->isHidden())) {
        const QSignalBlocker blocker(ui->conversationListWidget);
        ui->conversationListWidget->setCurrentItem(firstVisibleConversation);
    }

    if (!m_currentConversation.isEmpty() && (m_chatSearchLineEdit == nullptr ||
                                             m_chatSearchLineEdit->text().trimmed().isEmpty())) {
        loadConversationMessages(m_currentConversation);
    }
}

void MainWindow::markConversationMessagesReadLocally(const QString &conversation)
{
    MessageRepository::markConversationMessagesReadLocally(
        m_database, effectiveOwnerUserId(), conversation);
}

void MainWindow::showMessageContextMenu(const QPoint &position)
{
    QListWidgetItem *item = ui->messageListWidget->itemAt(position);
    if (!item) {
        return;
    }

    const QString localId = item->data(Qt::UserRole).toString();
    const QString status = item->data(Qt::UserRole + 1).toString().toLower();
    if (localId.isEmpty()) {
        return;
    }

    QMenu menu(this);
    QAction *resendAction = nullptr;
    QAction *recallAction = nullptr;
    if (status.contains(QStringLiteral("failed"))) {
        resendAction = menu.addAction(tr("Resend Message"));
    }
    if (!status.contains(QStringLiteral("recalled")) && canRecallMessage(localId)) {
        recallAction = menu.addAction(tr("Recall Message"));
    }
    QAction *deleteAction = menu.addAction(tr("Delete Local Message"));

    QAction *chosenAction =
        menu.exec(ui->messageListWidget->viewport()->mapToGlobal(position));
    if (!chosenAction) {
        return;
    }

    if (chosenAction == resendAction) {
        resendMessageByLocalId(localId);
    } else if (chosenAction == recallAction) {
        recallMessageByLocalId(localId);
    } else if (chosenAction == deleteAction) {
        deleteLocalMessageByLocalId(localId);
    }
}

void MainWindow::resendFailedMessages()
{
    if (!m_database.isOpen() || !m_webSocketClient->isConnected()) {
        return;
    }

    int resentCount = 0;
    const QList<MessageRepository::PendingMessage> pendingMessages =
        MessageRepository::failedOutgoingMessages(m_database, effectiveOwnerUserId());
    for (const MessageRepository::PendingMessage &message : pendingMessages) {
        const QString conversation = message.conversation;
        const QString localId = message.localId;
        const QString body = message.body;
        if (conversation.isEmpty() || localId.isEmpty() || body.isEmpty()) {
            continue;
        }

        QJsonObject payload;
        payload.insert(QStringLiteral("type"), QStringLiteral("chat.message"));
        payload.insert(QStringLiteral("localId"), localId);
        payload.insert(QStringLiteral("conversation"), conversation);
        payload.insert(QStringLiteral("roomId"), roomIdForConversation(conversation));
        payload.insert(QStringLiteral("senderId"), effectiveOwnerUserId());
        payload.insert(QStringLiteral("sender"),
                       m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName);
        payload.insert(QStringLiteral("body"), body);
        payload.insert(QStringLiteral("messageType"), message.messageType);
        payload.insert(QStringLiteral("fileName"), message.fileName);
        payload.insert(QStringLiteral("filePath"), message.filePath);
        payload.insert(QStringLiteral("timeText"), message.timeText);

        if (m_webSocketClient->sendJson(payload)) {
            updateMessageStatusInDatabase(localId, QStringLiteral("sending"));
            ++resentCount;
        }
    }

    if (resentCount > 0) {
        if (!m_currentConversation.isEmpty()) {
            loadConversationMessages(m_currentConversation);
        }
        statusBar()->showMessage(tr("Resent %1 failed message(s)").arg(resentCount), 4000);
    }
}

void MainWindow::resendMessageByLocalId(const QString &localId)
{
    if (!m_database.isOpen() || !m_webSocketClient->isConnected() || localId.isEmpty()) {
        return;
    }

    MessageRepository::PendingMessage message;
    if (!MessageRepository::outgoingMessageByLocalId(
            m_database, effectiveOwnerUserId(), localId, &message)) {
        return;
    }

    const QString conversation = message.conversation;

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.message"));
    payload.insert(QStringLiteral("localId"), localId);
    payload.insert(QStringLiteral("conversation"), conversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(conversation));
    payload.insert(QStringLiteral("senderId"), effectiveOwnerUserId());
    payload.insert(QStringLiteral("sender"),
                   m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName);
    payload.insert(QStringLiteral("body"), message.body);
    payload.insert(QStringLiteral("messageType"), message.messageType);
    payload.insert(QStringLiteral("fileName"), message.fileName);
    payload.insert(QStringLiteral("filePath"), message.filePath);
    payload.insert(QStringLiteral("timeText"), message.timeText);

    if (m_webSocketClient->sendJson(payload)) {
        updateMessageStatusInDatabase(localId, QStringLiteral("sending"));
        if (conversation == m_currentConversation) {
            loadConversationMessages(m_currentConversation);
        }
        statusBar()->showMessage(tr("Message resent"), 3000);
    }
}

void MainWindow::recallMessageByLocalId(const QString &localId)
{
    if (!m_database.isOpen() || !m_webSocketClient->isConnected() || localId.isEmpty()) {
        return;
    }

    QString conversation;
    QString messageId;
    QString matchedLocalId;
    if (!canRecallMessage(localId, &conversation, &messageId, &matchedLocalId)) {
        statusBar()->showMessage(
            tr("Only your own messages from the last 2 minutes can be recalled."),
            3500);
        return;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("type"), QStringLiteral("chat.recall"));
    payload.insert(QStringLiteral("conversation"), conversation);
    payload.insert(QStringLiteral("roomId"), roomIdForConversation(conversation));
    payload.insert(QStringLiteral("localId"), matchedLocalId);
    payload.insert(QStringLiteral("messageId"), messageId);
    payload.insert(QStringLiteral("senderId"), effectiveOwnerUserId());

    if (m_webSocketClient->sendJson(payload)) {
        applyRecallToMessage(matchedLocalId, messageId);
        refreshConversationPreviewFromDatabase(conversation, conversation == m_currentConversation);
        statusBar()->showMessage(tr("Message recalled"), 3000);
    }
}

void MainWindow::deleteLocalMessageByLocalId(const QString &localId)
{
    if (!m_database.isOpen() || localId.isEmpty()) {
        return;
    }

    const QString conversation =
        MessageRepository::conversationForLocalId(m_database, effectiveOwnerUserId(), localId);

    if (!MessageRepository::deleteMessageByLocalId(m_database, effectiveOwnerUserId(), localId)) {
        return;
    }

    QListWidgetItem *item = m_messageItemsByLocalId.take(localId);
    if (item) {
        delete ui->messageListWidget->takeItem(ui->messageListWidget->row(item));
    }
    refreshConversationPreviewFromDatabase(conversation, conversation == m_currentConversation);
    statusBar()->showMessage(tr("Local message deleted"), 3000);
}

void MainWindow::applyRecallToMessage(const QString &localId, const QString &messageId)
{
    if (!m_database.isOpen() || (localId.isEmpty() && messageId.isEmpty())) {
        return;
    }

    MessageRepository::markMessageRecalled(
        m_database, effectiveOwnerUserId(), localId, messageId, tr("[Message recalled]"));

    QListWidgetItem *item = nullptr;
    if (!localId.isEmpty()) {
        item = m_messageItemsByLocalId.value(localId, nullptr);
    }
    if (!item && !messageId.isEmpty()) {
        item = m_messageItemsByLocalId.value(messageId, nullptr);
    }
    if (!item && !messageId.isEmpty()) {
        const QString resolvedLocalId =
            MessageRepository::localIdForMessageId(m_database, effectiveOwnerUserId(), messageId);
        item = m_messageItemsByLocalId.value(resolvedLocalId, nullptr);
    }

    if (item) {
        if (!messageId.isEmpty()) {
            m_messageItemsByLocalId.insert(messageId, item);
        }
        item->setData(Qt::UserRole + 1, QStringLiteral("recalled"));
        if (auto *bubble = dynamic_cast<MessageBubbleWidget *>(
                ui->messageListWidget->itemWidget(item))) {
            bubble->setMessageText(tr("[Message recalled]"));
            bubble->setStatusText(statusDisplayText(QStringLiteral("recalled"),
                                                    QString(),
                                                    QString()));
        }
    }
}

void MainWindow::refreshConversationPreviewFromDatabase(const QString &conversation, bool makeCurrent)
{
    if (conversation.isEmpty()) {
        return;
    }

    QString preview = tr("No messages yet");
    if (m_database.isOpen()) {
        MessageRepository::MessageRecord message;
        if (MessageRepository::latestConversationMessage(
                m_database, effectiveOwnerUserId(), conversation, &message)) {
            const QString fileName =
                FileService::decryptFileName(fileEncryptionKeyForConversation(conversation),
                                             message.fileName);
            preview = message.isRecalled
                          ? tr("[Message recalled]")
                          : displayMessageBody(conversation,
                                               message.messageType,
                                               message.body,
                                               fileName);
            if (preview.isEmpty()) {
                preview = tr("No messages yet");
            }
        }
    }

    upsertConversationPreview(conversation, preview, makeCurrent);
}

bool MainWindow::canRecallMessage(const QString &messageKey,
                                  QString *conversation,
                                  QString *messageId,
                                  QString *localId) const
{
    if (!m_database.isOpen() || messageKey.isEmpty()) {
        return false;
    }

    MessageRepository::RecallCandidate candidate;
    if (!MessageRepository::recallCandidateByKey(
            m_database, effectiveOwnerUserId(), messageKey, &candidate)) {
        return false;
    }

    if (!candidate.isOutgoing || candidate.isRecalled) {
        return false;
    }

    const QDateTime createdAt =
        QDateTime::fromString(candidate.createdAt, Qt::ISODateWithMs);
    if (!createdAt.isValid() ||
        createdAt.msecsTo(QDateTime::currentDateTimeUtc()) > kRecallWindowMs) {
        return false;
    }

    if (conversation) {
        *conversation = candidate.conversation;
    }
    if (messageId) {
        *messageId = candidate.messageId;
    }
    if (localId) {
        *localId = candidate.localId;
    }
    return true;
}

bool MainWindow::messageExists(const QString &localId, const QString &messageId) const
{
    return MessageRepository::messageExists(
        m_database, effectiveOwnerUserId(), localId, messageId);
}

void MainWindow::updateMessageStatusByMessageId(const QString &messageId, const QString &status)
{
    if (!m_database.isOpen() || messageId.isEmpty()) {
        return;
    }

    MessageRepository::updateOutgoingStatusByMessageId(
        m_database, effectiveOwnerUserId(), messageId, status);
}

QString MainWindow::effectiveOwnerUserId() const
{
    return m_currentUserId.isEmpty() ? QStringLiteral("pulseim") : m_currentUserId;
}

QString MainWindow::roomIdForConversation(const QString &conversation) const
{
    return ChatService::roomIdForConversation(
        conversation, effectiveOwnerUserId(), isGroupConversation(conversation));
}

QString MainWindow::conversationForRoom(const QString &roomId, const QString &senderId) const
{
    return ChatService::conversationForRoom(
        roomId, senderId, effectiveOwnerUserId(), isGroupConversation(roomId));
}

QString MainWindow::conversationPreviewText(const QString &conversation, const QString &preview) const
{
    return QStringLiteral("%1: %2").arg(conversationDisplayName(conversation), preview);
}

QString MainWindow::currentConversationPresenceText(const QString &conversation) const
{
    return ChatService::currentConversationPresenceText(conversation,
                                                        conversationDisplayName(conversation),
                                                        isGroupConversation(conversation),
                                                        m_onlineUsers);
}

QString MainWindow::groupPresenceText(const QString &conversation) const
{
    const QStringList memberIds = groupMemberUserIds(conversation);
    QStringList memberNames;
    QStringList onlineNames;

    for (const QString &memberId : memberIds) {
        const QString displayName = conversationDisplayName(memberId);
        memberNames.append(displayName);
        if (m_onlineUsers.contains(memberId)) {
            onlineNames.append(displayName);
        }
    }

    const QString onlineSummary =
        onlineNames.isEmpty() ? tr("No one online") : onlineNames.join(QStringLiteral(", "));
    const QString memberSummary =
        memberNames.isEmpty() ? tr("No members") : memberNames.join(QStringLiteral(", "));

    return tr("Online (%1): %2  |  Members (%3): %4")
        .arg(onlineNames.size())
        .arg(onlineSummary)
        .arg(memberNames.size())
        .arg(memberSummary);
}

QString MainWindow::statusDisplayText(const QString &status,
                                      const QString &deliveredAt,
                                      const QString &readAt) const
{
    return ChatService::statusDisplayText(status, deliveredAt, readAt);
}

QString MainWindow::fileEncryptionKeyForConversation(const QString &conversation) const
{
    const QString roomId = roomIdForConversation(conversation);
    const QString sessionKey = conversationSessionKey(roomId);
    return sessionKey.isEmpty() ? roomId : sessionKey;
}

void MainWindow::openStoredFileForConversation(const QString &conversation,
                                               const QString &filePath,
                                               const QString &fileName) const
{
    QString openedPath;
    if (!FileService::decryptFile(fileEncryptionKeyForConversation(conversation),
                                  filePath,
                                  &openedPath)) {
        QMessageBox::warning(const_cast<MainWindow *>(this),
                             tr("Open File"),
                             tr("Failed to decrypt file: %1").arg(fileName));
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(openedPath));
}

QString MainWindow::previewTextForMessage(const QString &messageType,
                                          const QString &message,
                                          const QString &fileName) const
{
    return ChatService::previewTextForMessage(messageType, message, fileName);
}

QString MainWindow::encryptMessageBodyForConversation(const QString &conversation,
                                                      const QString &plainText) const
{
    const QString roomId = roomIdForConversation(conversation);
    const QString sessionKey = conversationSessionKey(roomId);
    return ChatService::encryptMessageBodyForConversation(
        conversation, plainText, roomId, sessionKey);
}

QString MainWindow::decryptMessageBodyForConversation(const QString &conversation,
                                                      const QString &messageBody) const
{
    const QString roomId = roomIdForConversation(conversation);
    const QString sessionKey = conversationSessionKey(roomId);
    return ChatService::decryptMessageBodyForConversation(
        conversation, messageBody, roomId, sessionKey);
}

QString MainWindow::displayMessageBody(const QString &conversation,
                                       const QString &messageType,
                                       const QString &body,
                                       const QString &fileName) const
{
    const QString roomId = roomIdForConversation(conversation);
    return ChatService::displayMessageBody(
        conversation, messageType, body, fileName, roomId, conversationSessionKey(roomId));
}

QString MainWindow::highlightSearchMatches(const QString &text, const QString &keyword) const
{
    if (keyword.trimmed().isEmpty()) {
        return escapeHtmlPreservingBreaks(text);
    }

    const QString escapedText = escapeHtmlPreservingBreaks(text);
    const QString escapedKeyword = QRegularExpression::escape(keyword.trimmed().toHtmlEscaped());
    QRegularExpression expression(escapedKeyword,
                                  QRegularExpression::CaseInsensitiveOption);
    QString highlighted;
    qsizetype lastIndex = 0;
    QRegularExpressionMatchIterator matches = expression.globalMatch(escapedText);
    while (matches.hasNext()) {
        const QRegularExpressionMatch match = matches.next();
        highlighted += escapedText.mid(lastIndex, match.capturedStart() - lastIndex);
        highlighted += QStringLiteral(
            "<span style=\"background-color:#fef08a; color:#0f172a; font-weight:600;\">");
        highlighted += match.captured(0);
        highlighted += QStringLiteral("</span>");
        lastIndex = match.capturedEnd();
    }
    highlighted += escapedText.mid(lastIndex);
    return highlighted;
}

bool MainWindow::conversationMatchesGlobalMessageSearch(const QString &conversation,
                                                        const QString &keyword) const
{
    if (!m_database.isOpen() || conversation.isEmpty() || keyword.trimmed().isEmpty()) {
        return false;
    }

    const QString loweredKeyword = keyword.trimmed().toLower();
    const QList<MessageRepository::MessageRecord> messages =
        MessageRepository::conversationMessages(m_database, effectiveOwnerUserId(), conversation);
    for (const MessageRepository::MessageRecord &message : messages) {
        const QString fileName =
            FileService::decryptFileName(fileEncryptionKeyForConversation(conversation),
                                         message.fileName);
        const QString displaySender =
            message.senderUserId.isEmpty() ? message.sender
                                           : conversationDisplayName(message.senderUserId);
        const QString displayBody =
            message.isRecalled ? tr("[Message recalled]")
                               : displayMessageBody(conversation,
                                                    message.messageType,
                                                    message.body,
                                                    fileName);
        const QString searchableText =
            QStringLiteral("%1 %2 %3").arg(displaySender, displayBody, fileName).toLower();
        if (searchableText.contains(loweredKeyword)) {
            return true;
        }
    }

    return false;
}

void MainWindow::restoreFromTray()
{
    showNormal();
    raise();
    activateWindow();
}

void MainWindow::showTrayNotification(const QString &title, const QString &message)
{
    Q_UNUSED(title);
    Q_UNUSED(message);
}

void MainWindow::startTrayAttention()
{
}

QString MainWindow::logFilePath() const
{
    return QDir(QDir::currentPath()).filePath(QStringLiteral("data/pulseim.log"));
}

void MainWindow::openSettingsDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Settings"));
    dialog.setModal(true);
    dialog.resize(620, 360);
    dialog.setStyleSheet(
        "QDialog { background-color: #f6f8fb; }"
        "QLabel { color: #0f172a; }"
        "QLineEdit { border: 1px solid #d0dae6; border-radius: 8px; padding: 8px 10px; "
        "background: #ffffff; color: #0f172a; }"
        "QPushButton { border: 1px solid #d0dae6; border-radius: 9px; padding: 9px 14px; "
        "background: #ffffff; color: #0f172a; font-weight: 600; }"
        "QPushButton:hover { background: #eef2f7; }"
        "QPushButton:disabled { color: #94a3b8; background: #f1f5f9; }");

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(14);

    auto *titleLabel = new QLabel(tr("Settings"), &dialog);
    titleLabel->setStyleSheet("font-size: 22px; font-weight: 800; color: #0f172a;");
    layout->addWidget(titleLabel);

    auto *accountLabel = new QLabel(
        tr("Signed in as %1 (%2)")
            .arg(m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName,
                 effectiveOwnerUserId()),
        &dialog);
    accountLabel->setStyleSheet("color: #64748b;");
    layout->addWidget(accountLabel);

    auto *connectionFrame = new QFrame(&dialog);
    connectionFrame->setStyleSheet(
        "QFrame { background: #ffffff; border: 1px solid #dbe4ee; border-radius: 12px; }");
    auto *connectionLayout = new QVBoxLayout(connectionFrame);
    connectionLayout->setContentsMargins(16, 14, 16, 14);
    connectionLayout->setSpacing(10);
    auto *connectionTitle = new QLabel(tr("Connection"), connectionFrame);
    connectionTitle->setStyleSheet("font-weight: 800; border: none; background: transparent;");
    connectionLayout->addWidget(connectionTitle);
    auto *formLayout = new QFormLayout();
    auto *serverUrlEdit = new QLineEdit(configuredServerUrl().toString(), &dialog);
    serverUrlEdit->setReadOnly(true);
    auto *logPathLabel = new QLabel(logFilePath(), &dialog);
    logPathLabel->setWordWrap(true);
    logPathLabel->setStyleSheet("color: #475569; border: none; background: transparent;");

    formLayout->addRow(tr("Server URL"), serverUrlEdit);
    formLayout->addRow(tr("Log File"), logPathLabel);
    connectionLayout->addLayout(formLayout);
    layout->addWidget(connectionFrame);

    auto *groupFrame = new QFrame(&dialog);
    groupFrame->setStyleSheet(
        "QFrame { background: #ffffff; border: 1px solid #dbe4ee; border-radius: 12px; }");
    auto *groupLayout = new QVBoxLayout(groupFrame);
    groupLayout->setContentsMargins(16, 14, 16, 14);
    groupLayout->setSpacing(10);
    auto *groupTitle = new QLabel(tr("Group Actions"), groupFrame);
    groupTitle->setStyleSheet("font-weight: 800; border: none; background: transparent;");
    groupLayout->addWidget(groupTitle);

    auto *actionsLayout = new QGridLayout();
    actionsLayout->setHorizontalSpacing(10);
    actionsLayout->setVerticalSpacing(10);
    auto *createGroupButton = new QPushButton(tr("Create Group"), &dialog);
    auto *addMembersButton = new QPushButton(tr("Add Members"), &dialog);
    auto *removeMembersButton = new QPushButton(tr("Remove Members"), &dialog);
    auto *leaveGroupButton = new QPushButton(tr("Leave Group"), &dialog);
    auto *dissolveGroupButton = new QPushButton(tr("Dissolve Group"), &dialog);
    auto *logoutButton = new QPushButton(tr("Logout"), &dialog);
    auto *closeButton = new QPushButton(tr("Close"), &dialog);
    actionsLayout->addWidget(createGroupButton, 0, 0);
    actionsLayout->addWidget(addMembersButton, 0, 1);
    actionsLayout->addWidget(removeMembersButton, 0, 2);
    actionsLayout->addWidget(leaveGroupButton, 1, 0);
    actionsLayout->addWidget(dissolveGroupButton, 1, 1);
    groupLayout->addLayout(actionsLayout);
    layout->addWidget(groupFrame);

    auto *footerLayout = new QHBoxLayout();
    footerLayout->addStretch();
    logoutButton->setStyleSheet(
        "QPushButton { background: #fee2e2; color: #991b1b; border: 1px solid #fecaca; "
        "border-radius: 9px; padding: 9px 16px; font-weight: 700; }"
        "QPushButton:hover { background: #fecaca; }");
    closeButton->setStyleSheet(
        "QPushButton { background: #2563eb; color: #ffffff; border: none; "
        "border-radius: 9px; padding: 9px 18px; font-weight: 700; }"
        "QPushButton:hover { background: #1d4ed8; }");
    footerLayout->addWidget(logoutButton);
    footerLayout->addWidget(closeButton);
    layout->addLayout(footerLayout);

    const bool onGroupConversation = isGroupConversation(m_currentConversation);
    bool isGroupOwner = false;
    if (onGroupConversation) {
        isGroupOwner = GroupRepository::groupOwnerUserId(m_database, m_currentConversation) ==
                       effectiveOwnerUserId();
    }
    addMembersButton->setEnabled(onGroupConversation && isGroupOwner);
    removeMembersButton->setEnabled(onGroupConversation && isGroupOwner);
    leaveGroupButton->setEnabled(onGroupConversation);
    dissolveGroupButton->setEnabled(onGroupConversation && isGroupOwner);

    connect(createGroupButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        dialog.accept();
        showCreateGroupDialog();
    });
    connect(addMembersButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        const QString conversation = m_currentConversation;
        dialog.accept();
        showAddGroupMembersDialog(conversation);
    });
    connect(removeMembersButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        const QString conversation = m_currentConversation;
        dialog.accept();
        showRemoveGroupMembersDialog(conversation);
    });
    connect(leaveGroupButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        QString errorMessage;
        const QString conversation = m_currentConversation;
        if (!leaveGroupConversation(conversation, &errorMessage)) {
            statusBar()->showMessage(errorMessage, 3500);
            return;
        }

        const QString actorName =
            m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName;
        sendGroupSystemMessage(conversation,
                               tr("%1 left the group.").arg(actorName));
        notifyGroupMembershipChange(conversation,
                                    QStringLiteral("removed"),
                                    QStringList{effectiveOwnerUserId()},
                                    groupMemberUserIds(conversation));
        leaveConversationRoom(conversation);
        dialog.accept();
        appendLogEntry(QStringLiteral("group_left id=%1").arg(conversation));
        statusBar()->showMessage(tr("You left the group"), 3000);
        m_currentConversation.clear();
        ui->messageInputPlaceholder->clear();
        ui->messageListWidget->clear();
        refreshDemoUserLists();
        if (ui->conversationListWidget->count() > 0) {
            QListWidgetItem *firstItem = ui->conversationListWidget->item(0);
            if (firstItem) {
                const QString conversationUserId =
                    firstItem->data(ConversationUserIdRole).toString().trimmed();
                if (!conversationUserId.isEmpty()) {
                    openConversation(conversationUserId,
                                     currentConversationPresenceText(conversationUserId));
                }
            }
        }
    });
    connect(dissolveGroupButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        QString errorMessage;
        const QString conversation = m_currentConversation;
        const QStringList membersBeforeDissolve = groupMemberUserIds(conversation);
        if (!dissolveGroupConversation(conversation, &errorMessage)) {
            statusBar()->showMessage(errorMessage, 3500);
            return;
        }

        const QString actorName =
            m_currentDisplayName.isEmpty() ? effectiveOwnerUserId() : m_currentDisplayName;
        sendGroupSystemMessage(conversation,
                               tr("%1 dissolved the group.").arg(actorName));
        notifyGroupMembershipChange(conversation,
                                    QStringLiteral("dissolved"),
                                    membersBeforeDissolve,
                                    QStringList());
        leaveConversationRoom(conversation);
        dialog.accept();
        appendLogEntry(QStringLiteral("group_dissolved id=%1").arg(conversation));
        statusBar()->showMessage(tr("Group dissolved"), 3000);
        m_currentConversation.clear();
        ui->messageInputPlaceholder->clear();
        ui->messageListWidget->clear();
        refreshDemoUserLists();
        if (ui->conversationListWidget->count() > 0) {
            QListWidgetItem *firstItem = ui->conversationListWidget->item(0);
            if (firstItem) {
                const QString conversationUserId =
                    firstItem->data(ConversationUserIdRole).toString().trimmed();
                if (!conversationUserId.isEmpty()) {
                    openConversation(conversationUserId,
                                     currentConversationPresenceText(conversationUserId));
                }
            }
        }
    });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(logoutButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        dialog.accept();
        performLogout();
    });

    dialog.exec();
}

void MainWindow::performLogout()
{
    if (!m_currentConversation.isEmpty()) {
        saveConversationDraft(m_currentConversation, ui->messageInputPlaceholder->text());
    }

    m_suspendReconnectOnLogout = true;
    m_waitingForLoginAck = false;
    m_pendingLoginUserId.clear();
    m_pendingLoginDisplayName.clear();
    if (m_reconnectTimer->isActive()) {
        m_reconnectTimer->stop();
    }
    if (m_webSocketClient->isConnected()) {
        m_webSocketClient->disconnectFromServer();
    }

    m_currentConversation.clear();
    m_currentUserId.clear();
    m_currentDisplayName.clear();
    m_joinedRooms.clear();
    m_unreadCounts.clear();
    m_onlineUsers.clear();
    ui->messageInputPlaceholder->clear();
    ui->messageListWidget->clear();
    ui->conversationListWidget->clear();
    ui->contactsListWidget->clear();
    populateMockData();
    refreshDemoUserLists();
    ui->rootStackedWidget->setCurrentWidget(ui->loginPage);
    statusBar()->showMessage(tr("Logged out"), 3000);
    appendLogEntry(QStringLiteral("logout"));
}

void MainWindow::appendLogEntry(const QString &message) const
{
    QDir dataDir(QDir::currentPath() + "/data");
    if (!dataDir.exists()) {
        dataDir.mkpath(QStringLiteral("."));
    }

    QFile logFile(logFilePath());
    if (!logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        return;
    }

    QString sanitizedMessage = message;
    sanitizedMessage.replace(QRegularExpression(QStringLiteral("sessionKey=[^\\s]+")),
                             QStringLiteral("sessionKey=<redacted>"));
    sanitizedMessage.replace(QRegularExpression(QStringLiteral("file=[^\\s]+")),
                             QStringLiteral("file=<redacted>"));
    sanitizedMessage.replace(QRegularExpression(QStringLiteral("body=[^\\s]+")),
                             QStringLiteral("body=<redacted>"));

    const QString line = QStringLiteral("[%1] %2\n")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs),
                                  sanitizedMessage);
    logFile.write(line.toUtf8());
    logFile.close();
}

