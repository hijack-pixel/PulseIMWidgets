#pragma once

#include <QString>

class CryptoService
{
public:
    static QString randomSessionKey();

    static QString passwordHashFor(const QString &password, const QString &salt);
    static QString passwordHashStringFor(const QString &password);
    static bool verifyPasswordHashString(const QString &password, const QString &storedHash);

    static QString encryptLegacyText(const QString &keyMaterial, const QString &plainText);
    static QString decryptLegacyText(const QString &keyMaterial, const QString &cipherText);

    static QString encryptAeadText(const QString &keyMaterial, const QString &plainText);
    static QString decryptAeadText(const QString &keyMaterial, const QString &cipherText);

    static bool looksLikeReadablePlainText(const QString &text);
};
