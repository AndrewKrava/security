#pragma once

#include "IKeyBackend.h"

// Android device signing key, backed by the Android Keystore. Android has no
// TPM; instead the OS provides a hardware-backed key store (TEE, or the
// StrongBox secure element on newer devices). The private key is generated
// inside that secure hardware, is non-exportable, and is referenced by an
// alias, so there are no blob files to manage.
//
// The real crypto is done in a small Java helper (KeySignDemoKeystore.java)
// that this class calls through JNI. This file is compiled only on Android
// (see CMakeLists.txt). Verifying is done with OpenSSL against the exported
// public key, exactly like the other backends.
class AndroidKeystoreBackend : public IKeyBackend
{
public:
    AndroidKeystoreBackend();
    ~AndroidKeystoreBackend() override = default;

    bool available() const override { return m_available; }
    QString initError() const override { return m_initError; }
    QString storeLocation() const override { return m_store; }

    QString name() const override;
    bool hasKey() const override { return m_hasKey; }
    QString publicKeyPem() const override { return m_publicKeyPem; }

    QString createKey() override;
    QString ensureKey() override;
    QString sign(const QByteArray &message, QByteArray &signature) override;
    int verify(const QByteArray &message, const QByteArray &signature, QString &errorText) override;
    void destroyKey() override;

private:
    QString loadPublicPem();   // fetch the alias's public key as PEM from Java

    bool m_available = false;
    bool m_hasKey = false;
    QString m_initError;
    QString m_publicKeyPem;
    QString m_store;
};
