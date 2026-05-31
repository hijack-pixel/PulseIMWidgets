#include "userrepository.h"

#include "cryptoservice.h"

#include <QDateTime>
#include <QObject>
#include <QSqlQuery>

void UserRepository::ensureDefaultUsers(QSqlDatabase database, const QStringList &defaultUsers)
{
    if (!database.isOpen()) {
        return;
    }

    for (const QString &username : defaultUsers) {
        if (userExists(database, username)) {
            continue;
        }

        const QString passwordHash =
            CryptoService::passwordHashStringFor(QStringLiteral("123456"));
        QSqlQuery query(database);
        query.prepare(
            "INSERT INTO users (username, display_name, password, password_hash, password_salt, "
            "created_at) "
            "VALUES (?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(username) DO NOTHING");
        query.addBindValue(username);
        query.addBindValue(username);
        query.addBindValue(QStringLiteral("migrated"));
        query.addBindValue(passwordHash);
        query.addBindValue(QString());
        query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        query.exec();
    }
}

QStringList UserRepository::availableUserIds(QSqlDatabase database)
{
    QStringList users;
    if (!database.isOpen()) {
        return users;
    }

    QSqlQuery query(database);
    query.prepare("SELECT username FROM users ORDER BY username COLLATE NOCASE ASC");
    if (!query.exec()) {
        return users;
    }

    while (query.next()) {
        const QString username = query.value(0).toString().trimmed();
        if (!username.isEmpty()) {
            users.append(username);
        }
    }

    return users;
}

bool UserRepository::authenticateUser(QSqlDatabase database,
                                      const QString &username,
                                      const QString &password)
{
    if (!database.isOpen() || username.isEmpty() || password.isEmpty()) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare(
        "SELECT password, password_hash, password_salt "
        "FROM users WHERE username = ? LIMIT 1");
    query.addBindValue(username);
    if (!query.exec() || !query.next()) {
        return false;
    }

    const QString storedPassword = query.value(0).toString();
    const QString storedPasswordHash = query.value(1).toString();
    const QString storedSalt = query.value(2).toString();
    if (!storedPasswordHash.isEmpty()) {
        return CryptoService::verifyPasswordHashString(password, storedPasswordHash);
    }

    bool authenticated = false;
    if (!storedSalt.isEmpty()) {
        authenticated = (storedPassword == CryptoService::passwordHashFor(password, storedSalt));
    } else {
        authenticated = (storedPassword == password);
    }

    if (!authenticated) {
        return false;
    }

    QSqlQuery migrateQuery(database);
    migrateQuery.prepare(
        "UPDATE users SET password_hash = ?, password = ?, password_salt = NULL "
        "WHERE username = ?");
    migrateQuery.addBindValue(CryptoService::passwordHashStringFor(password));
    migrateQuery.addBindValue(QStringLiteral("migrated"));
    migrateQuery.addBindValue(username);
    migrateQuery.exec();

    return true;
}

bool UserRepository::userExists(QSqlDatabase database, const QString &username)
{
    if (!database.isOpen() || username.isEmpty()) {
        return false;
    }

    QSqlQuery query(database);
    query.prepare("SELECT 1 FROM users WHERE username = ? LIMIT 1");
    query.addBindValue(username);
    return query.exec() && query.next();
}

bool UserRepository::registerUser(QSqlDatabase database,
                                  const QString &username,
                                  const QString &displayName,
                                  const QString &password,
                                  QString *errorMessage)
{
    const QString trimmedUsername = username.trimmed();
    const QString trimmedDisplayName = displayName.trimmed();

    if (!database.isOpen()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Database is not available.");
        }
        return false;
    }

    if (trimmedUsername.size() < 3) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Username must be at least 3 characters.");
        }
        return false;
    }

    if (trimmedDisplayName.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Display name cannot be empty.");
        }
        return false;
    }

    if (password.size() < 6) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Password must be at least 6 characters.");
        }
        return false;
    }

    if (userExists(database, trimmedUsername)) {
        if (errorMessage) {
            *errorMessage = QObject::tr("That username is already taken.");
        }
        return false;
    }

    const QString passwordHash = CryptoService::passwordHashStringFor(password);
    QSqlQuery query(database);
    query.prepare(
        "INSERT INTO users (username, display_name, password, password_hash, password_salt, "
        "created_at) "
        "VALUES (?, ?, ?, ?, ?, ?)");
    query.addBindValue(trimmedUsername);
    query.addBindValue(trimmedDisplayName);
    query.addBindValue(QStringLiteral("migrated"));
    query.addBindValue(passwordHash);
    query.addBindValue(QString());
    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));

    if (!query.exec()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Registration failed. Please try again.");
        }
        return false;
    }

    return true;
}

QString UserRepository::displayNameForUserId(QSqlDatabase database, const QString &userId)
{
    if (!database.isOpen() || userId.isEmpty()) {
        return userId;
    }

    QSqlQuery query(database);
    query.prepare("SELECT display_name FROM users WHERE username = ? LIMIT 1");
    query.addBindValue(userId);
    if (query.exec() && query.next()) {
        const QString displayName = query.value(0).toString().trimmed();
        if (!displayName.isEmpty()) {
            return displayName;
        }
    }

    return userId;
}
