#pragma once

#include <QSqlDatabase>
#include <QHash>
#include <QList>
#include <QString>

class MessageRepository
{
public:
    struct PendingMessage {
        QString conversation;
        QString localId;
        QString body;
        QString timeText;
        QString messageType;
        QString fileName;
        QString filePath;
    };

    struct MessageRecord {
        QString localId;
        QString messageId;
        QString senderUserId;
        QString sender;
        QString body;
        QString messageType;
        QString fileName;
        QString filePath;
        QString timeText;
        QString status;
        QString deliveredAt;
        QString readAt;
        bool isOutgoing = false;
        bool isRecalled = false;
    };

    struct RecallCandidate {
        QString conversation;
        QString messageId;
        QString localId;
        bool isOutgoing = false;
        bool isRecalled = false;
        QString createdAt;
    };

    static void saveConversationDraft(QSqlDatabase database,
                                      const QString &ownerUserId,
                                      const QString &conversation,
                                      const QString &draftText);
    static QString loadConversationDraft(QSqlDatabase database,
                                         const QString &ownerUserId,
                                         const QString &conversation);
    static void clearConversationDraft(QSqlDatabase database,
                                       const QString &ownerUserId,
                                       const QString &conversation);

    static void upsertConversationSessionKey(QSqlDatabase database,
                                             const QString &ownerUserId,
                                             const QString &roomId,
                                             const QString &sessionKey);
    static QString conversationSessionKey(QSqlDatabase database,
                                          const QString &ownerUserId,
                                          const QString &roomId);

    static bool messageExists(QSqlDatabase database,
                              const QString &ownerUserId,
                              const QString &localId,
                              const QString &messageId);
    static QList<MessageRecord> conversationMessages(QSqlDatabase database,
                                                     const QString &ownerUserId,
                                                     const QString &conversation,
                                                     int limit = 0);
    static QStringList incomingMessageIdsForConversation(QSqlDatabase database,
                                                         const QString &ownerUserId,
                                                         const QString &conversation);
    static bool latestConversationMessage(QSqlDatabase database,
                                          const QString &ownerUserId,
                                          const QString &conversation,
                                          MessageRecord *message);
    static QHash<QString, int> unreadCountsByConversation(QSqlDatabase database,
                                                          const QString &ownerUserId);
    static void saveMessage(QSqlDatabase database,
                            const QString &ownerUserId,
                            const QString &conversation,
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
    static void updateMessageStatus(QSqlDatabase database,
                                    const QString &ownerUserId,
                                    const QString &localId,
                                    const QString &status);
    static void updateMessageAck(QSqlDatabase database,
                                 const QString &ownerUserId,
                                 const QString &localId,
                                 const QString &messageId,
                                 const QString &status);
    static void updateMessageReadByMessageId(QSqlDatabase database,
                                             const QString &ownerUserId,
                                             const QString &messageId,
                                             const QString &status,
                                             const QString &readAt);
    static void updateMessageDeliveredByMessageId(QSqlDatabase database,
                                                  const QString &ownerUserId,
                                                  const QString &messageId,
                                                  const QString &status,
                                                  const QString &deliveredAt);
    static void updateMessageDeliveredByIds(QSqlDatabase database,
                                            const QString &ownerUserId,
                                            const QString &localId,
                                            const QString &messageId,
                                            const QString &status,
                                            const QString &deliveredAt);
    static QString localIdForMessageId(QSqlDatabase database,
                                       const QString &ownerUserId,
                                       const QString &messageId);
    static QList<PendingMessage> failedOutgoingMessages(QSqlDatabase database,
                                                        const QString &ownerUserId);
    static bool outgoingMessageByLocalId(QSqlDatabase database,
                                         const QString &ownerUserId,
                                         const QString &localId,
                                         PendingMessage *message);
    static QString conversationForLocalId(QSqlDatabase database,
                                          const QString &ownerUserId,
                                          const QString &localId);
    static bool recallCandidateByKey(QSqlDatabase database,
                                     const QString &ownerUserId,
                                     const QString &messageKey,
                                     RecallCandidate *candidate);
    static bool deleteMessageByLocalId(QSqlDatabase database,
                                       const QString &ownerUserId,
                                       const QString &localId);
    static bool deleteConversationMessages(QSqlDatabase database,
                                           const QString &ownerUserId,
                                           const QString &conversation);
    static bool deletePlaceholderIncomingMessages(QSqlDatabase database,
                                                  const QString &ownerUserId,
                                                  const QString &body);
    static void markMessageRecalled(QSqlDatabase database,
                                    const QString &ownerUserId,
                                    const QString &localId,
                                    const QString &messageId,
                                    const QString &displayText);
    static bool updateOutgoingStatusByMessageId(QSqlDatabase database,
                                                const QString &ownerUserId,
                                                const QString &messageId,
                                                const QString &status);
    static void markConversationMessagesReadLocally(QSqlDatabase database,
                                                    const QString &ownerUserId,
                                                    const QString &conversation);
};
