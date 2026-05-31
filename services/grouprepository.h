#pragma once

#include <QSqlDatabase>
#include <QString>
#include <QStringList>

class GroupRepository
{
public:
    static void ensureDefaultGroups(QSqlDatabase database, const QStringList &members);
    static QStringList availableGroupConversations(QSqlDatabase database,
                                                   const QString &userId);
    static QStringList groupMemberUserIds(QSqlDatabase database,
                                          const QString &conversation);
    static QString groupDisplayName(QSqlDatabase database, const QString &conversation);
    static QString groupOwnerUserId(QSqlDatabase database, const QString &conversation);

    static bool createGroupConversation(QSqlDatabase database,
                                        const QString &ownerUserId,
                                        const QString &groupName,
                                        const QStringList &memberUserIds,
                                        QString *conversationId = nullptr,
                                        QString *errorMessage = nullptr);
    static bool addMembersToGroupConversation(QSqlDatabase database,
                                              const QString &ownerUserId,
                                              const QString &conversation,
                                              const QStringList &memberUserIds,
                                              QStringList *addedUserIds = nullptr,
                                              QString *errorMessage = nullptr);
    static bool removeMembersFromGroupConversation(QSqlDatabase database,
                                                   const QString &ownerUserId,
                                                   const QString &conversation,
                                                   const QStringList &memberUserIds,
                                                   QStringList *removedUserIds = nullptr,
                                                   QString *errorMessage = nullptr);
    static bool leaveGroupConversation(QSqlDatabase database,
                                       const QString &ownerUserId,
                                       const QString &conversation,
                                       QString *errorMessage = nullptr);
    static bool dissolveGroupConversation(QSqlDatabase database,
                                          const QString &ownerUserId,
                                          const QString &conversation,
                                          QString *errorMessage = nullptr);
};
