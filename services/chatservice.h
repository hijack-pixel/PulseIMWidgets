#ifndef CHATSERVICE_H
#define CHATSERVICE_H

#include <QSet>
#include <QString>

class ChatService
{
public:
    static QString roomIdForConversation(const QString &conversation,
                                         const QString &selfUserId,
                                         bool isGroupConversation);
    static QString conversationForRoom(const QString &roomId,
                                       const QString &senderId,
                                       const QString &selfUserId,
                                       bool isGroupRoom);
    static QString currentConversationPresenceText(const QString &conversation,
                                                   const QString &displayName,
                                                   bool isGroupConversation,
                                                   const QSet<QString> &onlineUsers);
    static QString statusDisplayText(const QString &status,
                                     const QString &deliveredAt,
                                     const QString &readAt);
    static QString previewTextForMessage(const QString &messageType,
                                         const QString &message,
                                         const QString &fileName);
    static QString displayMessageBody(const QString &conversation,
                                      const QString &messageType,
                                      const QString &body,
                                      const QString &fileName,
                                      const QString &roomId,
                                      const QString &sessionKey);
    static QString encryptMessageBodyForConversation(const QString &conversation,
                                                     const QString &plainText,
                                                     const QString &roomId,
                                                     const QString &sessionKey);
    static QString decryptMessageBodyForConversation(const QString &conversation,
                                                     const QString &messageBody,
                                                     const QString &roomId,
                                                     const QString &sessionKey);
};

#endif // CHATSERVICE_H
