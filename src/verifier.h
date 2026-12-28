#pragma once

#include <QByteArray>
#include <QString>

// Ed25519 verification of the registry data plane (libsodium).
namespace Verifier {

bool init();

// message: exact file bytes, signature: 64 raw bytes, publicKey: 32 raw bytes.
bool ed25519(const QByteArray &message, const QByteArray &signature, const QByteArray &publicKey);

QByteArray fromBase64(const QString &text);
QString sha256Hex(const QByteArray &data);
// Short, human-comparable id of a public key (first 16 hex chars of its sha256).
QString fingerprint(const QByteArray &publicKey);

} // namespace Verifier
