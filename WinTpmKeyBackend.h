#pragma once

#include "IKeyBackend.h"

// Windows device signing key, backed by the TPM through CNG and the
// Microsoft Platform Crypto Provider. The private key is created inside the TPM
// and is non-exportable; Windows persists it in its own key store under a name,
// so there are no blob files to manage. Reaching the TPM needs nothing extra
// installed: ncrypt is part of the Windows SDK.
//
// This file is compiled only on Windows (see CMakeLists.txt). The clear private
// key never leaves the chip; copying the app to another PC gives no usable key,
// which is the copy protection.
class WinTpmKeyBackend : public IKeyBackend
{
public:
    WinTpmKeyBackend();
    ~WinTpmKeyBackend() override;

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
    QString openKey();                 // open the persisted key by name (load only)
    QString exportPublicPem();         // read the public key out as PEM
    void closeKey();

    // NCRYPT_PROV_HANDLE / NCRYPT_KEY_HANDLE are ULONG_PTR; keep the header free
    // of <ncrypt.h> by storing them as void*.
    void *m_prov = nullptr;            // provider handle
    void *m_key = nullptr;             // key handle (0 until opened/created)
    bool m_available = false;
    bool m_hasKey = false;
    QString m_initError;
    QString m_publicKeyPem;
    QString m_store;
};
