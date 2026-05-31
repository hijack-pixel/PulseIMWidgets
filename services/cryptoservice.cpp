#include "cryptoservice.h"

#include <argon2.h>
#include <QByteArray>
#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QStringList>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <cwchar>
#endif

namespace {

QString randomSalt()
{
    QByteArray salt;
    salt.reserve(32);
    for (int index = 0; index < 4; ++index) {
        salt.append(QByteArray::number(QRandomGenerator::global()->generate64(), 16));
    }
    return QString::fromLatin1(salt);
}

QByteArray pbkdf2HmacSha256(const QByteArray &password,
                           const QByteArray &salt,
                           int iterations,
                           int derivedKeyLength)
{
    if (iterations <= 0 || derivedKeyLength <= 0) {
        return QByteArray();
    }

    constexpr int kSha256BlockSize = 32;
    const int blockCount = (derivedKeyLength + kSha256BlockSize - 1) / kSha256BlockSize;
    QByteArray derivedKey;
    derivedKey.reserve(blockCount * kSha256BlockSize);

    auto hmacSha256 = [](const QByteArray &key, const QByteArray &message) {
        QByteArray normalizedKey = key;
        constexpr int kBlockSize = 64;
        if (normalizedKey.size() > kBlockSize) {
            normalizedKey = QCryptographicHash::hash(normalizedKey, QCryptographicHash::Sha256);
        }
        normalizedKey = normalizedKey.leftJustified(kBlockSize, '\0', true);

        QByteArray innerPad(kBlockSize, char(0x36));
        QByteArray outerPad(kBlockSize, char(0x5c));
        for (int index = 0; index < kBlockSize; ++index) {
            innerPad[index] = innerPad.at(index) ^ normalizedKey.at(index);
            outerPad[index] = outerPad.at(index) ^ normalizedKey.at(index);
        }

        const QByteArray innerHash =
            QCryptographicHash::hash(innerPad + message, QCryptographicHash::Sha256);
        return QCryptographicHash::hash(outerPad + innerHash, QCryptographicHash::Sha256);
    };

    for (int blockIndex = 1; blockIndex <= blockCount; ++blockIndex) {
        QByteArray saltBlock = salt;
        saltBlock.append(char((blockIndex >> 24) & 0xff));
        saltBlock.append(char((blockIndex >> 16) & 0xff));
        saltBlock.append(char((blockIndex >> 8) & 0xff));
        saltBlock.append(char(blockIndex & 0xff));

        QByteArray u = hmacSha256(password, saltBlock);
        QByteArray t = u;
        for (int iteration = 1; iteration < iterations; ++iteration) {
            u = hmacSha256(password, u);
            for (int byteIndex = 0; byteIndex < t.size(); ++byteIndex) {
                t[byteIndex] = t.at(byteIndex) ^ u.at(byteIndex);
            }
        }
        derivedKey.append(t);
    }

    derivedKey.truncate(derivedKeyLength);
    return derivedKey;
}

QString legacyKeyHexForMaterial(const QString &keyMaterial)
{
    const QByteArray input = (keyMaterial.trimmed() + QStringLiteral("|PulseIM")).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex());
}

QByteArray aeadKeyBytesForMaterial(const QString &keyMaterial)
{
    return QCryptographicHash::hash((keyMaterial.trimmed() + QStringLiteral("|PulseIM|AEAD")).toUtf8(),
                                    QCryptographicHash::Sha256);
}

QByteArray randomBytes(int size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    for (int index = 0; index < size; ++index) {
        bytes[index] = static_cast<char>(QRandomGenerator::global()->generate() & 0xff);
    }
    return bytes;
}

#ifdef Q_OS_WIN
bool aes256GcmEncrypt(const QByteArray &key,
                      const QByteArray &plainText,
                      QByteArray *nonceOut,
                      QByteArray *cipherTextOut,
                      QByteArray *tagOut)
{
    if (key.size() != 32 || !nonceOut || !cipherTextOut || !tagOut) {
        return false;
    }

    BCRYPT_ALG_HANDLE algorithmHandle = nullptr;
    BCRYPT_KEY_HANDLE keyHandle = nullptr;
    QByteArray keyObject;
    QByteArray nonce = randomBytes(12);
    QByteArray cipherText(plainText.size(), Qt::Uninitialized);
    QByteArray tag(16, Qt::Uninitialized);

    const auto cleanup = [&]() {
        if (keyHandle) {
            BCryptDestroyKey(keyHandle);
        }
        if (algorithmHandle) {
            BCryptCloseAlgorithmProvider(algorithmHandle, 0);
        }
    };

    NTSTATUS status = BCryptOpenAlgorithmProvider(&algorithmHandle, BCRYPT_AES_ALGORITHM, nullptr, 0);
    if (status < 0) {
        cleanup();
        return false;
    }

    const ULONG chainingModeSize =
        static_cast<ULONG>((std::wcslen(BCRYPT_CHAIN_MODE_GCM) + 1) * sizeof(wchar_t));
    status = BCryptSetProperty(algorithmHandle,
                               BCRYPT_CHAINING_MODE,
                               reinterpret_cast<PUCHAR>(const_cast<wchar_t *>(BCRYPT_CHAIN_MODE_GCM)),
                               chainingModeSize,
                               0);
    if (status < 0) {
        cleanup();
        return false;
    }

    DWORD keyObjectSize = 0;
    DWORD bytesCopied = 0;
    status = BCryptGetProperty(algorithmHandle,
                               BCRYPT_OBJECT_LENGTH,
                               reinterpret_cast<PUCHAR>(&keyObjectSize),
                               sizeof(keyObjectSize),
                               &bytesCopied,
                               0);
    if (status < 0 || keyObjectSize == 0) {
        cleanup();
        return false;
    }

    keyObject.resize(static_cast<int>(keyObjectSize));
    status = BCryptGenerateSymmetricKey(algorithmHandle,
                                        &keyHandle,
                                        reinterpret_cast<PUCHAR>(keyObject.data()),
                                        keyObjectSize,
                                        reinterpret_cast<PUCHAR>(const_cast<char *>(key.constData())),
                                        static_cast<ULONG>(key.size()),
                                        0);
    if (status < 0) {
        cleanup();
        return false;
    }

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    authInfo.pbNonce = reinterpret_cast<PUCHAR>(nonce.data());
    authInfo.cbNonce = static_cast<ULONG>(nonce.size());
    authInfo.pbTag = reinterpret_cast<PUCHAR>(tag.data());
    authInfo.cbTag = static_cast<ULONG>(tag.size());

    ULONG resultSize = 0;
    status = BCryptEncrypt(keyHandle,
                           reinterpret_cast<PUCHAR>(const_cast<char *>(plainText.constData())),
                           static_cast<ULONG>(plainText.size()),
                           &authInfo,
                           nullptr,
                           0,
                           reinterpret_cast<PUCHAR>(cipherText.data()),
                           static_cast<ULONG>(cipherText.size()),
                           &resultSize,
                           0);
    if (status < 0) {
        cleanup();
        return false;
    }

    cipherText.resize(static_cast<int>(resultSize));
    *nonceOut = nonce;
    *cipherTextOut = cipherText;
    *tagOut = tag;
    cleanup();
    return true;
}

bool aes256GcmDecrypt(const QByteArray &key,
                      const QByteArray &nonce,
                      const QByteArray &cipherText,
                      const QByteArray &tag,
                      QByteArray *plainTextOut)
{
    if (key.size() != 32 || nonce.isEmpty() || tag.isEmpty() || !plainTextOut) {
        return false;
    }

    BCRYPT_ALG_HANDLE algorithmHandle = nullptr;
    BCRYPT_KEY_HANDLE keyHandle = nullptr;
    QByteArray keyObject;
    QByteArray plainText(cipherText.size(), Qt::Uninitialized);

    const auto cleanup = [&]() {
        if (keyHandle) {
            BCryptDestroyKey(keyHandle);
        }
        if (algorithmHandle) {
            BCryptCloseAlgorithmProvider(algorithmHandle, 0);
        }
    };

    NTSTATUS status = BCryptOpenAlgorithmProvider(&algorithmHandle, BCRYPT_AES_ALGORITHM, nullptr, 0);
    if (status < 0) {
        cleanup();
        return false;
    }

    const ULONG chainingModeSize =
        static_cast<ULONG>((std::wcslen(BCRYPT_CHAIN_MODE_GCM) + 1) * sizeof(wchar_t));
    status = BCryptSetProperty(algorithmHandle,
                               BCRYPT_CHAINING_MODE,
                               reinterpret_cast<PUCHAR>(const_cast<wchar_t *>(BCRYPT_CHAIN_MODE_GCM)),
                               chainingModeSize,
                               0);
    if (status < 0) {
        cleanup();
        return false;
    }

    DWORD keyObjectSize = 0;
    DWORD bytesCopied = 0;
    status = BCryptGetProperty(algorithmHandle,
                               BCRYPT_OBJECT_LENGTH,
                               reinterpret_cast<PUCHAR>(&keyObjectSize),
                               sizeof(keyObjectSize),
                               &bytesCopied,
                               0);
    if (status < 0 || keyObjectSize == 0) {
        cleanup();
        return false;
    }

    keyObject.resize(static_cast<int>(keyObjectSize));
    status = BCryptGenerateSymmetricKey(algorithmHandle,
                                        &keyHandle,
                                        reinterpret_cast<PUCHAR>(keyObject.data()),
                                        keyObjectSize,
                                        reinterpret_cast<PUCHAR>(const_cast<char *>(key.constData())),
                                        static_cast<ULONG>(key.size()),
                                        0);
    if (status < 0) {
        cleanup();
        return false;
    }

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    authInfo.pbNonce = reinterpret_cast<PUCHAR>(const_cast<char *>(nonce.constData()));
    authInfo.cbNonce = static_cast<ULONG>(nonce.size());
    authInfo.pbTag = reinterpret_cast<PUCHAR>(const_cast<char *>(tag.constData()));
    authInfo.cbTag = static_cast<ULONG>(tag.size());

    ULONG resultSize = 0;
    status = BCryptDecrypt(keyHandle,
                           reinterpret_cast<PUCHAR>(const_cast<char *>(cipherText.constData())),
                           static_cast<ULONG>(cipherText.size()),
                           &authInfo,
                           nullptr,
                           0,
                           reinterpret_cast<PUCHAR>(plainText.data()),
                           static_cast<ULONG>(plainText.size()),
                           &resultSize,
                           0);
    if (status < 0) {
        cleanup();
        return false;
    }

    plainText.resize(static_cast<int>(resultSize));
    *plainTextOut = plainText;
    cleanup();
    return true;
}
#endif

} // namespace

QString CryptoService::randomSessionKey()
{
    QByteArray bytes(32, Qt::Uninitialized);
    auto *generator = QRandomGenerator::global();
    for (int index = 0; index < bytes.size(); ++index) {
        bytes[index] = static_cast<char>(generator->bounded(256));
    }
    return QString::fromLatin1(bytes.toHex());
}

QString CryptoService::passwordHashFor(const QString &password, const QString &salt)
{
    const QByteArray input = (salt + QStringLiteral(":") + password).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex());
}

QString CryptoService::passwordHashStringFor(const QString &password)
{
    constexpr uint32_t kArgon2TimeCost = 3;
    constexpr uint32_t kArgon2MemoryCostKiB = 65536;
    constexpr uint32_t kArgon2Parallelism = 1;
    constexpr size_t kArgon2SaltLength = 16;
    constexpr size_t kArgon2HashLength = 32;

    const QByteArray saltBytes =
        QByteArray::fromHex(randomSalt().toLatin1()).left(kArgon2SaltLength);
    const QByteArray passwordBytes = password.toUtf8();
    const size_t encodedLength = argon2_encodedlen(kArgon2TimeCost,
                                                   kArgon2MemoryCostKiB,
                                                   kArgon2Parallelism,
                                                   kArgon2SaltLength,
                                                   kArgon2HashLength,
                                                   Argon2_id);
    QByteArray encodedHash(static_cast<int>(encodedLength), '\0');
    const int result = argon2id_hash_encoded(kArgon2TimeCost,
                                             kArgon2MemoryCostKiB,
                                             kArgon2Parallelism,
                                             passwordBytes.constData(),
                                             static_cast<size_t>(passwordBytes.size()),
                                             saltBytes.constData(),
                                             kArgon2SaltLength,
                                             kArgon2HashLength,
                                             encodedHash.data(),
                                             encodedLength);
    if (result != ARGON2_OK) {
        return QString();
    }

    if (!encodedHash.isEmpty() && encodedHash.endsWith('\0')) {
        encodedHash.chop(1);
    }
    return QString::fromLatin1(encodedHash);
}

bool CryptoService::verifyPasswordHashString(const QString &password, const QString &storedHash)
{
    if (storedHash.startsWith(QStringLiteral("$argon2id$"))) {
        const QByteArray passwordBytes = password.toUtf8();
        return argon2id_verify(storedHash.toUtf8().constData(),
                               passwordBytes.constData(),
                               static_cast<size_t>(passwordBytes.size())) == ARGON2_OK;
    }

    if (!storedHash.startsWith(QStringLiteral("$pbkdf2-sha256$"))) {
        return false;
    }

    const QStringList parts = storedHash.split('$');
    if (parts.size() != 5) {
        return false;
    }

    const QString parameters = parts.at(2);
    const QStringList parameterParts = parameters.split(',');
    int iterations = 0;
    int derivedKeyLength = 0;
    for (const QString &parameter : parameterParts) {
        if (parameter.startsWith(QStringLiteral("i="))) {
            iterations = parameter.mid(2).toInt();
        } else if (parameter.startsWith(QStringLiteral("l="))) {
            derivedKeyLength = parameter.mid(2).toInt();
        }
    }

    if (iterations <= 0 || derivedKeyLength <= 0) {
        return false;
    }

    const QByteArray salt = QByteArray::fromBase64(parts.at(3).toLatin1(),
                                                   QByteArray::Base64UrlEncoding);
    const QByteArray expectedHash = QByteArray::fromBase64(parts.at(4).toLatin1(),
                                                           QByteArray::Base64UrlEncoding);
    if (salt.isEmpty() || expectedHash.isEmpty()) {
        return false;
    }

    const QByteArray actualHash =
        pbkdf2HmacSha256(password.toUtf8(), salt, iterations, derivedKeyLength);
    return actualHash == expectedHash;
}

QString CryptoService::encryptLegacyText(const QString &keyMaterial, const QString &plainText)
{
    if (plainText.isEmpty() || keyMaterial.trimmed().isEmpty()) {
        return plainText;
    }

    const QByteArray key = QByteArray::fromHex(legacyKeyHexForMaterial(keyMaterial).toLatin1());
    const QByteArray input = plainText.toUtf8();
    QByteArray output;
    output.resize(input.size());
    for (int index = 0; index < input.size(); ++index) {
        output[index] = input.at(index) ^ key.at(index % key.size());
    }
    return QStringLiteral("cipher:%1").arg(QString::fromLatin1(
        output.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
}

QString CryptoService::decryptLegacyText(const QString &keyMaterial, const QString &cipherText)
{
    if (!cipherText.startsWith(QStringLiteral("cipher:"))) {
        return cipherText;
    }

    const QString encoded = cipherText.mid(QStringLiteral("cipher:").size());
    const QByteArray key = QByteArray::fromHex(legacyKeyHexForMaterial(keyMaterial).toLatin1());
    const QByteArray input =
        QByteArray::fromBase64(encoded.toLatin1(), QByteArray::Base64UrlEncoding);
    if (key.isEmpty() || input.isEmpty()) {
        return cipherText;
    }

    QByteArray output;
    output.resize(input.size());
    for (int index = 0; index < input.size(); ++index) {
        output[index] = input.at(index) ^ key.at(index % key.size());
    }
    return QString::fromUtf8(output);
}

QString CryptoService::encryptAeadText(const QString &keyMaterial, const QString &plainText)
{
    if (plainText.isEmpty() || keyMaterial.trimmed().isEmpty()) {
        return plainText;
    }

#ifdef Q_OS_WIN
    QByteArray nonce;
    QByteArray cipherText;
    QByteArray tag;
    const QByteArray key = aeadKeyBytesForMaterial(keyMaterial);
    if (aes256GcmEncrypt(key, plainText.toUtf8(), &nonce, &cipherText, &tag)) {
        const auto encode = [](const QByteArray &bytes) {
            return QString::fromLatin1(
                bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        };
        return QStringLiteral("aead1:%1:%2:%3").arg(encode(nonce), encode(tag), encode(cipherText));
    }
#endif

    return encryptLegacyText(keyMaterial, plainText);
}

QString CryptoService::decryptAeadText(const QString &keyMaterial, const QString &cipherText)
{
    if (!cipherText.startsWith(QStringLiteral("aead1:"))) {
        return cipherText;
    }

    const QStringList parts = cipherText.split(':');
    if (parts.size() != 4) {
        return cipherText;
    }

#ifdef Q_OS_WIN
    const QByteArray key = aeadKeyBytesForMaterial(keyMaterial);
    const QByteArray nonce =
        QByteArray::fromBase64(parts.at(1).toLatin1(), QByteArray::Base64UrlEncoding);
    const QByteArray tag =
        QByteArray::fromBase64(parts.at(2).toLatin1(), QByteArray::Base64UrlEncoding);
    const QByteArray encryptedBytes =
        QByteArray::fromBase64(parts.at(3).toLatin1(), QByteArray::Base64UrlEncoding);
    QByteArray plainText;
    if (aes256GcmDecrypt(key, nonce, encryptedBytes, tag, &plainText)) {
        return QString::fromUtf8(plainText);
    }
#endif

    return cipherText;
}

bool CryptoService::looksLikeReadablePlainText(const QString &text)
{
    if (text.isEmpty()) {
        return true;
    }

    for (const QChar character : text) {
        if (character == QChar::ReplacementCharacter) {
            return false;
        }

        if (character.isNull()) {
            return false;
        }

        if (character.isPrint() || character.isSpace()) {
            continue;
        }

        if (character == QChar::fromLatin1('\n') || character == QChar::fromLatin1('\r') ||
            character == QChar::fromLatin1('\t')) {
            continue;
        }

        return false;
    }

    return true;
}
