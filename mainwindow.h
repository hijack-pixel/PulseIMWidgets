#pragma once

#include <QMainWindow>
#include <QSet>
#include <QHash>
#include <QSqlDatabase>
#include <QString>

class QListWidgetItem;
class QJsonArray;
class QJsonObject;
class QJsonValue;
class QPoint;
class QTimer;
class QLabel;
class QCloseEvent;
class QSystemTrayIcon;
class QMenu;
class QDialog;
class QIcon;
class QLineEdit;
class QUrl;
class WebSocketClient;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void initializeWindow();
    void initializeLoginPage();
    void initializeNavigation();
    void initializeNetwork();
    void populateMockData();
    void refreshDemoUserLists();
    void joinAllDemoConversationRooms();
    void resendFailedMessages();
    void sendReadReceiptsForConversation(const QString &conversation);
    void showMessageContextMenu(const QPoint &position);
    void initializeContactsPage();
    void initializeChatPage();
    void initializeTrayIcon();
    void loadAppSettings();
    void applyLaunchWindowOffset();
    void ensureLocalServerRunning();
    bool isLocalServerReachable() const;
    bool startBundledLocalServer();
    void connectToConfiguredServer();
    QUrl configuredServerUrl() const;
    void ensureDefaultUsers();
    void ensureDefaultGroups();

    void initializeDatabase();
    bool createTables(QString *errorMessage = nullptr);
    void seedConversationIfNeeded(const QString &conversation);
    void saveConversationDraft(const QString &conversation, const QString &draftText);
    QString loadConversationDraft(const QString &conversation) const;
    void clearConversationDraft(const QString &conversation);
    void upsertConversationSessionKey(const QString &roomId, const QString &sessionKey);
    QString conversationSessionKey(const QString &roomId) const;

    void attemptLogin();
    void showMainWorkspace(const QString &username);
    void openConversation(const QString &displayName, const QString &subtitle);
    void addMessageBubble(const QString &localId,
                          const QString &sender,
                          const QString &message,
                          const QString &messageType,
                          const QString &fileName,
                          const QString &filePath,
                               const QString &timeText,
                               const QString &status,
                               bool isOutgoing);
    void updateMessageStatus(const QString &localId, const QString &status);
    void updateVisibleMessageStatus(const QString &localId,
                                    const QString &messageId,
                                    const QString &status,
                                    const QString &deliveredAt = QString(),
                                    const QString &readAt = QString());
    void loadConversationMessages(const QString &displayName);
    void sendCurrentMessage();
    void sendFileMessage();
    void saveMessageToDatabase(const QString &conversation,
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
                               bool isOutgoing);
    void updateMessageStatusInDatabase(const QString &localId, const QString &status);
    void updateMessageAckInDatabase(const QString &localId,
                                    const QString &messageId,
                                    const QString &status);
    void updateMessageReadByMessageId(const QString &messageId,
                                      const QString &status,
                                      const QString &readAt);
    void updateMessageDeliveredByMessageId(const QString &messageId,
                                           const QString &status,
                                           const QString &deliveredAt);
    void updateMessageDeliveredByIds(const QString &localId,
                                     const QString &messageId,
                                     const QString &status,
                                     const QString &deliveredAt);
    void handleIncomingJson(const QJsonObject &payload);
    void handleNetworkError(const QString &message);
    void handleIncomingChatMessage(const QJsonObject &payload, bool isHistoryMessage);
    void sendTypingEvent();
    void showTypingIndicator(const QString &conversation, const QString &sender);
    void sendReadReceipt(const QString &conversation, const QString &messageId);
    void sendHello();
    void sendHello(const QString &userId, const QString &displayName);
    void joinConversationRoom(const QString &conversation);
    void leaveConversationRoom(const QString &conversation);
    void upsertConversationPreview(const QString &conversation,
                                   const QString &preview,
                                   bool makeCurrent);
    void refreshContactsPresence();
    void refreshCurrentConversationPresence();
    void refreshUnreadCountsFromDatabase();
    void applySearchFilter();
    void removeSelfConversationArtifacts();
    void cleanupPlaceholderConversationArtifacts();
    void resendMessageByLocalId(const QString &localId);
    void recallMessageByLocalId(const QString &localId);
    void deleteLocalMessageByLocalId(const QString &localId);
    void markConversationMessagesReadLocally(const QString &conversation);
    void applyRecallToMessage(const QString &localId, const QString &messageId);
    void refreshConversationPreviewFromDatabase(const QString &conversation, bool makeCurrent);
    bool canRecallMessage(const QString &messageKey,
                          QString *conversation = nullptr,
                          QString *messageId = nullptr,
                          QString *localId = nullptr) const;
    bool messageExists(const QString &localId, const QString &messageId) const;
    void updateMessageStatusByMessageId(const QString &messageId, const QString &status);
    QString effectiveOwnerUserId() const;
    QStringList availableGroupConversations() const;
    QStringList groupMemberUserIds(const QString &conversation) const;
    bool isGroupConversation(const QString &conversation) const;
    QString conversationDisplayName(const QString &conversation) const;
    bool createGroupConversation(const QString &groupName,
                                 const QStringList &memberUserIds,
                                 QString *conversationId = nullptr,
                                 QString *errorMessage = nullptr);
    void showCreateGroupDialog();
    bool addMembersToGroupConversation(const QString &conversation,
                                       const QStringList &memberUserIds,
                                       QStringList *addedUserIds = nullptr,
                                       QString *errorMessage = nullptr);
    bool removeMembersFromGroupConversation(const QString &conversation,
                                            const QStringList &memberUserIds,
                                            QStringList *removedUserIds = nullptr,
                                            QString *errorMessage = nullptr);
    void showAddGroupMembersDialog(const QString &conversation);
    void showRemoveGroupMembersDialog(const QString &conversation);
    void sendGroupSystemMessage(const QString &conversation, const QString &body);
    void notifyGroupMembershipChange(const QString &conversation,
                                     const QString &action,
                                     const QStringList &memberUserIds,
                                     const QStringList &currentMemberUserIds = QStringList());
    bool leaveGroupConversation(const QString &conversation, QString *errorMessage = nullptr);
    bool dissolveGroupConversation(const QString &conversation, QString *errorMessage = nullptr);
    QString roomIdForConversation(const QString &conversation) const;
    QString conversationForRoom(const QString &roomId, const QString &senderId) const;
    QString conversationPreviewText(const QString &conversation, const QString &preview) const;
    QString currentConversationPresenceText(const QString &conversation) const;
    QString groupPresenceText(const QString &conversation) const;
    QString statusDisplayText(const QString &status,
                              const QString &deliveredAt,
                              const QString &readAt) const;
    QString previewTextForMessage(const QString &messageType,
                                  const QString &message,
                                  const QString &fileName) const;
    QString fileEncryptionKeyForConversation(const QString &conversation) const;
    void openStoredFileForConversation(const QString &conversation,
                                       const QString &filePath,
                                       const QString &fileName) const;
    QString encryptMessageBodyForConversation(const QString &conversation,
                                              const QString &plainText) const;
    QString decryptMessageBodyForConversation(const QString &conversation,
                                              const QString &messageBody) const;
    QString displayMessageBody(const QString &conversation,
                               const QString &messageType,
                               const QString &body,
                               const QString &fileName) const;
    QString highlightSearchMatches(const QString &text, const QString &keyword) const;
    bool conversationMatchesGlobalMessageSearch(const QString &conversation,
                                                const QString &keyword) const;
    QString logFilePath() const;
    void restoreFromTray();
    void showTrayNotification(const QString &title, const QString &message);
    void startTrayAttention();
    void openSettingsDialog();
    void performLogout();
    void appendLogEntry(const QString &message) const;
    QStringList availableUserIds() const;
    bool authenticateUser(const QString &username, const QString &password);
    bool userExists(const QString &username) const;
    bool registerUser(const QString &username,
                      const QString &displayName,
                      const QString &password,
                      QString *errorMessage = nullptr);
    void showRegisterDialog();
    QString displayNameForUserId(const QString &userId) const;

    Ui::MainWindow *ui;
    QSqlDatabase m_database;
    WebSocketClient *m_webSocketClient;
    QTimer *m_reconnectTimer;
    QTimer *m_typingThrottleTimer;
    QTimer *m_typingIndicatorTimer;
    QTimer *m_trayFlashTimer;
    QLabel *m_typingIndicatorLabel;
    QString m_currentConversation;
    QString m_currentUserId;
    QString m_currentDisplayName;
    QString m_clientId;
    QString m_currentChatSubtitleBase;
    QString m_currentPreviewBubbleBase;
    QSet<QString> m_joinedRooms;
    QSet<QString> m_onlineUsers;
    QHash<QString, QListWidgetItem *> m_messageItemsByLocalId;
    QHash<QString, int> m_unreadCounts;
    QSystemTrayIcon *m_trayIcon = nullptr;
    QMenu *m_trayMenu = nullptr;
    QIcon *m_normalTrayIcon = nullptr;
    QIcon *m_attentionTrayIcon = nullptr;
    int m_trayFlashRemainingToggles = 0;
    bool m_quitFromTray = false;
    bool m_hasShownTrayCloseHint = false;
    bool m_closeToTrayEnabled = false;
    bool m_typingEventArmed = true;
    bool m_suspendReconnectOnLogout = false;
    bool m_waitingForLoginAck = false;
    QLineEdit *m_chatSearchLineEdit = nullptr;
    QString m_pendingLoginUserId;
    QString m_pendingLoginDisplayName;
    bool m_attemptedBundledServerLaunch = false;
};
