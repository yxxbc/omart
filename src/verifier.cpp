#include "verifier.h"

#include <QCryptographicHash>
#include <sodium.h>

namespace Verifier {

bool init()
{
    static bool done = false;
    static bool ok = false;
    if (!done) {
        ok = sodium_init() >= 0;
        done = true;
    }
    return ok;
}

bool ed25519(const QByteArray &message, const QByteArray &signature, const QByteArray &publicKey)
{
    if (!init())
        return false;
    if (signature.size() != crypto_sign_BYTES || publicKey.size() != crypto_sign_PUBLICKEYBYTES)
        return false;
    return crypto_sign_verify_detached(reinterpret_cast<const unsigned char *>(signature.constData()),
                                       reinterpret_cast<const unsigned char *>(message.constData()),
                                       static_cast<unsigned long long>(message.size()),
                                       reinterpret_cast<const unsigned char *>(publicKey.constData()))
        == 0;
}

QByteArray fromBase64(const QString &text)
{
    return QByteArray::fromBase64(text.trimmed().toUtf8());
}

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString fingerprint(const QByteArray &publicKey)
{
    return sha256Hex(publicKey).left(16);
}

} // namespace Verifier
