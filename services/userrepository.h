#pragma once

#include <QSqlDatabase>
#include <QString>
#include <QStringList>

class UserRepository
{
public:
    static void ensureDefaultUsers(QSqlDatabase database, const QStringList &defaultUsers);
    static QStringList availableUserIds(QSqlDatabase database);
    static bool authenticateUser(QSqlDatabase database,
                                 const QString &username,
                                 const QString &password);
    static bool userExists(QSqlDatabase database, const QString &username);
    static bool registerUser(QSqlDatabase database,
                             const QString &username,
                             const QString &displayName,
                             const QString &password,
                             QString *errorMessage = nullptr);
    static QString displayNameForUserId(QSqlDatabase database, const QString &userId);
};
