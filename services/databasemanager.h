#ifndef DATABASEMANAGER_H
#define DATABASEMANAGER_H

#include <QSqlDatabase>
#include <QString>

class DatabaseManager
{
public:
    static QString defaultDatabaseFilePath();
    static QSqlDatabase openDatabase(const QString &connectionName, QString *errorMessage = nullptr);
    static bool ensureSchema(QSqlDatabase database, QString *errorMessage = nullptr);
};

#endif // DATABASEMANAGER_H
