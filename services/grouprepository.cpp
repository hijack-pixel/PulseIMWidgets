#include "grouprepository.h"

#include <QDateTime>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>

namespace {

QString groupScopeSql()
{
    return QStringLiteral(
        "(conversation_db_id = (SELECT id FROM conversations WHERE stable_key = ?) "
        "OR (conversation_db_id IS NULL AND conversation_id = ?)) ");
}

QString groupMemberScopeSql()
{
    return QStringLiteral(
        "(group_id = (SELECT id FROM groups WHERE conversation_id = ?) "
        "OR (group_id IS NULL AND conversation_id = ?)) ");
}

QString conversationScopeSql()
{
    return QStringLiteral(
        "(conversation_db_id = (SELECT id FROM conversations WHERE stable_key = ?) "
        "OR (conversation_db_id IS NULL AND conversation = ?)) ");
}

void bindScope(QSqlQuery &query, const QString &conversation)
{
    query.addBindValue(conversation);
    query.addBindValue(conversation);
}

void ensureGroupConversation(QSqlDatabase database,
                             const QString &conversation,
                             const QString &groupName,
                             const QString &ownerUserId)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return;
    }

    QSqlQuery query(database);
    query.prepare(
        "INSERT INTO conversations "
        "(stable_key, type, title, created_by_user_id, created_at, updated_at) "
        "VALUES (?, 'group', ?, ?, ?, ?) "
        "ON CONFLICT(stable_key) DO UPDATE SET "
        "type = 'group', "
        "title = excluded.title, "
        "created_by_user_id = excluded.created_by_user_id, "
        "updated_at = excluded.updated_at");
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    query.addBindValue(conversation);
    query.addBindValue(groupName.isEmpty() ? conversation : groupName);
    query.addBindValue(ownerUserId);
    query.addBindValue(now);
    query.addBindValue(now);
    query.exec();
}

} // namespace

void GroupRepository::ensureDefaultGroups(QSqlDatabase database, const QStringList &members)
{
    if (!database.isOpen()) {
        return;
    }

    struct DefaultGroup {
        const char *conversationId;
        const char *groupName;
    };

    static const DefaultGroup defaultGroups[] = {
        {"group:general", "General Group"},
        {"group:project", "Project Group"},
        {"group:announcements", "Announcements"}
    };

    for (const DefaultGroup &group : defaultGroups) {
        const QString conversationId = QString::fromUtf8(group.conversationId);
        const QString groupName = QString::fromUtf8(group.groupName);
        ensureGroupConversation(database,
                                conversationId,
                                groupName,
                                QStringLiteral("pulseim"));

        QSqlQuery groupQuery(database);
        groupQuery.prepare(
            "INSERT INTO groups "
            "(conversation_id, conversation_db_id, group_name, created_by, created_by_user_db_id, created_at) "
            "VALUES (?, (SELECT id FROM conversations WHERE stable_key = ?), ?, ?, "
            "(SELECT id FROM users WHERE username = ?), ?) "
            "ON CONFLICT(conversation_id) DO NOTHING");
        groupQuery.addBindValue(conversationId);
        groupQuery.addBindValue(conversationId);
        groupQuery.addBindValue(groupName);
        groupQuery.addBindValue(QStringLiteral("pulseim"));
        groupQuery.addBindValue(QStringLiteral("pulseim"));
        groupQuery.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        groupQuery.exec();

        for (const QString &member : members) {
            QSqlQuery memberQuery(database);
            memberQuery.prepare(
                "INSERT INTO group_members (conversation_id, group_id, user_id, user_db_id, joined_at) "
                "VALUES (?, (SELECT id FROM groups WHERE conversation_id = ?), ?, "
                "(SELECT id FROM users WHERE username = ?), ?) "
                "ON CONFLICT(conversation_id, user_id) DO NOTHING");
            memberQuery.addBindValue(conversationId);
            memberQuery.addBindValue(conversationId);
            memberQuery.addBindValue(member);
            memberQuery.addBindValue(member);
            memberQuery.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            memberQuery.exec();
        }
    }
}

QStringList GroupRepository::availableGroupConversations(QSqlDatabase database,
                                                         const QString &userId)
{
    QStringList groups;
    if (!database.isOpen()) {
        return groups;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT conversation_id FROM ("
        "SELECT g.conversation_id, g.group_name "
        "FROM groups g "
        "JOIN group_members gm ON gm.group_id = g.id "
        "WHERE gm.user_id = ? "
        "UNION "
        "SELECT g.conversation_id, g.group_name "
        "FROM groups g "
        "JOIN group_members gm ON gm.conversation_id = g.conversation_id "
        "WHERE gm.group_id IS NULL AND gm.user_id = ?"
        ") ORDER BY group_name COLLATE NOCASE ASC");
    query.addBindValue(userId);
    query.addBindValue(userId);
    if (!query.exec()) {
        return groups;
    }

    while (query.next()) {
        const QString conversationId = query.value(0).toString().trimmed();
        if (!conversationId.isEmpty()) {
            groups.append(conversationId);
        }
    }

    return groups;
}

QStringList GroupRepository::groupMemberUserIds(QSqlDatabase database,
                                                const QString &conversation)
{
    QStringList members;
    if (!database.isOpen() || conversation.isEmpty()) {
        return members;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT user_id FROM group_members "
        "WHERE " + groupMemberScopeSql() +
        "ORDER BY user_id COLLATE NOCASE ASC");
    bindScope(query, conversation);
    if (!query.exec()) {
        return members;
    }

    while (query.next()) {
        const QString userId = query.value(0).toString().trimmed();
        if (!userId.isEmpty()) {
            members.append(userId);
        }
    }

    return members;
}

QString GroupRepository::groupDisplayName(QSqlDatabase database, const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return QString();
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT group_name FROM groups "
        "WHERE " + groupScopeSql() +
        "LIMIT 1");
    bindScope(query, conversation);
    if (query.exec() && query.next()) {
        return query.value(0).toString().trimmed();
    }

    return QString();
}

QString GroupRepository::groupOwnerUserId(QSqlDatabase database, const QString &conversation)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        return QString();
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT created_by FROM groups "
        "WHERE " + groupScopeSql() +
        "LIMIT 1");
    bindScope(query, conversation);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }

    return QString();
}

bool GroupRepository::createGroupConversation(QSqlDatabase database,
                                              const QString &ownerUserId,
                                              const QString &groupName,
                                              const QStringList &memberUserIds,
                                              QString *conversationId,
                                              QString *errorMessage)
{
    const QString trimmedGroupName = groupName.trimmed();
    if (!database.isOpen()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Database is not available.");
        }
        return false;
    }

    if (trimmedGroupName.size() < 3) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Group name must be at least 3 characters.");
        }
        return false;
    }

    QSqlQuery duplicateNameQuery(database);
    duplicateNameQuery.prepare(
        "SELECT 1 FROM groups WHERE LOWER(group_name) = LOWER(?) LIMIT 1");
    duplicateNameQuery.addBindValue(trimmedGroupName);
    if (duplicateNameQuery.exec() && duplicateNameQuery.next()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("A group with this name already exists.");
        }
        return false;
    }

    QSet<QString> members(memberUserIds.begin(), memberUserIds.end());
    members.insert(ownerUserId);
    if (members.size() < 2) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Choose at least one other member.");
        }
        return false;
    }

    QString normalizedId = trimmedGroupName.toLower();
    normalizedId.replace(' ', '_');
    normalizedId.remove(QRegularExpression(QStringLiteral("[^a-z0-9_]+")));
    if (normalizedId.isEmpty()) {
        normalizedId = QStringLiteral("group_%1").arg(QDateTime::currentMSecsSinceEpoch());
    }

    QString finalConversationId = QStringLiteral("group:%1").arg(normalizedId);
    QSqlQuery existingQuery(database);
    existingQuery.prepare(
        "SELECT 1 FROM groups "
        "WHERE " + groupScopeSql() +
        "LIMIT 1");
    bindScope(existingQuery, finalConversationId);
    if (existingQuery.exec() && existingQuery.next()) {
        finalConversationId =
            QStringLiteral("group:%1_%2").arg(normalizedId).arg(QDateTime::currentMSecsSinceEpoch());
    }

    ensureGroupConversation(database, finalConversationId, trimmedGroupName, ownerUserId);

    const bool inTransaction = database.transaction();
    QSqlQuery groupQuery(database);
    groupQuery.prepare(
        "INSERT INTO groups "
        "(conversation_id, conversation_db_id, group_name, created_by, created_by_user_db_id, created_at) "
        "VALUES (?, (SELECT id FROM conversations WHERE stable_key = ?), ?, ?, "
        "(SELECT id FROM users WHERE username = ?), ?)");
    groupQuery.addBindValue(finalConversationId);
    groupQuery.addBindValue(finalConversationId);
    groupQuery.addBindValue(trimmedGroupName);
    groupQuery.addBindValue(ownerUserId);
    groupQuery.addBindValue(ownerUserId);
    groupQuery.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));

    if (!groupQuery.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to create group.");
        }
        return false;
    }

    const QString joinedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    for (const QString &member : std::as_const(members)) {
        QSqlQuery memberQuery(database);
        memberQuery.prepare(
            "INSERT INTO group_members (conversation_id, group_id, user_id, user_db_id, joined_at) "
            "VALUES (?, (SELECT id FROM groups WHERE conversation_id = ?), ?, "
            "(SELECT id FROM users WHERE username = ?), ?)");
        memberQuery.addBindValue(finalConversationId);
        memberQuery.addBindValue(finalConversationId);
        memberQuery.addBindValue(member);
        memberQuery.addBindValue(member);
        memberQuery.addBindValue(joinedAt);
        if (!memberQuery.exec()) {
            if (inTransaction) {
                database.rollback();
            }
            if (errorMessage) {
                *errorMessage = QObject::tr("Failed to create group members.");
            }
            return false;
        }
    }

    if (inTransaction && !database.commit()) {
        database.rollback();
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to save group changes.");
        }
        return false;
    }

    if (conversationId) {
        *conversationId = finalConversationId;
    }
    return true;
}

bool GroupRepository::addMembersToGroupConversation(QSqlDatabase database,
                                                    const QString &ownerUserId,
                                                    const QString &conversation,
                                                    const QStringList &memberUserIds,
                                                    QStringList *addedUserIds,
                                                    QString *errorMessage)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("That group is not available.");
        }
        return false;
    }

    if (groupOwnerUserId(database, conversation) != ownerUserId) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Only the group creator can add members.");
        }
        return false;
    }

    const QStringList existingMemberList = groupMemberUserIds(database, conversation);
    const QSet<QString> existingMembers(existingMemberList.begin(), existingMemberList.end());
    QStringList candidates;
    for (const QString &userId : memberUserIds) {
        const QString trimmed = userId.trimmed();
        if (trimmed.isEmpty() || existingMembers.contains(trimmed)) {
            continue;
        }
        candidates.append(trimmed);
    }
    candidates.removeDuplicates();

    if (candidates.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Choose at least one new member.");
        }
        return false;
    }

    const QString joinedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QStringList actuallyAdded;
    const bool inTransaction = database.transaction();
    for (const QString &userId : std::as_const(candidates)) {
        QSqlQuery insertQuery(database);
        insertQuery.prepare(
            "INSERT INTO group_members (conversation_id, group_id, user_id, user_db_id, joined_at) "
            "VALUES (?, (SELECT id FROM groups WHERE conversation_id = ?), ?, "
            "(SELECT id FROM users WHERE username = ?), ?)");
        insertQuery.addBindValue(conversation);
        insertQuery.addBindValue(conversation);
        insertQuery.addBindValue(userId);
        insertQuery.addBindValue(userId);
        insertQuery.addBindValue(joinedAt);
        if (insertQuery.exec()) {
            actuallyAdded.append(userId);
        } else {
            if (inTransaction) {
                database.rollback();
            }
            if (errorMessage) {
                *errorMessage = QObject::tr("Failed to add members to the group.");
            }
            return false;
        }
    }

    if (actuallyAdded.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to add members to the group.");
        }
        return false;
    }

    if (inTransaction && !database.commit()) {
        database.rollback();
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to save group changes.");
        }
        return false;
    }

    if (addedUserIds) {
        *addedUserIds = actuallyAdded;
    }
    return true;
}

bool GroupRepository::removeMembersFromGroupConversation(QSqlDatabase database,
                                                         const QString &ownerUserId,
                                                         const QString &conversation,
                                                         const QStringList &memberUserIds,
                                                         QStringList *removedUserIds,
                                                         QString *errorMessage)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("That group is not available.");
        }
        return false;
    }

    if (groupOwnerUserId(database, conversation) != ownerUserId) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Only the group creator can remove members.");
        }
        return false;
    }

    const QStringList existingMemberList = groupMemberUserIds(database, conversation);
    const QSet<QString> existingMembers(existingMemberList.begin(), existingMemberList.end());
    QStringList candidates;
    for (const QString &userId : memberUserIds) {
        const QString trimmed = userId.trimmed();
        if (trimmed.isEmpty() || trimmed == ownerUserId || !existingMembers.contains(trimmed)) {
            continue;
        }
        candidates.append(trimmed);
    }
    candidates.removeDuplicates();

    if (candidates.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Choose at least one removable member.");
        }
        return false;
    }

    QStringList actuallyRemoved;
    const bool inTransaction = database.transaction();
    for (const QString &userId : std::as_const(candidates)) {
        QSqlQuery deleteQuery(database);
        deleteQuery.prepare(
            "DELETE FROM group_members "
            "WHERE " + groupMemberScopeSql() +
            "AND user_id = ?");
        bindScope(deleteQuery, conversation);
        deleteQuery.addBindValue(userId);
        if (deleteQuery.exec() && deleteQuery.numRowsAffected() > 0) {
            QSqlQuery deleteDraftQuery(database);
            deleteDraftQuery.prepare(
                "DELETE FROM conversation_drafts "
                "WHERE owner_user_id = ? AND " + conversationScopeSql());
            deleteDraftQuery.addBindValue(userId);
            bindScope(deleteDraftQuery, conversation);
            if (!deleteDraftQuery.exec()) {
                if (inTransaction) {
                    database.rollback();
                }
                if (errorMessage) {
                    *errorMessage = QObject::tr("Failed to remove members from the group.");
                }
                return false;
            }
            actuallyRemoved.append(userId);
        } else {
            if (inTransaction) {
                database.rollback();
            }
            if (errorMessage) {
                *errorMessage = QObject::tr("Failed to remove members from the group.");
            }
            return false;
        }
    }

    if (actuallyRemoved.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to remove members from the group.");
        }
        return false;
    }

    if (inTransaction && !database.commit()) {
        database.rollback();
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to save group changes.");
        }
        return false;
    }

    if (removedUserIds) {
        *removedUserIds = actuallyRemoved;
    }
    return true;
}

bool GroupRepository::leaveGroupConversation(QSqlDatabase database,
                                             const QString &ownerUserId,
                                             const QString &conversation,
                                             QString *errorMessage)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("That group is not available.");
        }
        return false;
    }

    if (groupOwnerUserId(database, conversation) == ownerUserId) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Group owners should dissolve the group instead.");
        }
        return false;
    }

    const bool inTransaction = database.transaction();
    QSqlQuery deleteMembership(database);
    deleteMembership.prepare(
        "DELETE FROM group_members "
        "WHERE " + groupMemberScopeSql() +
        "AND user_id = ?");
    bindScope(deleteMembership, conversation);
    deleteMembership.addBindValue(ownerUserId);
    if (!deleteMembership.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to leave the group.");
        }
        return false;
    }

    QSqlQuery deleteDraft(database);
    deleteDraft.prepare(
        "DELETE FROM conversation_drafts "
        "WHERE owner_user_id = ? AND " + conversationScopeSql());
    deleteDraft.addBindValue(ownerUserId);
    bindScope(deleteDraft, conversation);
    if (!deleteDraft.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to leave the group.");
        }
        return false;
    }

    QSqlQuery markRead(database);
    markRead.prepare(
        "UPDATE messages SET is_read = 1 "
        "WHERE owner_user_id = ? AND " + conversationScopeSql());
    markRead.addBindValue(ownerUserId);
    bindScope(markRead, conversation);
    if (!markRead.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to leave the group.");
        }
        return false;
    }

    if (inTransaction && !database.commit()) {
        database.rollback();
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to save group changes.");
        }
        return false;
    }

    return true;
}

bool GroupRepository::dissolveGroupConversation(QSqlDatabase database,
                                                const QString &ownerUserId,
                                                const QString &conversation,
                                                QString *errorMessage)
{
    if (!database.isOpen() || conversation.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("That group is not available.");
        }
        return false;
    }

    if (groupOwnerUserId(database, conversation) != ownerUserId) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Only the group creator can dissolve this group.");
        }
        return false;
    }

    const bool inTransaction = database.transaction();
    QSqlQuery deleteMembers(database);
    deleteMembers.prepare(
        "DELETE FROM group_members "
        "WHERE " + groupMemberScopeSql());
    bindScope(deleteMembers, conversation);
    if (!deleteMembers.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to dissolve the group.");
        }
        return false;
    }

    QSqlQuery deleteGroup(database);
    deleteGroup.prepare(
        "DELETE FROM groups "
        "WHERE " + groupScopeSql());
    bindScope(deleteGroup, conversation);
    if (!deleteGroup.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to dissolve the group.");
        }
        return false;
    }

    QSqlQuery deleteDrafts(database);
    deleteDrafts.prepare(
        "DELETE FROM conversation_drafts "
        "WHERE " + conversationScopeSql());
    bindScope(deleteDrafts, conversation);
    if (!deleteDrafts.exec()) {
        if (inTransaction) {
            database.rollback();
        }
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to dissolve the group.");
        }
        return false;
    }

    if (inTransaction && !database.commit()) {
        database.rollback();
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to save group changes.");
        }
        return false;
    }

    return true;
}
