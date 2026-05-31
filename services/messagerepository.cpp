#include "messagerepository.h"

#include <QDateTime>
#include <QDebug>
#include <QSqlError>
#include <QSqlQuery>

namespace {

QString conversationScopeSql()
{
    return QStringLiteral(
        "(conversation_db_id = (SELECT id FROM conversations WHERE stable_key = ?) "
        "OR (conversation_db_id IS NULL AND conversation = ?)) ");
}

void bindConversationScope(QSqlQuery &query, const QString &conversation)
{
    query.addBindValue(conversation);
    query.addBindValue(conversation);
}

void ensureConversation(QSqlDatabase database, const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "INSERT OR IGNORE INTO conversations "
        "(stable_key, type, title, updated_at) "
        "VALUES (?, ?, ?, ?)");
    query.addBindValue(conversation);
    query.addBindValue(conversation.startsWith(QStringLiteral("group:"))
                           ? QStringLiteral("group")
                           : QStringLiteral("dm"));
    query.addBindValue(conversation);
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.exec();
}

} // namespace

void MessageRepository::saveConversationDraft(QSqlDatabase database,
                                              const QString &ownerUserId,
                                              const QString &conversation,
                                              const QString &draftText)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return;
    }

    ensureConversation(database, conversation);

    QSqlQuery query(database);
    query.prepare(
        "INSERT INTO conversation_drafts "
        "(owner_user_id, owner_user_db_id, conversation, conversation_db_id, draft_text, updated_at) "
        "VALUES (?, (SELECT id FROM users WHERE username = ?), ?, "
        "(SELECT id FROM conversations WHERE stable_key = ?), ?, ?) "
        "ON CONFLICT(owner_user_id, conversation) DO UPDATE SET "
        "owner_user_db_id = excluded.owner_user_db_id, "
        "conversation_db_id = excluded.conversation_db_id, "
        "draft_text = excluded.draft_text, "
        "updated_at = excluded.updated_at");
    query.addBindValue(ownerUserId);
    query.addBindValue(ownerUserId);
    query.addBindValue(conversation);
    query.addBindValue(conversation);
    query.addBindValue(draftText);
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.exec();
}

QString MessageRepository::loadConversationDraft(QSqlDatabase database,
                                                 const QString &ownerUserId,
                                                 const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return QString();
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT draft_text FROM conversation_drafts "
        "WHERE owner_user_id = ? AND " + conversationScopeSql() +
        " ORDER BY updated_at DESC LIMIT 1");
    query.addBindValue(ownerUserId);
    bindConversationScope(query, conversation);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }

    return QString();
}

void MessageRepository::clearConversationDraft(QSqlDatabase database,
                                               const QString &ownerUserId,
                                               const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "DELETE FROM conversation_drafts "
        "WHERE owner_user_id = ? AND " + conversationScopeSql());
    query.addBindValue(ownerUserId);
    bindConversationScope(query, conversation);
    query.exec();
}

void MessageRepository::upsertConversationSessionKey(QSqlDatabase database,
                                                     const QString &ownerUserId,
                                                     const QString &roomId,
                                                     const QString &sessionKey)
{
    if (!database.isOpen() || roomId.isEmpty() || sessionKey.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "INSERT INTO conversation_keys "
        "(owner_user_id, owner_user_db_id, room_id, conversation_db_id, session_key, updated_at) "
        "VALUES (?, (SELECT id FROM users WHERE username = ?), ?, "
        "(SELECT id FROM conversations WHERE stable_key = ?), ?, ?) "
        "ON CONFLICT(owner_user_id, room_id) DO UPDATE SET "
        "owner_user_db_id = excluded.owner_user_db_id, "
        "conversation_db_id = excluded.conversation_db_id, "
        "session_key = excluded.session_key, "
        "updated_at = excluded.updated_at");
    query.addBindValue(ownerUserId);
    query.addBindValue(ownerUserId);
    query.addBindValue(roomId);
    query.addBindValue(roomId);
    query.addBindValue(sessionKey);
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.exec();
}

QString MessageRepository::conversationSessionKey(QSqlDatabase database,
                                                  const QString &ownerUserId,
                                                  const QString &roomId)
{
    if (!database.isOpen() || roomId.isEmpty()) {
        return QString();
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT session_key FROM conversation_keys "
        "WHERE owner_user_id = ? AND room_id = ? LIMIT 1");
    query.addBindValue(ownerUserId);
    query.addBindValue(roomId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }

    return QString();
}

bool MessageRepository::messageExists(QSqlDatabase database,
                                      const QString &ownerUserId,
                                      const QString &localId,
                                      const QString &messageId)
{
    if (!database.isOpen() || (localId.isEmpty() && messageId.isEmpty())) {
        return false;
    }

    QSqlQuery query(database);
    if (!localId.isEmpty() && !messageId.isEmpty()) {
        query.prepare(
            "SELECT 1 FROM messages "
            "WHERE owner_user_id = ? AND (local_id = ? OR message_id = ?) LIMIT 1");
        query.addBindValue(ownerUserId);
        query.addBindValue(localId);
        query.addBindValue(messageId);
    } else if (!localId.isEmpty()) {
        query.prepare(
            "SELECT 1 FROM messages WHERE owner_user_id = ? AND local_id = ? LIMIT 1");
        query.addBindValue(ownerUserId);
        query.addBindValue(localId);
    } else {
        query.prepare(
            "SELECT 1 FROM messages WHERE owner_user_id = ? AND message_id = ? LIMIT 1");
        query.addBindValue(ownerUserId);
        query.addBindValue(messageId);
    }

    return query.exec() && query.next();
}

QList<MessageRepository::MessageRecord> MessageRepository::conversationMessages(
    QSqlDatabase database,
    const QString &ownerUserId,
    const QString &conversation,
    int limit)
{
    QList<MessageRecord> messages;
    if (!database.isOpen() || conversation.isEmpty()) {
        return messages;
    }

    QSqlQuery query(database);
    if (limit > 0) {
        query.prepare(
            "SELECT local_id, message_id, sender_user_id, sender, body, message_type, file_name, "
            "file_path, time_text, status, delivered_at, read_at, is_outgoing, is_recalled "
            "FROM ("
            "SELECT id, local_id, message_id, sender_user_id, sender, body, message_type, file_name, "
            "file_path, time_text, status, delivered_at, read_at, is_outgoing, is_recalled "
            "FROM messages WHERE owner_user_id = ? AND " + conversationScopeSql() +
            "ORDER BY id DESC LIMIT ?"
            ") ORDER BY id ASC");
        query.addBindValue(ownerUserId);
        bindConversationScope(query, conversation);
        query.addBindValue(limit);
    } else {
        query.prepare(
            "SELECT local_id, message_id, sender_user_id, sender, body, message_type, file_name, "
            "file_path, time_text, status, delivered_at, read_at, is_outgoing, is_recalled "
            "FROM messages WHERE owner_user_id = ? AND " + conversationScopeSql() +
            "ORDER BY id ASC");
        query.addBindValue(ownerUserId);
        bindConversationScope(query, conversation);
    }

    if (!query.exec()) {
        return messages;
    }

    while (query.next()) {
        MessageRecord message;
        message.localId = query.value(0).toString();
        message.messageId = query.value(1).toString();
        message.senderUserId = query.value(2).toString();
        message.sender = query.value(3).toString();
        message.body = query.value(4).toString();
        message.messageType = query.value(5).toString();
        message.fileName = query.value(6).toString();
        message.filePath = query.value(7).toString();
        message.timeText = query.value(8).toString();
        message.status = query.value(9).toString();
        message.deliveredAt = query.value(10).toString();
        message.readAt = query.value(11).toString();
        message.isOutgoing = query.value(12).toInt() == 1;
        message.isRecalled = query.value(13).toInt() == 1;
        messages.append(message);
    }

    return messages;
}

QStringList MessageRepository::incomingMessageIdsForConversation(QSqlDatabase database,
                                                                 const QString &ownerUserId,
                                                                 const QString &conversation)
{
    QStringList messageIds;
    if (!database.isOpen() || conversation.isEmpty()) {
        return messageIds;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT message_id FROM messages "
        "WHERE owner_user_id = ? AND " + conversationScopeSql() +
        "AND is_outgoing = 0 "
        "AND message_id IS NOT NULL AND message_id != ''");
    query.addBindValue(ownerUserId);
    bindConversationScope(query, conversation);

    if (!query.exec()) {
        return messageIds;
    }

    while (query.next()) {
        messageIds.append(query.value(0).toString());
    }

    return messageIds;
}

bool MessageRepository::latestConversationMessage(QSqlDatabase database,
                                                  const QString &ownerUserId,
                                                  const QString &conversation,
                                                  MessageRecord *message)
{
    if (!message) {
        return false;
    }

    const QList<MessageRecord> messages =
        conversationMessages(database, ownerUserId, conversation, 1);
    if (messages.isEmpty()) {
        return false;
    }

    *message = messages.constLast();
    return true;
}

QHash<QString, int> MessageRepository::unreadCountsByConversation(QSqlDatabase database,
                                                                  const QString &ownerUserId)
{
    QHash<QString, int> counts;
    if (!database.isOpen()) {
        return counts;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT COALESCE(c.stable_key, m.conversation), COUNT(*) "
        "FROM messages m "
        "LEFT JOIN conversations c ON c.id = m.conversation_db_id "
        "WHERE m.owner_user_id = ? AND m.is_outgoing = 0 AND m.is_read = 0 "
        "AND m.is_recalled = 0 "
        "GROUP BY COALESCE(c.stable_key, m.conversation)");
    query.addBindValue(ownerUserId);

    if (!query.exec()) {
        return counts;
    }

    while (query.next()) {
        const QString conversation = query.value(0).toString();
        if (!conversation.isEmpty()) {
            counts.insert(conversation, query.value(1).toInt());
        }
    }

    return counts;
}

void MessageRepository::saveMessage(QSqlDatabase database,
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
                                    bool isOutgoing)
{
    if (!database.isOpen() || messageExists(database, ownerUserId, localId, messageId)) {
        return;
    }

    ensureConversation(database, conversation);

    QSqlQuery query(database);
    query.prepare(
        "INSERT INTO messages "
        "(owner_user_id, owner_user_db_id, conversation, conversation_db_id, local_id, message_id, "
        "sender_user_id, sender_user_db_id, sender, body, "
        "message_type, file_name, file_path, time_text, status, delivered_at, read_at, "
        "is_outgoing, is_recalled, is_read, created_at) "
        "VALUES (?, (SELECT id FROM users WHERE username = ?), ?, "
        "(SELECT id FROM conversations WHERE stable_key = ?), "
        "NULLIF(?, ''), NULLIF(?, ''), ?, "
        "(SELECT id FROM users WHERE username = NULLIF(?, '')), "
        "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    query.addBindValue(ownerUserId);
    query.addBindValue(ownerUserId);
    query.addBindValue(conversation);
    query.addBindValue(conversation);
    query.addBindValue(localId);
    query.addBindValue(messageId);
    query.addBindValue(senderUserId);
    query.addBindValue(senderUserId);
    query.addBindValue(sender);
    query.addBindValue(message);
    query.addBindValue(messageType);
    query.addBindValue(fileName);
    query.addBindValue(filePath);
    query.addBindValue(timeText);
    query.addBindValue(status);
    query.addBindValue(QString());
    query.addBindValue(QString());
    query.addBindValue(isOutgoing ? 1 : 0);
    query.addBindValue(0);
    query.addBindValue(isOutgoing ? 1 : 0);
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    query.exec();
}

void MessageRepository::updateMessageStatus(QSqlDatabase database,
                                            const QString &ownerUserId,
                                            const QString &localId,
                                            const QString &status)
{
    if (!database.isOpen()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "UPDATE messages SET "
        "status = CASE "
        "WHEN status IN ('delivered', 'read') AND ? = 'success' THEN status "
        "WHEN status = 'read' AND ? = 'delivered' THEN status "
        "ELSE ? "
        "END "
        "WHERE owner_user_id = ? AND local_id = ?");
    query.addBindValue(status);
    query.addBindValue(status);
    query.addBindValue(status);
    query.addBindValue(ownerUserId);
    query.addBindValue(localId);
    query.exec();
}

void MessageRepository::updateMessageAck(QSqlDatabase database,
                                         const QString &ownerUserId,
                                         const QString &localId,
                                         const QString &messageId,
                                         const QString &status)
{
    if (!database.isOpen() || localId.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "UPDATE messages SET "
        "message_id = COALESCE(NULLIF(message_id, ''), ?), "
        "status = CASE "
        "WHEN status IN ('delivered', 'read') THEN status "
        "ELSE ? "
        "END "
        "WHERE owner_user_id = ? AND local_id = ?");
    query.addBindValue(messageId);
    query.addBindValue(status);
    query.addBindValue(ownerUserId);
    query.addBindValue(localId);
    query.exec();
}

void MessageRepository::updateMessageReadByMessageId(QSqlDatabase database,
                                                     const QString &ownerUserId,
                                                     const QString &messageId,
                                                     const QString &status,
                                                     const QString &readAt)
{
    if (!database.isOpen() || messageId.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "UPDATE messages SET status = ?, read_at = ?, is_read = 1 "
        "WHERE owner_user_id = ? AND message_id = ? AND is_outgoing = 1");
    query.addBindValue(status);
    query.addBindValue(readAt);
    query.addBindValue(ownerUserId);
    query.addBindValue(messageId);
    query.exec();
}

void MessageRepository::updateMessageDeliveredByMessageId(QSqlDatabase database,
                                                          const QString &ownerUserId,
                                                          const QString &messageId,
                                                          const QString &status,
                                                          const QString &deliveredAt)
{
    if (!database.isOpen() || messageId.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "UPDATE messages SET status = ?, delivered_at = COALESCE(NULLIF(delivered_at, ''), ?) "
        "WHERE owner_user_id = ? AND message_id = ? AND is_outgoing = 1");
    query.addBindValue(status);
    query.addBindValue(deliveredAt);
    query.addBindValue(ownerUserId);
    query.addBindValue(messageId);
    query.exec();
}

void MessageRepository::updateMessageDeliveredByIds(QSqlDatabase database,
                                                    const QString &ownerUserId,
                                                    const QString &localId,
                                                    const QString &messageId,
                                                    const QString &status,
                                                    const QString &deliveredAt)
{
    if (!database.isOpen() || (localId.isEmpty() && messageId.isEmpty())) {
        return;
    }

    QSqlQuery query(database);
    if (!localId.isEmpty() && !messageId.isEmpty()) {
        query.prepare(
            "UPDATE messages "
            "SET status = ?, "
            "delivered_at = COALESCE(NULLIF(delivered_at, ''), ?), "
            "message_id = COALESCE(NULLIF(message_id, ''), ?) "
            "WHERE owner_user_id = ? AND is_outgoing = 1 AND (local_id = ? OR message_id = ?)");
        query.addBindValue(status);
        query.addBindValue(deliveredAt);
        query.addBindValue(messageId);
        query.addBindValue(ownerUserId);
        query.addBindValue(localId);
        query.addBindValue(messageId);
    } else if (!localId.isEmpty()) {
        query.prepare(
            "UPDATE messages "
            "SET status = ?, delivered_at = COALESCE(NULLIF(delivered_at, ''), ?) "
            "WHERE owner_user_id = ? AND is_outgoing = 1 AND local_id = ?");
        query.addBindValue(status);
        query.addBindValue(deliveredAt);
        query.addBindValue(ownerUserId);
        query.addBindValue(localId);
    } else {
        query.prepare(
            "UPDATE messages "
            "SET status = ?, delivered_at = COALESCE(NULLIF(delivered_at, ''), ?) "
            "WHERE owner_user_id = ? AND is_outgoing = 1 AND message_id = ?");
        query.addBindValue(status);
        query.addBindValue(deliveredAt);
        query.addBindValue(ownerUserId);
        query.addBindValue(messageId);
    }

    const bool ok = query.exec();
    qDebug() << "Delivered update"
             << "ok=" << ok
             << "rows=" << query.numRowsAffected()
             << "localId=" << localId
             << "messageId=" << messageId
             << "status=" << status
             << "deliveredAt=" << deliveredAt
             << "error=" << query.lastError().text();
}

QString MessageRepository::localIdForMessageId(QSqlDatabase database,
                                               const QString &ownerUserId,
                                               const QString &messageId)
{
    if (!database.isOpen() || messageId.isEmpty()) {
        return QString();
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT local_id FROM messages "
        "WHERE owner_user_id = ? AND message_id = ? LIMIT 1");
    query.addBindValue(ownerUserId);
    query.addBindValue(messageId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }

    return QString();
}

QList<MessageRepository::PendingMessage> MessageRepository::failedOutgoingMessages(
    QSqlDatabase database,
    const QString &ownerUserId)
{
    QList<PendingMessage> messages;
    if (!database.isOpen()) {
        return messages;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT conversation, local_id, body, time_text, message_type, file_name, file_path "
        "FROM messages "
        "WHERE owner_user_id = ? AND is_outgoing = 1 AND status = 'failed' "
        "ORDER BY id ASC");
    query.addBindValue(ownerUserId);

    if (!query.exec()) {
        return messages;
    }

    while (query.next()) {
        PendingMessage message;
        message.conversation = query.value(0).toString();
        message.localId = query.value(1).toString();
        message.body = query.value(2).toString();
        message.timeText = query.value(3).toString();
        message.messageType =
            query.value(4).toString().isEmpty() ? QStringLiteral("text")
                                                : query.value(4).toString();
        message.fileName = query.value(5).toString();
        message.filePath = query.value(6).toString();
        messages.append(message);
    }

    return messages;
}

bool MessageRepository::outgoingMessageByLocalId(QSqlDatabase database,
                                                 const QString &ownerUserId,
                                                 const QString &localId,
                                                 PendingMessage *message)
{
    if (!database.isOpen() || localId.isEmpty() || !message) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT conversation, local_id, body, time_text, message_type, file_name, file_path "
        "FROM messages "
        "WHERE owner_user_id = ? AND local_id = ? AND is_outgoing = 1 LIMIT 1");
    query.addBindValue(ownerUserId);
    query.addBindValue(localId);

    if (!query.exec() || !query.next()) {
        return false;
    }

    message->conversation = query.value(0).toString();
    message->localId = query.value(1).toString();
    message->body = query.value(2).toString();
    message->timeText = query.value(3).toString();
    message->messageType =
        query.value(4).toString().isEmpty() ? QStringLiteral("text")
                                            : query.value(4).toString();
    message->fileName = query.value(5).toString();
    message->filePath = query.value(6).toString();
    return true;
}

QString MessageRepository::conversationForLocalId(QSqlDatabase database,
                                                  const QString &ownerUserId,
                                                  const QString &localId)
{
    if (!database.isOpen() || localId.isEmpty()) {
        return QString();
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT conversation FROM messages WHERE owner_user_id = ? AND local_id = ? LIMIT 1");
    query.addBindValue(ownerUserId);
    query.addBindValue(localId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }

    return QString();
}

bool MessageRepository::recallCandidateByKey(QSqlDatabase database,
                                             const QString &ownerUserId,
                                             const QString &messageKey,
                                             RecallCandidate *candidate)
{
    if (!database.isOpen() || messageKey.isEmpty() || !candidate) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT conversation, message_id, local_id, is_outgoing, is_recalled, created_at "
        "FROM messages "
        "WHERE owner_user_id = ? AND (local_id = ? OR message_id = ?) "
        "ORDER BY id DESC LIMIT 1");
    query.addBindValue(ownerUserId);
    query.addBindValue(messageKey);
    query.addBindValue(messageKey);

    if (!query.exec() || !query.next()) {
        return false;
    }

    candidate->conversation = query.value(0).toString();
    candidate->messageId = query.value(1).toString();
    candidate->localId = query.value(2).toString();
    candidate->isOutgoing = query.value(3).toInt() == 1;
    candidate->isRecalled = query.value(4).toInt() == 1;
    candidate->createdAt = query.value(5).toString();
    return true;
}

bool MessageRepository::deleteMessageByLocalId(QSqlDatabase database,
                                               const QString &ownerUserId,
                                               const QString &localId)
{
    if (!database.isOpen() || localId.isEmpty()) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare("DELETE FROM messages WHERE owner_user_id = ? AND local_id = ?");
    query.addBindValue(ownerUserId);
    query.addBindValue(localId);
    return query.exec();
}

bool MessageRepository::deleteConversationMessages(QSqlDatabase database,
                                                   const QString &ownerUserId,
                                                   const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare(
        "DELETE FROM messages "
        "WHERE owner_user_id = ? AND " + conversationScopeSql());
    query.addBindValue(ownerUserId);
    bindConversationScope(query, conversation);
    return query.exec();
}

bool MessageRepository::deletePlaceholderIncomingMessages(QSqlDatabase database,
                                                          const QString &ownerUserId,
                                                          const QString &body)
{
    if (!database.isOpen() || body.isEmpty()) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare(
        "DELETE FROM messages "
        "WHERE owner_user_id = ? AND body = ? AND is_outgoing = 0 AND message_id = ''");
    query.addBindValue(ownerUserId);
    query.addBindValue(body);
    return query.exec();
}

void MessageRepository::markMessageRecalled(QSqlDatabase database,
                                            const QString &ownerUserId,
                                            const QString &localId,
                                            const QString &messageId,
                                            const QString &displayText)
{
    if (!database.isOpen() || (localId.isEmpty() && messageId.isEmpty())) {
        return;
    }

    QSqlQuery query(database);
    if (!localId.isEmpty() && !messageId.isEmpty()) {
        query.prepare(
            "UPDATE messages SET body = ?, status = ?, is_recalled = 1 "
            "WHERE owner_user_id = ? AND (local_id = ? OR message_id = ?)");
        query.addBindValue(displayText);
        query.addBindValue(QStringLiteral("recalled"));
        query.addBindValue(ownerUserId);
        query.addBindValue(localId);
        query.addBindValue(messageId);
    } else if (!localId.isEmpty()) {
        query.prepare(
            "UPDATE messages SET body = ?, status = ?, is_recalled = 1 "
            "WHERE owner_user_id = ? AND local_id = ?");
        query.addBindValue(displayText);
        query.addBindValue(QStringLiteral("recalled"));
        query.addBindValue(ownerUserId);
        query.addBindValue(localId);
    } else {
        query.prepare(
            "UPDATE messages SET body = ?, status = ?, is_recalled = 1 "
            "WHERE owner_user_id = ? AND message_id = ?");
        query.addBindValue(displayText);
        query.addBindValue(QStringLiteral("recalled"));
        query.addBindValue(ownerUserId);
        query.addBindValue(messageId);
    }

    query.exec();
}

bool MessageRepository::updateOutgoingStatusByMessageId(QSqlDatabase database,
                                                        const QString &ownerUserId,
                                                        const QString &messageId,
                                                        const QString &status)
{
    if (!database.isOpen() || messageId.isEmpty()) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare(
        "UPDATE messages SET status = ? "
        "WHERE owner_user_id = ? AND message_id = ? AND is_outgoing = 1");
    query.addBindValue(status);
    query.addBindValue(ownerUserId);
    query.addBindValue(messageId);
    return query.exec();
}

void MessageRepository::markConversationMessagesReadLocally(QSqlDatabase database,
                                                            const QString &ownerUserId,
                                                            const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "UPDATE messages SET is_read = 1 "
        "WHERE owner_user_id = ? AND " + conversationScopeSql() +
        "AND is_outgoing = 0");
    query.addBindValue(ownerUserId);
    bindConversationScope(query, conversation);
    query.exec();
}
