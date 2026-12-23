#pragma once

#include "IKeyBackend.h"

#include <cstdint>

// Opaque tss2 types, kept out of the header (tags match the tss2 headers so the
// typedefs do not clash when this header is included alongside them).
typedef struct ESYS_CONTEXT ESYS_CONTEXT;
typedef struct TSS2_TCTI_OPAQUE_CONTEXT_BLOB TSS2_TCTI_CONTEXT;

// Hardware signing key stored in the TPM, driven through the tss2 Enhanced
// System API (ESYS). The private key is created inside the TPM and never leaves
// it in the clear.
//
// We deliberately do NOT use FAPI here: FAPI insists on "provisioning" the TPM,
// which tries to take over the lockout hierarchy. On a laptop whose TPM is
// already owned by the operating system (disk encryption), that lockout
// hierarchy has a password we do not know, so FAPI provisioning fails. ESYS
// needs no provisioning: it creates a key under the owner hierarchy, which here
// has an empty password.
//
// Device key design: a primary key is recreated from the owner hierarchy each
// run. It is deterministic, so the same TPM always derives the same primary.
// The signing key is a child of that primary; its wrapped private blob is saved
// to disk. The blob can only be loaded by the primary of this one TPM, so
// copying it to another machine is useless — that is the copy protection.
class TpmKeyBackend : public IKeyBackend
{
public:
    TpmKeyBackend();
    ~TpmKeyBackend() override;

    bool available() const override { return m_available; }
    QString initError() const override { return m_initError; }
    QString storeLocation() const override { return m_baseDir; }

    QString name() const override;
    bool hasKey() const override { return m_hasKey; }
    QString publicKeyPem() const override { return m_publicKeyPem; }

    QString createKey() override;
    QString ensureKey() override;
    QString sign(const QByteArray &message, QByteArray &signature) override;
    int verify(const QByteArray &message, const QByteArray &signature, QString &errorText) override;
    void destroyKey() override;

private:
    QString ensureStoreDir(QString &err);  // pick the folder for the key blobs
    QString ensurePrimary();               // recreate the deterministic owner primary
    QString makeChild();                   // create a fresh signing child + save blobs
    QString loadChild();                   // load the signing child from saved blobs
    void flushChild();
    void flushPrimary();
    QString pubBlobPath() const;
    QString privBlobPath() const;

    ESYS_CONTEXT *m_ctx = nullptr;
    TSS2_TCTI_CONTEXT *m_tcti = nullptr;
    // Reset to the real ESYS_TR_NONE in the constructor (the tss2 macro is only
    // visible in the .cpp). This placeholder just avoids an uninitialised read.
    uint32_t m_primary = 0;
    uint32_t m_child = 0;
    bool m_available = false;
    bool m_hasKey = false;
    QString m_initError;
    QString m_publicKeyPem;
    QString m_baseDir;
};
