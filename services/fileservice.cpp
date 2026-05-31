#include "fileservice.h"

#include "cryptoservice.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryFile>

QString FileService::uploadsDirectoryPath()
{
    return QDir(QDir::currentPath()).filePath(QStringLiteral("data/uploads"));
}

QString FileService::encryptFileName(const QString &keyMaterial, const QString &fileName)
{
    if (fileName.isEmpty()) {
        return QString();
    }

    return CryptoService::encryptAeadText(keyMaterial, fileName);
}

QString FileService::decryptFileName(const QString &keyMaterial, const QString &storedFileName)
{
    if (!storedFileName.startsWith(QStringLiteral("aead1:"))) {
        return storedFileName;
    }

    const QString plainFileName =
        CryptoService::decryptAeadText(keyMaterial, storedFileName);
    return CryptoService::looksLikeReadablePlainText(plainFileName) ? plainFileName
                                                                    : storedFileName;
}

bool FileService::encryptFile(const QString &keyMaterial,
                              const QString &sourcePath,
                              const QString &targetPath)
{
    QFile sourceFile(sourcePath);
    if (!sourceFile.open(QIODevice::ReadOnly)) {
        return false;
    }

    const QByteArray plainBytes = sourceFile.readAll();
    const QString encodedPayload =
        CryptoService::encryptAeadText(keyMaterial, QString::fromLatin1(plainBytes.toBase64()));
    if (!encodedPayload.startsWith(QStringLiteral("aead1:"))) {
        return false;
    }

    QFile targetFile(targetPath);
    if (!targetFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }

    return targetFile.write(encodedPayload.toUtf8()) == encodedPayload.toUtf8().size();
}

bool FileService::decryptFile(const QString &keyMaterial,
                              const QString &encryptedPath,
                              QString *openedPath)
{
    if (!openedPath) {
        return false;
    }

    QFile encryptedFile(encryptedPath);
    if (!encryptedFile.open(QIODevice::ReadOnly)) {
        return false;
    }

    const QString encryptedPayload = QString::fromUtf8(encryptedFile.readAll());
    const QString plainPayload =
        CryptoService::decryptAeadText(keyMaterial, encryptedPayload);
    if (!CryptoService::looksLikeReadablePlainText(plainPayload)) {
        return false;
    }

    const QByteArray plainBytes = QByteArray::fromBase64(plainPayload.toLatin1());
    if (plainBytes.isEmpty() && !plainPayload.isEmpty()) {
        return false;
    }

    QFileInfo encryptedInfo(encryptedPath);
    const QString temporaryTemplate =
        QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
            .filePath(QStringLiteral("pulseim_open_XXXXXX_%1")
                          .arg(encryptedInfo.completeBaseName().remove(QStringLiteral(".bin"))));
    QTemporaryFile temporaryFile(temporaryTemplate);
    temporaryFile.setAutoRemove(false);
    if (!temporaryFile.open()) {
        return false;
    }

    if (temporaryFile.write(plainBytes) != plainBytes.size()) {
        return false;
    }

    temporaryFile.flush();
    *openedPath = temporaryFile.fileName();
    return true;
}

void FileService::cleanupTemporaryFiles()
{
    QDir tempDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation));
    const QStringList temporaryFiles =
        tempDir.entryList(QStringList() << QStringLiteral("pulseim_open_*"), QDir::Files);

    for (const QString &fileName : temporaryFiles) {
        tempDir.remove(fileName);
    }
}
