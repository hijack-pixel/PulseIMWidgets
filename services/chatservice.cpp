#include "chatservice.h"

#include "cryptoservice.h"

#include <QObject>
#include <QStringList>
#include <algorithm>

QString ChatService::roomIdForConversation(const QString &conversation,
                                           const QString &selfUserId,
                                           bool isGroupConversation)
{
    if (isGroupConversation) {
        return conversation;
    }

    const QString otherUserId = conversation.trimmed();
    if (selfUserId.isEmpty() || otherUserId.isEmpty()) {
        return QString();
    }

    QStringList participants = {selfUserId, otherUserId};
    std::sort(participants.begin(), participants.end());
    return QStringLiteral("dm:%1:%2").arg(participants.at(0), participants.at(1));
}

QString ChatService::conversationForRoom(const QString &roomId,
                                         const QString &senderId,
                                         const QString &selfUserId,
                                         bool isGroupRoom)
{
    if (isGroupRoom) {
        return roomId;
    }

    if (roomId.startsWith(QStringLiteral("dm:"))) {
        const QStringList parts = roomId.split(':');
        if (parts.size() == 3) {
            if (parts.at(1) == selfUserId) {
                return parts.at(2);
            }
            if (parts.at(2) == selfUserId) {
                return parts.at(1);
            }
        }
    }

    return senderId.isEmpty() ? roomId : senderId;
}

QString ChatService::currentConversationPresenceText(const QString &conversation,
                                                     const QString &displayName,
                                                     bool isGroupConversation,
                                                     const QSet<QString> &onlineUsers)
{
    if (conversation.isEmpty()) {
        return QString();
    }

    if (isGroupConversation) {
        return QObject::tr("%1 group chat").arg(displayName);
    }

    return onlineUsers.contains(conversation) ? QObject::tr("%1 is online").arg(displayName)
                                              : QObject::tr("%1 is offline").arg(displayName);
}

QString ChatService::statusDisplayText(const QString &status,
                                       const QString &deliveredAt,
                                       const QString &readAt)
{
    if (status == QStringLiteral("sending")) {
        return QObject::tr("... sending");
    }

    if (status == QStringLiteral("failed")) {
        return QObject::tr("! failed");
    }

    if (status == QStringLiteral("success")) {
        return QObject::tr("ok sent");
    }

    if (status == QStringLiteral("recalled")) {
        return QObject::tr("message recalled");
    }

    if (status == QStringLiteral("read") && !readAt.isEmpty()) {
        return QObject::tr("read %1").arg(readAt);
    }

    if (status == QStringLiteral("delivered") && !deliveredAt.isEmpty()) {
        return QObject::tr(">> delivered %1").arg(deliveredAt);
    }

    return status;
}

QString ChatService::previewTextForMessage(const QString &messageType,
                                           const QString &message,
                                           const QString &fileName)
{
    if (messageType == QStringLiteral("file")) {
        return QObject::tr("[File] %1").arg(fileName.isEmpty() ? QObject::tr("Unnamed file")
                                                               : fileName);
    }

    if (messageType == QStringLiteral("system")) {
        return message;
    }

    return message;
}

QString ChatService::displayMessageBody(const QString &conversation,
                                        const QString &messageType,
                                        const QString &body,
                                        const QString &fileName,
                                        const QString &roomId,
                                        const QString &sessionKey)
{
    if (messageType == QStringLiteral("system")) {
        return body;
    }

    const QString plainBody =
        decryptMessageBodyForConversation(conversation, body, roomId, sessionKey);
    return previewTextForMessage(messageType, plainBody, fileName);
}

QString ChatService::encryptMessageBodyForConversation(const QString &conversation,
                                                       const QString &plainText,
                                                       const QString &roomId,
                                                       const QString &sessionKey)
{
    Q_UNUSED(conversation);
    return CryptoService::encryptAeadText(sessionKey.isEmpty() ? roomId : sessionKey, plainText);
}

QString ChatService::decryptMessageBodyForConversation(const QString &conversation,
                                                       const QString &messageBody,
                                                       const QString &roomId,
                                                       const QString &sessionKey)
{
    const QString primaryKeyMaterial = sessionKey.isEmpty() ? roomId : sessionKey;

    if (messageBody.startsWith(QStringLiteral("aead1:"))) {
        const QString sessionScopedText =
            CryptoService::decryptAeadText(primaryKeyMaterial, messageBody);
        if (CryptoService::looksLikeReadablePlainText(sessionScopedText)) {
            return sessionScopedText;
        }

        const QString roomScopedText = CryptoService::decryptAeadText(roomId, messageBody);
        if (CryptoService::looksLikeReadablePlainText(roomScopedText)) {
            return roomScopedText;
        }

        const QString legacyConversationScopedText =
            CryptoService::decryptAeadText(conversation, messageBody);
        if (CryptoService::looksLikeReadablePlainText(legacyConversationScopedText)) {
            return legacyConversationScopedText;
        }

        return sessionScopedText;
    }

    if (!messageBody.startsWith(QStringLiteral("cipher:"))) {
        return messageBody;
    }

    const QString sessionScopedText =
        CryptoService::decryptLegacyText(primaryKeyMaterial, messageBody);
    if (CryptoService::looksLikeReadablePlainText(sessionScopedText)) {
        return sessionScopedText;
    }

    const QString roomScopedText = CryptoService::decryptLegacyText(roomId, messageBody);
    if (CryptoService::looksLikeReadablePlainText(roomScopedText)) {
        return roomScopedText;
    }

    const QString legacyConversationScopedText =
        CryptoService::decryptLegacyText(conversation, messageBody);
    if (CryptoService::looksLikeReadablePlainText(legacyConversationScopedText)) {
        return legacyConversationScopedText;
    }

    return sessionScopedText;
}
