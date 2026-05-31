#include "databasemanager.h"

#include <QDir>
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

namespace {

bool execSql(QSqlDatabase database, const QString &sql)
{
    QSqlQuery query(database);
    const bool ok = query.exec(sql);
    if (!ok) {
        qWarning() << "Database schema SQL failed:" << query.lastError().text() << sql;
    }
    return ok;
}

void dropCompatibilityTriggers(QSqlDatabase database)
{
    static const char *triggerNames[] = {
        "validate_groups_created_by_insert",
        "validate_groups_created_by_update",
        "validate_group_members_insert",
        "validate_group_members_update",
        "validate_drafts_owner_insert",
        "validate_drafts_owner_update",
        "validate_keys_owner_insert",
        "validate_keys_owner_update",
        "validate_messages_users_insert",
        "validate_messages_users_update",
        "validate_messages_status_insert",
        "validate_messages_status_update",
        "validate_messages_type_insert",
        "validate_messages_type_update",
        "validate_messages_conversation_id_insert",
        "validate_messages_conversation_id_update",
        "protect_referenced_user_delete",
        "protect_referenced_conversation_delete",
        "validate_group_members_group_id_insert",
        "validate_group_members_group_id_update",
        "validate_groups_conversation_id_insert",
        "validate_groups_conversation_id_update",
        "validate_drafts_conversation_id_insert",
        "validate_drafts_conversation_id_update",
        "validate_keys_conversation_id_insert",
        "validate_keys_conversation_id_update",
        "sync_conversation_after_group_insert",
        "sync_conversation_after_group_update",
        "sync_group_conversation_db_id_after_insert",
        "sync_group_conversation_db_id_after_update",
        "cleanup_group_members_after_group_delete",
        "sync_conversation_after_message_insert",
        "sync_conversation_after_message_update",
        "sync_conversation_after_draft_insert",
        "sync_conversation_after_draft_update",
        "sync_conversation_after_group_key_insert",
        "sync_group_member_after_insert",
        "sync_group_member_after_update",
        "sync_message_user_db_ids_after_insert",
        "sync_message_user_db_ids_after_update",
        "sync_group_user_db_id_after_insert",
        "sync_group_user_db_id_after_update",
        "sync_group_member_user_db_id_after_insert",
        "sync_group_member_user_db_id_after_update",
        "sync_draft_user_db_id_after_insert",
        "sync_draft_user_db_id_after_update",
        "sync_key_user_db_id_after_insert",
        "sync_key_user_db_id_after_update",
        "sync_conversation_created_by_db_id_after_insert",
        "sync_conversation_created_by_db_id_after_update",
    };

    for (const char *triggerName : triggerNames) {
        execSql(database, QStringLiteral("DROP TRIGGER IF EXISTS %1").arg(triggerName));
    }
}

int currentSchemaVersion(QSqlDatabase database)
{
    execSql(database,
            QStringLiteral(
                "CREATE TABLE IF NOT EXISTS schema_migrations ("
                "version INTEGER PRIMARY KEY,"
                "applied_at TEXT NOT NULL"
                ")"));

    QSqlQuery query(database);
    if (query.exec(QStringLiteral("SELECT COALESCE(MAX(version), 0) FROM schema_migrations")) &&
        query.next()) {
        return query.value(0).toInt();
    }

    return 0;
}

bool backupDatabaseBeforeMigration(QSqlDatabase database, int targetVersion, QString *errorMessage)
{
    const QString databasePath = database.databaseName();
    if (databasePath.isEmpty() || databasePath == QStringLiteral(":memory:") ||
        !QFileInfo::exists(databasePath)) {
        return true;
    }

    const QFileInfo info(databasePath);
    const QString backupStem =
        QStringLiteral("%1.before-v%2.%3")
            .arg(info.completeBaseName())
            .arg(targetVersion)
            .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddHHmmss")));
    const QString backupPath = info.dir().filePath(backupStem + QStringLiteral(".bak"));

    if (QFile::exists(backupPath) && !QFile::remove(backupPath)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to replace database backup: %1").arg(backupPath);
        }
        return false;
    }

    if (!QFile::copy(databasePath, backupPath)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to create database backup: %1").arg(backupPath);
        }
        return false;
    }

    const QString walPath = databasePath + QStringLiteral("-wal");
    const QString shmPath = databasePath + QStringLiteral("-shm");
    if (QFileInfo::exists(walPath)) {
        QFile::copy(walPath, info.dir().filePath(backupStem + QStringLiteral(".wal.bak")));
    }
    if (QFileInfo::exists(shmPath)) {
        QFile::copy(shmPath, info.dir().filePath(backupStem + QStringLiteral(".shm.bak")));
    }

    qInfo() << "Database backup created before migration:" << backupPath;
    return true;
}

void markSchemaVersion(QSqlDatabase database, int version)
{
    QSqlQuery query(database);
    query.prepare(
        "INSERT OR REPLACE INTO schema_migrations (version, applied_at) "
        "VALUES (?, datetime('now'))");
    query.addBindValue(version);
    if (!query.exec()) {
        qWarning() << "Failed to mark schema version" << version << query.lastError().text();
    }
}

bool columnExists(QSqlDatabase database, const QString &tableName, const QString &columnName)
{
    QSqlQuery query(database);
    query.prepare(QStringLiteral("PRAGMA table_info(%1)").arg(tableName));
    if (!query.exec()) {
        qWarning() << "Failed to inspect table columns" << tableName << query.lastError().text();
        return false;
    }

    while (query.next()) {
        if (query.value(1).toString().compare(columnName, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }

    return false;
}

bool addColumnIfMissing(QSqlDatabase database,
                        const QString &tableName,
                        const QString &columnName,
                        const QString &definition)
{
    if (columnExists(database, tableName, columnName)) {
        return true;
    }

    return execSql(database,
                   QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 %3")
                       .arg(tableName, columnName, definition));
}

void ensureReferencedUsers(QSqlDatabase database)
{
    execSql(database,
            "INSERT OR IGNORE INTO users (username, display_name, password, password_hash, password_salt, created_at) "
            "SELECT owner_user_id, owner_user_id, '', NULL, NULL, datetime('now') "
            "FROM messages WHERE owner_user_id IS NOT NULL AND owner_user_id != ''");
    execSql(database,
            "INSERT OR IGNORE INTO users (username, display_name, password, password_hash, password_salt, created_at) "
            "SELECT sender_user_id, sender_user_id, '', NULL, NULL, datetime('now') "
            "FROM messages WHERE sender_user_id IS NOT NULL AND sender_user_id != ''");
    execSql(database,
            "INSERT OR IGNORE INTO users (username, display_name, password, password_hash, password_salt, created_at) "
            "SELECT created_by, created_by, '', NULL, NULL, datetime('now') "
            "FROM groups WHERE created_by IS NOT NULL AND created_by != ''");
    execSql(database,
            "INSERT OR IGNORE INTO users (username, display_name, password, password_hash, password_salt, created_at) "
            "SELECT user_id, user_id, '', NULL, NULL, datetime('now') "
            "FROM group_members WHERE user_id IS NOT NULL AND user_id != ''");
    execSql(database,
            "INSERT OR IGNORE INTO users (username, display_name, password, password_hash, password_salt, created_at) "
            "SELECT owner_user_id, owner_user_id, '', NULL, NULL, datetime('now') "
            "FROM conversation_drafts WHERE owner_user_id IS NOT NULL AND owner_user_id != ''");
    execSql(database,
            "INSERT OR IGNORE INTO users (username, display_name, password, password_hash, password_salt, created_at) "
            "SELECT owner_user_id, owner_user_id, '', NULL, NULL, datetime('now') "
            "FROM conversation_keys WHERE owner_user_id IS NOT NULL AND owner_user_id != ''");
}

void ensureConversationRows(QSqlDatabase database)
{
    execSql(database,
            "INSERT OR IGNORE INTO conversations "
            "(stable_key, type, title, created_by_user_id, created_at, updated_at) "
            "SELECT conversation_id, 'group', group_name, created_by, created_at, created_at "
            "FROM groups WHERE conversation_id IS NOT NULL AND conversation_id != ''");
    execSql(database,
            "INSERT OR IGNORE INTO conversations "
            "(stable_key, type, title, created_at, updated_at) "
            "SELECT DISTINCT conversation, "
            "CASE WHEN conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
            "conversation, created_at, created_at "
            "FROM messages WHERE conversation IS NOT NULL AND conversation != ''");
    execSql(database,
            "INSERT OR IGNORE INTO conversations "
            "(stable_key, type, title, updated_at) "
            "SELECT DISTINCT conversation, "
            "CASE WHEN conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
            "conversation, updated_at "
            "FROM conversation_drafts WHERE conversation IS NOT NULL AND conversation != ''");
    execSql(database,
            "INSERT OR IGNORE INTO conversations "
            "(stable_key, type, title, updated_at) "
            "SELECT DISTINCT room_id, 'group', room_id, updated_at "
            "FROM conversation_keys WHERE room_id LIKE 'group:%'");
}

bool migrateToSchemaVersion2(QSqlDatabase database, QString *errorMessage)
{
    if (currentSchemaVersion(database) >= 2) {
        return true;
    }

    if (!backupDatabaseBeforeMigration(database, 2, errorMessage)) {
        return false;
    }

    dropCompatibilityTriggers(database);
    ensureReferencedUsers(database);
    ensureConversationRows(database);

    execSql(database,
            "UPDATE messages SET conversation_db_id = "
            "(SELECT id FROM conversations WHERE stable_key = messages.conversation) "
            "WHERE conversation_db_id IS NULL");
    execSql(database,
            "UPDATE conversation_drafts SET conversation_db_id = "
            "(SELECT id FROM conversations WHERE stable_key = conversation_drafts.conversation) "
            "WHERE conversation_db_id IS NULL");
    execSql(database,
            "UPDATE conversation_keys SET conversation_db_id = "
            "(SELECT id FROM conversations WHERE stable_key = conversation_keys.room_id) "
            "WHERE conversation_db_id IS NULL AND room_id LIKE 'group:%'");
    execSql(database,
            "UPDATE groups SET conversation_db_id = "
            "(SELECT id FROM conversations WHERE stable_key = groups.conversation_id) "
            "WHERE conversation_db_id IS NULL");
    execSql(database,
            "UPDATE group_members SET group_id = "
            "(SELECT id FROM groups WHERE conversation_id = group_members.conversation_id) "
            "WHERE group_id IS NULL");

    execSql(database, QStringLiteral("PRAGMA foreign_keys = OFF"));
    const bool inTransaction = database.transaction();

    bool ok = true;
    auto run = [&](const QString &sql) {
        ok = execSql(database, sql) && ok;
    };

    run("DROP TABLE IF EXISTS messages_legacy_v1");
    run("DROP TABLE IF EXISTS conversation_drafts_legacy_v1");
    run("DROP TABLE IF EXISTS conversation_keys_legacy_v1");
    run("DROP TABLE IF EXISTS group_members_legacy_v1");
    run("DROP TABLE IF EXISTS groups_legacy_v1");

    run("ALTER TABLE messages RENAME TO messages_legacy_v1");
    run("ALTER TABLE conversation_drafts RENAME TO conversation_drafts_legacy_v1");
    run("ALTER TABLE conversation_keys RENAME TO conversation_keys_legacy_v1");
    run("ALTER TABLE group_members RENAME TO group_members_legacy_v1");
    run("ALTER TABLE groups RENAME TO groups_legacy_v1");

    run("CREATE TABLE messages ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "conversation TEXT NOT NULL,"
        "conversation_db_id INTEGER NOT NULL REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "sender TEXT NOT NULL,"
        "body TEXT NOT NULL,"
        "message_type TEXT NOT NULL DEFAULT 'text' CHECK(message_type IN ('text', 'file', 'system')),"
        "file_name TEXT,"
        "file_path TEXT,"
        "time_text TEXT NOT NULL,"
        "local_id TEXT,"
        "message_id TEXT,"
        "sender_user_id TEXT REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "status TEXT NOT NULL DEFAULT 'success' CHECK(status IN ('sending', 'success', 'sent', 'delivered', 'read', 'failed', 'recalled')),"
        "delivered_at TEXT,"
        "read_at TEXT,"
        "is_outgoing INTEGER NOT NULL DEFAULT 0 CHECK(is_outgoing IN (0, 1)),"
        "is_recalled INTEGER NOT NULL DEFAULT 0 CHECK(is_recalled IN (0, 1)),"
        "is_read INTEGER NOT NULL DEFAULT 0 CHECK(is_read IN (0, 1)),"
        "created_at TEXT,"
        "UNIQUE(owner_user_id, local_id),"
        "UNIQUE(owner_user_id, message_id)"
        ")");
    run("INSERT OR IGNORE INTO messages "
        "(id, owner_user_id, conversation, conversation_db_id, sender, body, message_type, file_name, file_path, "
        "time_text, local_id, message_id, sender_user_id, status, delivered_at, read_at, is_outgoing, "
        "is_recalled, is_read, created_at) "
        "SELECT id, owner_user_id, conversation, conversation_db_id, sender, body, "
        "CASE WHEN message_type IN ('text', 'file', 'system') THEN message_type ELSE 'text' END, "
        "file_name, file_path, time_text, NULLIF(local_id, ''), NULLIF(message_id, ''), NULLIF(sender_user_id, ''), "
        "CASE WHEN status IN ('sending', 'success', 'sent', 'delivered', 'read', 'failed', 'recalled') THEN status ELSE 'success' END, "
        "delivered_at, read_at, COALESCE(is_outgoing, 0), COALESCE(is_recalled, 0), COALESCE(is_read, is_outgoing, 0), "
        "COALESCE(created_at, datetime('now')) "
        "FROM messages_legacy_v1 "
        "WHERE conversation_db_id IS NOT NULL "
        "ORDER BY id ASC");

    run("CREATE TABLE groups ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "conversation_id TEXT NOT NULL UNIQUE,"
        "conversation_db_id INTEGER NOT NULL UNIQUE REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "group_name TEXT NOT NULL,"
        "created_by TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "created_at TEXT"
        ")");
    run("INSERT OR IGNORE INTO groups "
        "(id, conversation_id, conversation_db_id, group_name, created_by, created_at) "
        "SELECT id, conversation_id, conversation_db_id, group_name, created_by, COALESCE(created_at, datetime('now')) "
        "FROM groups_legacy_v1 WHERE conversation_db_id IS NOT NULL ORDER BY id ASC");

    run("CREATE TABLE group_members ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "conversation_id TEXT NOT NULL,"
        "group_id INTEGER NOT NULL REFERENCES groups(id) ON UPDATE RESTRICT ON DELETE CASCADE,"
        "user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "joined_at TEXT,"
        "UNIQUE(group_id, user_id),"
        "UNIQUE(conversation_id, user_id)"
        ")");
    run("INSERT OR IGNORE INTO group_members "
        "(id, conversation_id, group_id, user_id, joined_at) "
        "SELECT gm.id, gm.conversation_id, COALESCE(gm.group_id, g.id), gm.user_id, COALESCE(gm.joined_at, datetime('now')) "
        "FROM group_members_legacy_v1 gm "
        "JOIN groups g ON g.conversation_id = gm.conversation_id "
        "WHERE gm.user_id IS NOT NULL AND gm.user_id != '' "
        "ORDER BY gm.id ASC");

    run("CREATE TABLE conversation_drafts ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "conversation TEXT NOT NULL,"
        "conversation_db_id INTEGER NOT NULL REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "draft_text TEXT NOT NULL DEFAULT '',"
        "updated_at TEXT,"
        "UNIQUE(owner_user_id, conversation),"
        "UNIQUE(owner_user_id, conversation_db_id)"
        ")");
    run("INSERT OR IGNORE INTO conversation_drafts "
        "(id, owner_user_id, conversation, conversation_db_id, draft_text, updated_at) "
        "SELECT id, owner_user_id, conversation, conversation_db_id, draft_text, COALESCE(updated_at, datetime('now')) "
        "FROM conversation_drafts_legacy_v1 "
        "WHERE conversation_db_id IS NOT NULL ORDER BY id ASC");

    run("CREATE TABLE conversation_keys ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "room_id TEXT NOT NULL,"
        "conversation_db_id INTEGER REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "session_key TEXT NOT NULL,"
        "updated_at TEXT,"
        "UNIQUE(owner_user_id, room_id),"
        "UNIQUE(owner_user_id, conversation_db_id)"
        ")");
    run("INSERT OR IGNORE INTO conversation_keys "
        "(id, owner_user_id, room_id, conversation_db_id, session_key, updated_at) "
        "SELECT id, owner_user_id, room_id, conversation_db_id, session_key, COALESCE(updated_at, datetime('now')) "
        "FROM conversation_keys_legacy_v1 ORDER BY id ASC");

    run("DROP TABLE messages_legacy_v1");
    run("DROP TABLE conversation_drafts_legacy_v1");
    run("DROP TABLE conversation_keys_legacy_v1");
    run("DROP TABLE group_members_legacy_v1");
    run("DROP TABLE groups_legacy_v1");

    if (inTransaction) {
        if (ok && database.commit()) {
            ok = true;
        } else {
            database.rollback();
            qWarning() << "Database schema migration v2 rolled back.";
            if (errorMessage) {
                *errorMessage = QStringLiteral("Database migration v2 failed and was rolled back.");
            }
            ok = false;
        }
    }

    execSql(database, QStringLiteral("PRAGMA foreign_keys = ON"));

    QSqlQuery check(database);
    if (ok && check.exec(QStringLiteral("PRAGMA foreign_key_check")) && check.next()) {
        qWarning() << "Database migration v2 foreign key check reported a problem:"
                   << check.value(0).toString()
                   << check.value(1).toString()
                   << check.value(2).toString()
                   << check.value(3).toString();
        if (errorMessage) {
            *errorMessage = QStringLiteral("Database migration v2 failed foreign key validation.");
        }
        ok = false;
    }

    if (ok) {
        markSchemaVersion(database, 2);
    }

    return ok;
}

bool migrateToSchemaVersion3(QSqlDatabase database, QString *errorMessage)
{
    if (currentSchemaVersion(database) >= 3) {
        return true;
    }

    if (!backupDatabaseBeforeMigration(database, 3, errorMessage)) {
        return false;
    }

    ensureReferencedUsers(database);

    bool ok = true;
    ok = addColumnIfMissing(database,
                            QStringLiteral("messages"),
                            QStringLiteral("owner_user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;
    ok = addColumnIfMissing(database,
                            QStringLiteral("messages"),
                            QStringLiteral("sender_user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;
    ok = addColumnIfMissing(database,
                            QStringLiteral("groups"),
                            QStringLiteral("created_by_user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;
    ok = addColumnIfMissing(database,
                            QStringLiteral("group_members"),
                            QStringLiteral("user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;
    ok = addColumnIfMissing(database,
                            QStringLiteral("conversation_drafts"),
                            QStringLiteral("owner_user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;
    ok = addColumnIfMissing(database,
                            QStringLiteral("conversation_keys"),
                            QStringLiteral("owner_user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;
    ok = addColumnIfMissing(database,
                            QStringLiteral("conversations"),
                            QStringLiteral("created_by_user_db_id"),
                            QStringLiteral("INTEGER")) &&
         ok;

    if (!ok) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Database migration v3 failed while adding user db id columns.");
        }
        return false;
    }

    ok = execSql(database,
                 "UPDATE messages SET "
                 "owner_user_db_id = (SELECT id FROM users WHERE username = messages.owner_user_id), "
                 "sender_user_db_id = (SELECT id FROM users WHERE username = messages.sender_user_id) "
                 "WHERE owner_user_db_id IS NULL OR sender_user_db_id IS NULL") &&
         ok;
    ok = execSql(database,
                 "UPDATE groups SET created_by_user_db_id = "
                 "(SELECT id FROM users WHERE username = groups.created_by) "
                 "WHERE created_by_user_db_id IS NULL") &&
         ok;
    ok = execSql(database,
                 "UPDATE group_members SET user_db_id = "
                 "(SELECT id FROM users WHERE username = group_members.user_id) "
                 "WHERE user_db_id IS NULL") &&
         ok;
    ok = execSql(database,
                 "UPDATE conversation_drafts SET owner_user_db_id = "
                 "(SELECT id FROM users WHERE username = conversation_drafts.owner_user_id) "
                 "WHERE owner_user_db_id IS NULL") &&
         ok;
    ok = execSql(database,
                 "UPDATE conversation_keys SET owner_user_db_id = "
                 "(SELECT id FROM users WHERE username = conversation_keys.owner_user_id) "
                 "WHERE owner_user_db_id IS NULL") &&
         ok;
    ok = execSql(database,
                 "UPDATE conversations SET created_by_user_db_id = "
                 "(SELECT id FROM users WHERE username = conversations.created_by_user_id) "
                 "WHERE created_by_user_db_id IS NULL") &&
         ok;

    if (!ok) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Database migration v3 failed while backfilling user db ids.");
        }
        return false;
    }

    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_messages_owner_user_db_id "
            "ON messages(owner_user_db_id, conversation_db_id, id)");
    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_messages_sender_user_db_id "
            "ON messages(sender_user_db_id)");
    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_groups_created_by_user_db_id "
            "ON groups(created_by_user_db_id)");
    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_group_members_user_db_id "
            "ON group_members(user_db_id)");
    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_drafts_owner_user_db_id "
            "ON conversation_drafts(owner_user_db_id, conversation_db_id)");
    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_keys_owner_user_db_id "
            "ON conversation_keys(owner_user_db_id, room_id)");
    execSql(database,
            "CREATE INDEX IF NOT EXISTS idx_conversations_created_by_user_db_id "
            "ON conversations(created_by_user_db_id)");

    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_message_user_db_ids_after_insert "
            "AFTER INSERT ON messages "
            "BEGIN "
            "UPDATE messages SET "
            "owner_user_db_id = (SELECT id FROM users WHERE username = NEW.owner_user_id), "
            "sender_user_db_id = (SELECT id FROM users WHERE username = NEW.sender_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_message_user_db_ids_after_update "
            "AFTER UPDATE OF owner_user_id, sender_user_id ON messages "
            "BEGIN "
            "UPDATE messages SET "
            "owner_user_db_id = (SELECT id FROM users WHERE username = NEW.owner_user_id), "
            "sender_user_db_id = (SELECT id FROM users WHERE username = NEW.sender_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_group_user_db_id_after_insert "
            "AFTER INSERT ON groups "
            "BEGIN "
            "UPDATE groups SET created_by_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.created_by) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_group_user_db_id_after_update "
            "AFTER UPDATE OF created_by ON groups "
            "BEGIN "
            "UPDATE groups SET created_by_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.created_by) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_group_member_user_db_id_after_insert "
            "AFTER INSERT ON group_members "
            "BEGIN "
            "UPDATE group_members SET user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_group_member_user_db_id_after_update "
            "AFTER UPDATE OF user_id ON group_members "
            "BEGIN "
            "UPDATE group_members SET user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_draft_user_db_id_after_insert "
            "AFTER INSERT ON conversation_drafts "
            "BEGIN "
            "UPDATE conversation_drafts SET owner_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_draft_user_db_id_after_update "
            "AFTER UPDATE OF owner_user_id ON conversation_drafts "
            "BEGIN "
            "UPDATE conversation_drafts SET owner_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_key_user_db_id_after_insert "
            "AFTER INSERT ON conversation_keys "
            "BEGIN "
            "UPDATE conversation_keys SET owner_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_key_user_db_id_after_update "
            "AFTER UPDATE OF owner_user_id ON conversation_keys "
            "BEGIN "
            "UPDATE conversation_keys SET owner_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_conversation_created_by_db_id_after_insert "
            "AFTER INSERT ON conversations "
            "BEGIN "
            "UPDATE conversations SET created_by_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.created_by_user_id) "
            "WHERE id = NEW.id; "
            "END");
    execSql(database,
            "CREATE TRIGGER IF NOT EXISTS sync_conversation_created_by_db_id_after_update "
            "AFTER UPDATE OF created_by_user_id ON conversations "
            "BEGIN "
            "UPDATE conversations SET created_by_user_db_id = "
            "(SELECT id FROM users WHERE username = NEW.created_by_user_id) "
            "WHERE id = NEW.id; "
            "END");

    QSqlQuery checkQuery(database);
    if (checkQuery.exec("SELECT COUNT(*) FROM messages WHERE owner_user_db_id IS NULL") &&
        checkQuery.next() && checkQuery.value(0).toInt() > 0) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Database migration v3 left messages without owner_user_db_id.");
        }
        return false;
    }

    markSchemaVersion(database, 3);
    return true;
}

bool migrateToSchemaVersion4(QSqlDatabase database, QString *errorMessage)
{
    if (currentSchemaVersion(database) >= 4) {
        return true;
    }

    if (!backupDatabaseBeforeMigration(database, 4, errorMessage)) {
        return false;
    }

    ensureReferencedUsers(database);

    execSql(database,
            "UPDATE messages SET "
            "owner_user_db_id = (SELECT id FROM users WHERE username = messages.owner_user_id), "
            "sender_user_db_id = (SELECT id FROM users WHERE username = messages.sender_user_id) "
            "WHERE owner_user_db_id IS NULL OR sender_user_db_id IS NULL");
    execSql(database,
            "UPDATE groups SET created_by_user_db_id = "
            "(SELECT id FROM users WHERE username = groups.created_by) "
            "WHERE created_by_user_db_id IS NULL");
    execSql(database,
            "UPDATE group_members SET user_db_id = "
            "(SELECT id FROM users WHERE username = group_members.user_id) "
            "WHERE user_db_id IS NULL");
    execSql(database,
            "UPDATE conversation_drafts SET owner_user_db_id = "
            "(SELECT id FROM users WHERE username = conversation_drafts.owner_user_id) "
            "WHERE owner_user_db_id IS NULL");
    execSql(database,
            "UPDATE conversation_keys SET owner_user_db_id = "
            "(SELECT id FROM users WHERE username = conversation_keys.owner_user_id) "
            "WHERE owner_user_db_id IS NULL");
    execSql(database,
            "UPDATE conversations SET created_by_user_db_id = "
            "(SELECT id FROM users WHERE username = conversations.created_by_user_id) "
            "WHERE created_by_user_db_id IS NULL");

    dropCompatibilityTriggers(database);
    execSql(database, QStringLiteral("PRAGMA foreign_keys = OFF"));

    bool ok = true;
    auto run = [&](const char *sql) {
        if (!execSql(database, QString::fromUtf8(sql))) {
            ok = false;
        }
    };

    const bool inTransaction = database.transaction();
    if (!inTransaction) {
        qWarning() << "Database schema migration v4 could not start a transaction:"
                   << database.lastError().text();
    }

    run("DROP TABLE IF EXISTS messages_legacy_v3");
    run("DROP TABLE IF EXISTS conversation_drafts_legacy_v3");
    run("DROP TABLE IF EXISTS conversation_keys_legacy_v3");
    run("DROP TABLE IF EXISTS group_members_legacy_v3");
    run("DROP TABLE IF EXISTS groups_legacy_v3");
    run("DROP TABLE IF EXISTS conversations_legacy_v3");

    run("ALTER TABLE messages RENAME TO messages_legacy_v3");
    run("ALTER TABLE conversation_drafts RENAME TO conversation_drafts_legacy_v3");
    run("ALTER TABLE conversation_keys RENAME TO conversation_keys_legacy_v3");
    run("ALTER TABLE group_members RENAME TO group_members_legacy_v3");
    run("ALTER TABLE groups RENAME TO groups_legacy_v3");
    run("ALTER TABLE conversations RENAME TO conversations_legacy_v3");

    run("CREATE TABLE conversations ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "stable_key TEXT NOT NULL UNIQUE,"
        "type TEXT NOT NULL CHECK(type IN ('dm', 'group')),"
        "title TEXT,"
        "created_by_user_id TEXT,"
        "created_by_user_db_id INTEGER REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "created_at TEXT,"
        "updated_at TEXT"
        ")");
    run("INSERT OR IGNORE INTO conversations "
        "(id, stable_key, type, title, created_by_user_id, created_by_user_db_id, created_at, updated_at) "
        "SELECT id, stable_key, "
        "CASE WHEN type IN ('dm', 'group') THEN type ELSE 'dm' END, "
        "title, NULLIF(created_by_user_id, ''), "
        "COALESCE(created_by_user_db_id, (SELECT id FROM users WHERE username = conversations_legacy_v3.created_by_user_id)), "
        "created_at, updated_at "
        "FROM conversations_legacy_v3 "
        "WHERE stable_key IS NOT NULL AND stable_key != '' "
        "ORDER BY id ASC");

    run("CREATE TABLE messages ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "owner_user_db_id INTEGER NOT NULL REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "conversation TEXT NOT NULL,"
        "conversation_db_id INTEGER NOT NULL REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "sender TEXT NOT NULL,"
        "body TEXT NOT NULL,"
        "message_type TEXT NOT NULL DEFAULT 'text' CHECK(message_type IN ('text', 'file', 'system')),"
        "file_name TEXT,"
        "file_path TEXT,"
        "time_text TEXT NOT NULL,"
        "local_id TEXT,"
        "message_id TEXT,"
        "sender_user_id TEXT REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "sender_user_db_id INTEGER REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "status TEXT NOT NULL DEFAULT 'success' CHECK(status IN ('sending', 'success', 'sent', 'delivered', 'read', 'failed', 'recalled')),"
        "delivered_at TEXT,"
        "read_at TEXT,"
        "is_outgoing INTEGER NOT NULL DEFAULT 0 CHECK(is_outgoing IN (0, 1)),"
        "is_recalled INTEGER NOT NULL DEFAULT 0 CHECK(is_recalled IN (0, 1)),"
        "is_read INTEGER NOT NULL DEFAULT 0 CHECK(is_read IN (0, 1)),"
        "created_at TEXT,"
        "UNIQUE(owner_user_id, local_id),"
        "UNIQUE(owner_user_id, message_id)"
        ")");
    run("INSERT OR IGNORE INTO messages "
        "(id, owner_user_id, owner_user_db_id, conversation, conversation_db_id, sender, body, "
        "message_type, file_name, file_path, time_text, local_id, message_id, sender_user_id, "
        "sender_user_db_id, status, delivered_at, read_at, is_outgoing, is_recalled, is_read, created_at) "
        "SELECT id, owner_user_id, "
        "COALESCE(owner_user_db_id, (SELECT id FROM users WHERE username = messages_legacy_v3.owner_user_id)), "
        "conversation, conversation_db_id, sender, body, "
        "CASE WHEN message_type IN ('text', 'file', 'system') THEN message_type ELSE 'text' END, "
        "file_name, file_path, time_text, NULLIF(local_id, ''), NULLIF(message_id, ''), NULLIF(sender_user_id, ''), "
        "COALESCE(sender_user_db_id, (SELECT id FROM users WHERE username = messages_legacy_v3.sender_user_id)), "
        "CASE WHEN status IN ('sending', 'success', 'sent', 'delivered', 'read', 'failed', 'recalled') THEN status ELSE 'success' END, "
        "delivered_at, read_at, COALESCE(is_outgoing, 0), COALESCE(is_recalled, 0), "
        "COALESCE(is_read, is_outgoing, 0), COALESCE(created_at, datetime('now')) "
        "FROM messages_legacy_v3 "
        "WHERE conversation_db_id IS NOT NULL "
        "AND COALESCE(owner_user_db_id, (SELECT id FROM users WHERE username = messages_legacy_v3.owner_user_id)) IS NOT NULL "
        "ORDER BY id ASC");

    run("CREATE TABLE groups ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "conversation_id TEXT NOT NULL UNIQUE,"
        "conversation_db_id INTEGER NOT NULL UNIQUE REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "group_name TEXT NOT NULL,"
        "created_by TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "created_by_user_db_id INTEGER NOT NULL REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "created_at TEXT"
        ")");
    run("INSERT OR IGNORE INTO groups "
        "(id, conversation_id, conversation_db_id, group_name, created_by, created_by_user_db_id, created_at) "
        "SELECT id, conversation_id, conversation_db_id, group_name, created_by, "
        "COALESCE(created_by_user_db_id, (SELECT id FROM users WHERE username = groups_legacy_v3.created_by)), "
        "COALESCE(created_at, datetime('now')) "
        "FROM groups_legacy_v3 "
        "WHERE conversation_db_id IS NOT NULL "
        "AND COALESCE(created_by_user_db_id, (SELECT id FROM users WHERE username = groups_legacy_v3.created_by)) IS NOT NULL "
        "ORDER BY id ASC");

    run("CREATE TABLE group_members ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "conversation_id TEXT NOT NULL,"
        "group_id INTEGER NOT NULL REFERENCES groups(id) ON UPDATE RESTRICT ON DELETE CASCADE,"
        "user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "user_db_id INTEGER NOT NULL REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "joined_at TEXT,"
        "UNIQUE(group_id, user_id),"
        "UNIQUE(conversation_id, user_id)"
        ")");
    run("INSERT OR IGNORE INTO group_members "
        "(id, conversation_id, group_id, user_id, user_db_id, joined_at) "
        "SELECT gm.id, gm.conversation_id, COALESCE(gm.group_id, g.id), gm.user_id, "
        "COALESCE(gm.user_db_id, (SELECT id FROM users WHERE username = gm.user_id)), "
        "COALESCE(gm.joined_at, datetime('now')) "
        "FROM group_members_legacy_v3 gm "
        "JOIN groups g ON g.conversation_id = gm.conversation_id "
        "WHERE gm.user_id IS NOT NULL AND gm.user_id != '' "
        "AND COALESCE(gm.user_db_id, (SELECT id FROM users WHERE username = gm.user_id)) IS NOT NULL "
        "ORDER BY gm.id ASC");

    run("CREATE TABLE conversation_drafts ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "owner_user_db_id INTEGER NOT NULL REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "conversation TEXT NOT NULL,"
        "conversation_db_id INTEGER NOT NULL REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "draft_text TEXT NOT NULL DEFAULT '',"
        "updated_at TEXT,"
        "UNIQUE(owner_user_id, conversation),"
        "UNIQUE(owner_user_id, conversation_db_id)"
        ")");
    run("INSERT OR IGNORE INTO conversation_drafts "
        "(id, owner_user_id, owner_user_db_id, conversation, conversation_db_id, draft_text, updated_at) "
        "SELECT id, owner_user_id, "
        "COALESCE(owner_user_db_id, (SELECT id FROM users WHERE username = conversation_drafts_legacy_v3.owner_user_id)), "
        "conversation, conversation_db_id, draft_text, COALESCE(updated_at, datetime('now')) "
        "FROM conversation_drafts_legacy_v3 "
        "WHERE conversation_db_id IS NOT NULL "
        "AND COALESCE(owner_user_db_id, (SELECT id FROM users WHERE username = conversation_drafts_legacy_v3.owner_user_id)) IS NOT NULL "
        "ORDER BY id ASC");

    run("CREATE TABLE conversation_keys ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL REFERENCES users(username) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "owner_user_db_id INTEGER NOT NULL REFERENCES users(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "room_id TEXT NOT NULL,"
        "conversation_db_id INTEGER REFERENCES conversations(id) ON UPDATE RESTRICT ON DELETE RESTRICT,"
        "session_key TEXT NOT NULL,"
        "updated_at TEXT,"
        "UNIQUE(owner_user_id, room_id),"
        "UNIQUE(owner_user_id, conversation_db_id)"
        ")");
    run("INSERT OR IGNORE INTO conversation_keys "
        "(id, owner_user_id, owner_user_db_id, room_id, conversation_db_id, session_key, updated_at) "
        "SELECT id, owner_user_id, "
        "COALESCE(owner_user_db_id, (SELECT id FROM users WHERE username = conversation_keys_legacy_v3.owner_user_id)), "
        "room_id, conversation_db_id, session_key, COALESCE(updated_at, datetime('now')) "
        "FROM conversation_keys_legacy_v3 "
        "WHERE COALESCE(owner_user_db_id, (SELECT id FROM users WHERE username = conversation_keys_legacy_v3.owner_user_id)) IS NOT NULL "
        "ORDER BY id ASC");

    run("DROP TABLE messages_legacy_v3");
    run("DROP TABLE conversation_drafts_legacy_v3");
    run("DROP TABLE conversation_keys_legacy_v3");
    run("DROP TABLE group_members_legacy_v3");
    run("DROP TABLE groups_legacy_v3");
    run("DROP TABLE conversations_legacy_v3");

    if (inTransaction) {
        if (ok && database.commit()) {
            ok = true;
        } else {
            database.rollback();
            qWarning() << "Database schema migration v4 rolled back.";
            if (errorMessage) {
                *errorMessage = QStringLiteral("Database migration v4 failed and was rolled back.");
            }
            ok = false;
        }
    }

    execSql(database, QStringLiteral("PRAGMA foreign_keys = ON"));

    QSqlQuery check(database);
    if (ok && check.exec(QStringLiteral("PRAGMA foreign_key_check")) && check.next()) {
        qWarning() << "Database migration v4 foreign key check reported a problem:"
                   << check.value(0).toString()
                   << check.value(1).toString()
                   << check.value(2).toString()
                   << check.value(3).toString();
        if (errorMessage) {
            *errorMessage = QStringLiteral("Database migration v4 failed foreign key validation.");
        }
        ok = false;
    }

    if (ok) {
        markSchemaVersion(database, 4);
    }

    return ok;
}

} // namespace

QString DatabaseManager::defaultDatabaseFilePath()
{
    QDir dir(QDir::currentPath() + "/data");
    if (!dir.exists()) {
        dir.mkpath(".");
    }

    return dir.filePath("pulseim_widgets.db");
}

QSqlDatabase DatabaseManager::openDatabase(const QString &connectionName, QString *errorMessage)
{
    QSqlDatabase database;
    if (QSqlDatabase::contains(connectionName)) {
        database = QSqlDatabase::database(connectionName);
    } else {
        database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    }

    database.setDatabaseName(defaultDatabaseFilePath());
    if (!database.open()) {
        if (errorMessage) {
            *errorMessage = database.lastError().text();
        }
        return database;
    }

    QSqlQuery pragmaQuery(database);
    pragmaQuery.exec("PRAGMA foreign_keys = ON");
    pragmaQuery.exec("PRAGMA journal_mode = WAL");
    pragmaQuery.exec("PRAGMA synchronous = NORMAL");
    pragmaQuery.exec("PRAGMA busy_timeout = 3000");

    return database;
}

bool DatabaseManager::ensureSchema(QSqlDatabase database, QString *errorMessage)
{
    if (!database.isOpen()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Database is not open.");
        }
        return false;
    }

    QSqlQuery query(database);
    query.exec(
        "CREATE TABLE IF NOT EXISTS messages ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL DEFAULT 'pulseim',"
        "conversation TEXT NOT NULL,"
        "sender TEXT NOT NULL,"
        "body TEXT NOT NULL,"
        "message_type TEXT NOT NULL DEFAULT 'text',"
        "file_name TEXT,"
        "file_path TEXT,"
        "time_text TEXT NOT NULL,"
        "local_id TEXT,"
        "message_id TEXT,"
        "sender_user_id TEXT,"
        "status TEXT NOT NULL DEFAULT 'success',"
        "is_outgoing INTEGER NOT NULL,"
        "created_at TEXT"
        ")");

    query.exec("ALTER TABLE messages ADD COLUMN owner_user_id TEXT NOT NULL DEFAULT 'pulseim'");
    query.exec("ALTER TABLE messages ADD COLUMN local_id TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN message_id TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN sender_user_id TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN status TEXT NOT NULL DEFAULT 'success'");
    query.exec("ALTER TABLE messages ADD COLUMN delivered_at TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN read_at TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN is_recalled INTEGER NOT NULL DEFAULT 0");
    query.exec("ALTER TABLE messages ADD COLUMN is_read INTEGER NOT NULL DEFAULT 0");
    query.exec("ALTER TABLE messages ADD COLUMN created_at TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN message_type TEXT NOT NULL DEFAULT 'text'");
    query.exec("ALTER TABLE messages ADD COLUMN file_name TEXT");
    query.exec("ALTER TABLE messages ADD COLUMN file_path TEXT");

    query.exec(
        "CREATE TABLE IF NOT EXISTS conversation_drafts ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL,"
        "conversation TEXT NOT NULL,"
        "draft_text TEXT NOT NULL DEFAULT '',"
        "updated_at TEXT,"
        "UNIQUE(owner_user_id, conversation)"
        ")");

    query.exec(
        "CREATE TABLE IF NOT EXISTS conversation_keys ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "owner_user_id TEXT NOT NULL,"
        "room_id TEXT NOT NULL,"
        "session_key TEXT NOT NULL,"
        "updated_at TEXT,"
        "UNIQUE(owner_user_id, room_id)"
        ")");

    query.exec(
        "CREATE TABLE IF NOT EXISTS users ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "username TEXT NOT NULL UNIQUE,"
        "display_name TEXT NOT NULL,"
        "password TEXT NOT NULL,"
        "password_hash TEXT,"
        "password_salt TEXT,"
        "created_at TEXT"
        ")");
    query.exec("ALTER TABLE users ADD COLUMN password_hash TEXT");
    query.exec("ALTER TABLE users ADD COLUMN password_salt TEXT");

    query.exec(
        "CREATE TABLE IF NOT EXISTS conversations ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "stable_key TEXT NOT NULL UNIQUE,"
        "type TEXT NOT NULL CHECK(type IN ('dm', 'group')),"
        "title TEXT,"
        "created_by_user_id TEXT,"
        "created_at TEXT,"
        "updated_at TEXT"
        ")");

    query.exec(
        "CREATE TABLE IF NOT EXISTS groups ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "conversation_id TEXT NOT NULL UNIQUE,"
        "group_name TEXT NOT NULL,"
        "created_by TEXT NOT NULL,"
        "created_at TEXT"
        ")");

    query.exec(
        "CREATE TABLE IF NOT EXISTS group_members ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "conversation_id TEXT NOT NULL,"
        "user_id TEXT NOT NULL,"
        "joined_at TEXT,"
        "UNIQUE(conversation_id, user_id)"
        ")");

    query.exec("ALTER TABLE messages ADD COLUMN conversation_db_id INTEGER");
    query.exec("ALTER TABLE conversation_drafts ADD COLUMN conversation_db_id INTEGER");
    query.exec("ALTER TABLE conversation_keys ADD COLUMN conversation_db_id INTEGER");
    query.exec("ALTER TABLE groups ADD COLUMN conversation_db_id INTEGER");
    query.exec("ALTER TABLE group_members ADD COLUMN group_id INTEGER");

    query.exec(
        "INSERT OR IGNORE INTO conversations "
        "(stable_key, type, title, created_by_user_id, created_at, updated_at) "
        "SELECT conversation_id, 'group', group_name, created_by, created_at, created_at "
        "FROM groups WHERE conversation_id IS NOT NULL AND conversation_id != ''");
    query.exec(
        "INSERT OR IGNORE INTO conversations "
        "(stable_key, type, title, created_at, updated_at) "
        "SELECT DISTINCT conversation, "
        "CASE WHEN conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
        "conversation, created_at, created_at "
        "FROM messages WHERE conversation IS NOT NULL AND conversation != ''");
    query.exec(
        "INSERT OR IGNORE INTO conversations "
        "(stable_key, type, title, updated_at) "
        "SELECT DISTINCT conversation, "
        "CASE WHEN conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
        "conversation, updated_at "
        "FROM conversation_drafts WHERE conversation IS NOT NULL AND conversation != ''");
    query.exec(
        "UPDATE messages SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = messages.conversation) "
        "WHERE conversation_db_id IS NULL");
    query.exec(
        "UPDATE conversation_drafts SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = conversation_drafts.conversation) "
        "WHERE conversation_db_id IS NULL");
    query.exec(
        "UPDATE conversation_keys SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = conversation_keys.room_id) "
        "WHERE conversation_db_id IS NULL AND room_id LIKE 'group:%'");
    query.exec(
        "UPDATE groups SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = groups.conversation_id) "
        "WHERE conversation_db_id IS NULL");
    query.exec(
        "UPDATE group_members SET group_id = "
        "(SELECT id FROM groups WHERE conversation_id = group_members.conversation_id) "
        "WHERE group_id IS NULL");

    if (!migrateToSchemaVersion2(database, errorMessage)) {
        return false;
    }
    if (!migrateToSchemaVersion3(database, errorMessage)) {
        return false;
    }
    if (!migrateToSchemaVersion4(database, errorMessage)) {
        return false;
    }

    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_owner_conversation_id "
        "ON messages(owner_user_id, conversation, id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_conversation_db_id "
        "ON messages(conversation_db_id, id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_owner_local_id "
        "ON messages(owner_user_id, local_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_owner_message_id "
        "ON messages(owner_user_id, message_id)");
    query.exec(
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_messages_unique_owner_local_id "
        "ON messages(owner_user_id, local_id) "
        "WHERE local_id IS NOT NULL AND local_id != ''");
    query.exec(
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_messages_unique_owner_message_id "
        "ON messages(owner_user_id, message_id) "
        "WHERE message_id IS NOT NULL AND message_id != ''");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_unread "
        "ON messages(owner_user_id, conversation, is_outgoing, is_read, is_recalled)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_unread_conversation_db "
        "ON messages(owner_user_id, conversation_db_id, is_outgoing, is_read, is_recalled)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_group_members_user "
        "ON group_members(user_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_group_members_conversation "
        "ON group_members(conversation_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_groups_conversation_db_id "
        "ON groups(conversation_db_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_group_members_group_id "
        "ON group_members(group_id)");
    query.exec(
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_group_members_group_id_user "
        "ON group_members(group_id, user_id) WHERE group_id IS NOT NULL");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_conversations_type_title "
        "ON conversations(type, title)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_drafts_conversation_db_id "
        "ON conversation_drafts(conversation_db_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_keys_conversation_db_id "
        "ON conversation_keys(conversation_db_id)");
    query.exec(
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_drafts_unique_owner_conversation_db "
        "ON conversation_drafts(owner_user_id, conversation_db_id) "
        "WHERE conversation_db_id IS NOT NULL");
    query.exec(
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_keys_unique_owner_conversation_db "
        "ON conversation_keys(owner_user_id, conversation_db_id) "
        "WHERE conversation_db_id IS NOT NULL");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_owner_user_db_id "
        "ON messages(owner_user_db_id, conversation_db_id, id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_messages_sender_user_db_id "
        "ON messages(sender_user_db_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_groups_created_by_user_db_id "
        "ON groups(created_by_user_db_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_group_members_user_db_id "
        "ON group_members(user_db_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_drafts_owner_user_db_id "
        "ON conversation_drafts(owner_user_db_id, conversation_db_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_keys_owner_user_db_id "
        "ON conversation_keys(owner_user_db_id, room_id)");
    query.exec(
        "CREATE INDEX IF NOT EXISTS idx_conversations_created_by_user_db_id "
        "ON conversations(created_by_user_db_id)");

    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_groups_created_by_insert "
        "BEFORE INSERT ON groups "
        "WHEN NEW.created_by IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.created_by) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group creator does not exist'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_groups_created_by_update "
        "BEFORE UPDATE OF created_by ON groups "
        "WHEN NEW.created_by IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.created_by) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group creator does not exist'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_group_members_insert "
        "BEFORE INSERT ON group_members "
        "WHEN NOT EXISTS (SELECT 1 FROM groups WHERE conversation_id = NEW.conversation_id) "
        "OR NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.user_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group member references missing group or user'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_group_members_update "
        "BEFORE UPDATE OF conversation_id, user_id ON group_members "
        "WHEN NOT EXISTS (SELECT 1 FROM groups WHERE conversation_id = NEW.conversation_id) "
        "OR NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.user_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group member references missing group or user'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_drafts_owner_insert "
        "BEFORE INSERT ON conversation_drafts "
        "WHEN NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.owner_user_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'draft owner does not exist'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_drafts_owner_update "
        "BEFORE UPDATE OF owner_user_id ON conversation_drafts "
        "WHEN NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.owner_user_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'draft owner does not exist'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_keys_owner_insert "
        "BEFORE INSERT ON conversation_keys "
        "WHEN NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.owner_user_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'conversation key owner does not exist'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_keys_owner_update "
        "BEFORE UPDATE OF owner_user_id ON conversation_keys "
        "WHEN NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.owner_user_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'conversation key owner does not exist'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_users_insert "
        "BEFORE INSERT ON messages "
        "WHEN NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.owner_user_id) "
        "OR (NEW.sender_user_id IS NOT NULL AND NEW.sender_user_id != '' "
        "AND NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.sender_user_id)) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message references missing user'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_users_update "
        "BEFORE UPDATE OF owner_user_id, sender_user_id ON messages "
        "WHEN NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.owner_user_id) "
        "OR (NEW.sender_user_id IS NOT NULL AND NEW.sender_user_id != '' "
        "AND NOT EXISTS (SELECT 1 FROM users WHERE username = NEW.sender_user_id)) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message references missing user'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_status_insert "
        "BEFORE INSERT ON messages "
        "WHEN NEW.status NOT IN "
        "('sending', 'success', 'sent', 'delivered', 'read', 'failed', 'recalled') "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message status is invalid'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_status_update "
        "BEFORE UPDATE OF status ON messages "
        "WHEN NEW.status NOT IN "
        "('sending', 'success', 'sent', 'delivered', 'read', 'failed', 'recalled') "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message status is invalid'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_type_insert "
        "BEFORE INSERT ON messages "
        "WHEN NEW.message_type NOT IN ('text', 'file', 'system') "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message type is invalid'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_type_update "
        "BEFORE UPDATE OF message_type ON messages "
        "WHEN NEW.message_type NOT IN ('text', 'file', 'system') "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message type is invalid'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_conversation_id_insert "
        "BEFORE INSERT ON messages "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.conversation) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message conversation id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_messages_conversation_id_update "
        "BEFORE UPDATE OF conversation_db_id, conversation ON messages "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.conversation) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'message conversation id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS protect_referenced_user_delete "
        "BEFORE DELETE ON users "
        "WHEN EXISTS (SELECT 1 FROM messages WHERE owner_user_id = OLD.username "
        "OR sender_user_id = OLD.username) "
        "OR EXISTS (SELECT 1 FROM groups WHERE created_by = OLD.username) "
        "OR EXISTS (SELECT 1 FROM group_members WHERE user_id = OLD.username) "
        "OR EXISTS (SELECT 1 FROM conversation_drafts WHERE owner_user_id = OLD.username) "
        "OR EXISTS (SELECT 1 FROM conversation_keys WHERE owner_user_id = OLD.username) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'user is still referenced'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS protect_referenced_conversation_delete "
        "BEFORE DELETE ON conversations "
        "WHEN EXISTS (SELECT 1 FROM messages WHERE conversation_db_id = OLD.id) "
        "OR EXISTS (SELECT 1 FROM conversation_drafts WHERE conversation_db_id = OLD.id) "
        "OR EXISTS (SELECT 1 FROM conversation_keys WHERE conversation_db_id = OLD.id) "
        "OR EXISTS (SELECT 1 FROM groups WHERE conversation_db_id = OLD.id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'conversation is still referenced'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_group_members_group_id_insert "
        "BEFORE INSERT ON group_members "
        "WHEN NEW.group_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM groups "
        "WHERE id = NEW.group_id AND conversation_id = NEW.conversation_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group member group_id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_group_members_group_id_update "
        "BEFORE UPDATE OF group_id, conversation_id ON group_members "
        "WHEN NEW.group_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM groups "
        "WHERE id = NEW.group_id AND conversation_id = NEW.conversation_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group member group_id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_groups_conversation_id_insert "
        "BEFORE INSERT ON groups "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.conversation_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group conversation id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_groups_conversation_id_update "
        "BEFORE UPDATE OF conversation_db_id, conversation_id ON groups "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.conversation_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'group conversation id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_drafts_conversation_id_insert "
        "BEFORE INSERT ON conversation_drafts "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.conversation) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'draft conversation id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_drafts_conversation_id_update "
        "BEFORE UPDATE OF conversation_db_id, conversation ON conversation_drafts "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.conversation) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'draft conversation id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_keys_conversation_id_insert "
        "BEFORE INSERT ON conversation_keys "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.room_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'conversation key id mismatch'); "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS validate_keys_conversation_id_update "
        "BEFORE UPDATE OF conversation_db_id, room_id ON conversation_keys "
        "WHEN NEW.conversation_db_id IS NOT NULL "
        "AND NOT EXISTS (SELECT 1 FROM conversations "
        "WHERE id = NEW.conversation_db_id AND stable_key = NEW.room_id) "
        "BEGIN "
        "SELECT RAISE(ABORT, 'conversation key id mismatch'); "
        "END");

    query.exec("DROP TRIGGER IF EXISTS sync_conversation_after_group_insert");
    query.exec("DROP TRIGGER IF EXISTS sync_conversation_after_group_update");

    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_conversation_db_id_after_insert "
        "AFTER INSERT ON groups "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, created_by_user_id, created_at, updated_at) "
        "VALUES (NEW.conversation_id, 'group', NEW.group_name, NEW.created_by, "
        "NEW.created_at, NEW.created_at) "
        "ON CONFLICT(stable_key) DO UPDATE SET "
        "type = 'group', title = excluded.title, "
        "created_by_user_id = excluded.created_by_user_id, "
        "updated_at = excluded.updated_at; "
        "UPDATE groups SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.conversation_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_conversation_db_id_after_update "
        "AFTER UPDATE OF conversation_id, group_name, created_by ON groups "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, created_by_user_id, created_at, updated_at) "
        "VALUES (NEW.conversation_id, 'group', NEW.group_name, NEW.created_by, "
        "NEW.created_at, COALESCE(NEW.created_at, datetime('now'))) "
        "ON CONFLICT(stable_key) DO UPDATE SET "
        "type = 'group', title = excluded.title, "
        "created_by_user_id = excluded.created_by_user_id, "
        "updated_at = excluded.updated_at; "
        "UPDATE groups SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.conversation_id) "
        "WHERE id = NEW.id; "
        "UPDATE group_members SET group_id = NEW.id "
        "WHERE conversation_id = NEW.conversation_id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS cleanup_group_members_after_group_delete "
        "AFTER DELETE ON groups "
        "BEGIN "
        "DELETE FROM group_members "
        "WHERE group_id = OLD.id OR conversation_id = OLD.conversation_id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_after_message_insert "
        "AFTER INSERT ON messages "
        "WHEN NEW.conversation IS NOT NULL AND NEW.conversation != '' "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, created_at, updated_at) "
        "VALUES (NEW.conversation, "
        "CASE WHEN NEW.conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
        "NEW.conversation, NEW.created_at, NEW.created_at) "
        "ON CONFLICT(stable_key) DO NOTHING; "
        "UPDATE messages SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.conversation) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_after_message_update "
        "AFTER UPDATE OF conversation ON messages "
        "WHEN NEW.conversation IS NOT NULL AND NEW.conversation != '' "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, updated_at) "
        "VALUES (NEW.conversation, "
        "CASE WHEN NEW.conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
        "NEW.conversation, datetime('now')) "
        "ON CONFLICT(stable_key) DO NOTHING; "
        "UPDATE messages SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.conversation) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_after_draft_insert "
        "AFTER INSERT ON conversation_drafts "
        "WHEN NEW.conversation IS NOT NULL AND NEW.conversation != '' "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, updated_at) "
        "VALUES (NEW.conversation, "
        "CASE WHEN NEW.conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
        "NEW.conversation, NEW.updated_at) "
        "ON CONFLICT(stable_key) DO NOTHING; "
        "UPDATE conversation_drafts SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.conversation) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_after_draft_update "
        "AFTER UPDATE OF conversation ON conversation_drafts "
        "WHEN NEW.conversation IS NOT NULL AND NEW.conversation != '' "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, updated_at) "
        "VALUES (NEW.conversation, "
        "CASE WHEN NEW.conversation LIKE 'group:%' THEN 'group' ELSE 'dm' END, "
        "NEW.conversation, COALESCE(NEW.updated_at, datetime('now'))) "
        "ON CONFLICT(stable_key) DO NOTHING; "
        "UPDATE conversation_drafts SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.conversation) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_after_group_key_insert "
        "AFTER INSERT ON conversation_keys "
        "WHEN NEW.room_id LIKE 'group:%' "
        "BEGIN "
        "INSERT INTO conversations "
        "(stable_key, type, title, updated_at) "
        "VALUES (NEW.room_id, 'group', NEW.room_id, NEW.updated_at) "
        "ON CONFLICT(stable_key) DO NOTHING; "
        "UPDATE conversation_keys SET conversation_db_id = "
        "(SELECT id FROM conversations WHERE stable_key = NEW.room_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_member_after_insert "
        "AFTER INSERT ON group_members "
        "WHEN NEW.conversation_id IS NOT NULL AND NEW.conversation_id != '' "
        "BEGIN "
        "UPDATE group_members SET group_id = "
        "(SELECT id FROM groups WHERE conversation_id = NEW.conversation_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_member_after_update "
        "AFTER UPDATE OF conversation_id ON group_members "
        "WHEN NEW.conversation_id IS NOT NULL AND NEW.conversation_id != '' "
        "BEGIN "
        "UPDATE group_members SET group_id = "
        "(SELECT id FROM groups WHERE conversation_id = NEW.conversation_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_message_user_db_ids_after_insert "
        "AFTER INSERT ON messages "
        "BEGIN "
        "UPDATE messages SET "
        "owner_user_db_id = (SELECT id FROM users WHERE username = NEW.owner_user_id), "
        "sender_user_db_id = (SELECT id FROM users WHERE username = NEW.sender_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_message_user_db_ids_after_update "
        "AFTER UPDATE OF owner_user_id, sender_user_id ON messages "
        "BEGIN "
        "UPDATE messages SET "
        "owner_user_db_id = (SELECT id FROM users WHERE username = NEW.owner_user_id), "
        "sender_user_db_id = (SELECT id FROM users WHERE username = NEW.sender_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_user_db_id_after_insert "
        "AFTER INSERT ON groups "
        "BEGIN "
        "UPDATE groups SET created_by_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.created_by) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_user_db_id_after_update "
        "AFTER UPDATE OF created_by ON groups "
        "BEGIN "
        "UPDATE groups SET created_by_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.created_by) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_member_user_db_id_after_insert "
        "AFTER INSERT ON group_members "
        "BEGIN "
        "UPDATE group_members SET user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_group_member_user_db_id_after_update "
        "AFTER UPDATE OF user_id ON group_members "
        "BEGIN "
        "UPDATE group_members SET user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_draft_user_db_id_after_insert "
        "AFTER INSERT ON conversation_drafts "
        "BEGIN "
        "UPDATE conversation_drafts SET owner_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_draft_user_db_id_after_update "
        "AFTER UPDATE OF owner_user_id ON conversation_drafts "
        "BEGIN "
        "UPDATE conversation_drafts SET owner_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_key_user_db_id_after_insert "
        "AFTER INSERT ON conversation_keys "
        "BEGIN "
        "UPDATE conversation_keys SET owner_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_key_user_db_id_after_update "
        "AFTER UPDATE OF owner_user_id ON conversation_keys "
        "BEGIN "
        "UPDATE conversation_keys SET owner_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.owner_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_created_by_db_id_after_insert "
        "AFTER INSERT ON conversations "
        "BEGIN "
        "UPDATE conversations SET created_by_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.created_by_user_id) "
        "WHERE id = NEW.id; "
        "END");
    query.exec(
        "CREATE TRIGGER IF NOT EXISTS sync_conversation_created_by_db_id_after_update "
        "AFTER UPDATE OF created_by_user_id ON conversations "
        "BEGIN "
        "UPDATE conversations SET created_by_user_db_id = "
        "(SELECT id FROM users WHERE username = NEW.created_by_user_id) "
        "WHERE id = NEW.id; "
        "END");

    return true;
}
