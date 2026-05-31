#pragma once

#include <QString>

class FileService
{
public:
    static QString uploadsDirectoryPath();

    static QString encryptFileName(const QString &keyMaterial, const QString &fileName);
    static QString decryptFileName(const QString &keyMaterial, const QString &storedFileName);

    static bool encryptFile(const QString &keyMaterial,
                            const QString &sourcePath,
                            const QString &targetPath);
    static bool decryptFile(const QString &keyMaterial,
                            const QString &encryptedPath,
                            QString *openedPath);
    static void cleanupTemporaryFiles();
};
