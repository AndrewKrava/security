#include "TpmKeyBackend.h"

#include "AppPaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <tss2/tss2_esys.h>
#include <tss2/tss2_tctildr.h>
#include <tss2/tss2_mu.h>
#ifdef HAVE_TSS2_RC
#include <tss2/tss2_rc.h>
#endif

#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/bn.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

namespace {

QString rcToString(TSS2_RC rc)
{
#ifdef HAVE_TSS2_RC
    return QString::fromLatin1(Tss2_RC_Decode(rc));
#else
    return QStringLiteral("0x") + QString::number(rc, 16);
#endif
}

QByteArray sha256(const QByteArray &message)
{
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int outLen = 0;
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    const bool ok = md
                    && EVP_DigestInit_ex(md, EVP_sha256(), nullptr) == 1
                    && EVP_DigestUpdate(md, message.constData(), message.size()) == 1
                    && EVP_DigestFinal_ex(md, out, &outLen) == 1;
    if (md)
        EVP_MD_CTX_free(md);
    if (!ok)
        return QByteArray();
    return QByteArray(reinterpret_cast<char *>(out), static_cast<int>(outLen));
}

// The storage primary key: a standard SRK-shaped RSA key. Because the template
// is fixed and it is created under the owner hierarchy, the TPM derives the same
// primary every time, so saved child keys reload after a restart.
TPM2B_PUBLIC primaryTemplate()
{
    TPM2B_PUBLIC t = {};
    t.publicArea.type = TPM2_ALG_RSA;
    t.publicArea.nameAlg = TPM2_ALG_SHA256;
    t.publicArea.objectAttributes =
        TPMA_OBJECT_FIXEDTPM | TPMA_OBJECT_FIXEDPARENT | TPMA_OBJECT_SENSITIVEDATAORIGIN
        | TPMA_OBJECT_USERWITHAUTH | TPMA_OBJECT_RESTRICTED | TPMA_OBJECT_DECRYPT
        | TPMA_OBJECT_NODA;
    t.publicArea.parameters.rsaDetail.symmetric.algorithm = TPM2_ALG_AES;
    t.publicArea.parameters.rsaDetail.symmetric.keyBits.aes = 128;
    t.publicArea.parameters.rsaDetail.symmetric.mode.aes = TPM2_ALG_CFB;
    t.publicArea.parameters.rsaDetail.scheme.scheme = TPM2_ALG_NULL;
    t.publicArea.parameters.rsaDetail.keyBits = 2048;
    t.publicArea.parameters.rsaDetail.exponent = 0;
    return t;
}

// The signing key: RSA-2048, scheme RSASSA (PKCS#1 v1.5) so a plain OpenSSL
// verify on the exported public key accepts the signature.
TPM2B_PUBLIC signTemplate()
{
    TPM2B_PUBLIC t = {};
    t.publicArea.type = TPM2_ALG_RSA;
    t.publicArea.nameAlg = TPM2_ALG_SHA256;
    t.publicArea.objectAttributes =
        TPMA_OBJECT_FIXEDTPM | TPMA_OBJECT_FIXEDPARENT | TPMA_OBJECT_SENSITIVEDATAORIGIN
        | TPMA_OBJECT_USERWITHAUTH | TPMA_OBJECT_SIGN_ENCRYPT | TPMA_OBJECT_NODA;
    t.publicArea.parameters.rsaDetail.symmetric.algorithm = TPM2_ALG_NULL;
    t.publicArea.parameters.rsaDetail.scheme.scheme = TPM2_ALG_RSASSA;
    t.publicArea.parameters.rsaDetail.scheme.details.rsassa.hashAlg = TPM2_ALG_SHA256;
    t.publicArea.parameters.rsaDetail.keyBits = 2048;
    t.publicArea.parameters.rsaDetail.exponent = 0;
    return t;
}

// Turn a TPM public area (RSA modulus + exponent) into a PEM public key that
// OpenSSL understands.
QString pubAreaToPem(const TPM2B_PUBLIC &pub)
{
    const TPM2B_PUBLIC_KEY_RSA &rsa = pub.publicArea.unique.rsa;
    uint32_t exp = pub.publicArea.parameters.rsaDetail.exponent;
    if (exp == 0)
        exp = 65537;

    QString pem;
    BIGNUM *n = BN_bin2bn(rsa.buffer, rsa.size, nullptr);
    BIGNUM *e = BN_new();
    RSA *rkey = RSA_new();
    EVP_PKEY *pkey = EVP_PKEY_new();
    BIO *bio = BIO_new(BIO_s_mem());

    if (n && e && rkey && pkey && bio && BN_set_word(e, exp) == 1
        && RSA_set0_key(rkey, n, e, nullptr) == 1) {
        n = nullptr; // owned by rkey now
        e = nullptr;
        if (EVP_PKEY_assign_RSA(pkey, rkey) == 1) {
            rkey = nullptr; // owned by pkey now
            if (PEM_write_bio_PUBKEY(bio, pkey) == 1) {
                char *data = nullptr;
                const long len = BIO_get_mem_data(bio, &data);
                pem = QString::fromLatin1(data, static_cast<int>(len));
            }
        }
    }

    if (bio) BIO_free(bio);
    if (pkey) EVP_PKEY_free(pkey);
    if (rkey) RSA_free(rkey);
    if (n) BN_free(n);
    if (e) BN_free(e);
    return pem;
}

bool writeBlob(const QString &path, const QByteArray &data, QString &err)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        err = QStringLiteral("cannot write ") + path;
        return false;
    }
    f.write(data);
    f.close();
    return true;
}

QByteArray readBlob(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray();
    const QByteArray data = f.readAll();
    f.close();
    return data;
}

} // namespace

TpmKeyBackend::TpmKeyBackend()
{
    // Use the real "no handle" value (the header cannot see the tss2 macro).
    m_primary = ESYS_TR_NONE;
    m_child = ESYS_TR_NONE;

    QString err;
    if (!ensureStoreDir(err).isEmpty()) {
        m_initError = err;
        return;
    }

    // Talk to the in-kernel resource manager, not the raw TPM. (Windows and
    // Android use their own backends, so this one is Linux/Unix only.)
    TSS2_RC rc = Tss2_TctiLdr_Initialize("device:/dev/tpmrm0", &m_tcti);
    if (rc != TSS2_RC_SUCCESS) {
        m_initError = QStringLiteral("open /dev/tpmrm0: ") + rcToString(rc);
        m_tcti = nullptr;
        return;
    }

    rc = Esys_Initialize(&m_ctx, m_tcti, nullptr);
    if (rc != TSS2_RC_SUCCESS) {
        m_initError = QStringLiteral("Esys_Initialize: ") + rcToString(rc);
        Tss2_TctiLdr_Finalize(&m_tcti);
        m_ctx = nullptr;
        m_tcti = nullptr;
        return;
    }

    // Prove we can actually use the owner hierarchy by making the primary now.
    const QString perr = ensurePrimary();
    if (!perr.isEmpty()) {
        m_initError = perr;
        Esys_Finalize(&m_ctx);
        Tss2_TctiLdr_Finalize(&m_tcti);
        m_ctx = nullptr;
        m_tcti = nullptr;
        return;
    }

    m_available = true;
}

TpmKeyBackend::~TpmKeyBackend()
{
    flushChild();
    flushPrimary();
    if (m_ctx)
        Esys_Finalize(&m_ctx);
    if (m_tcti)
        Tss2_TctiLdr_Finalize(&m_tcti);
}

QString TpmKeyBackend::name() const
{
    return QStringLiteral("TPM 2.0 (tss2 ESYS)");
}

QString TpmKeyBackend::ensureStoreDir(QString &err)
{
    // Keep the key blobs in the same folder the app runs from, next to the
    // simulated server store, so everything for the demo lives in one place.
    const QString base = appBaseDir();
    if (!QDir().mkpath(base)) {
        err = QStringLiteral("cannot create ") + base;
        return err;
    }
    m_baseDir = base;
    return QString();
}

QString TpmKeyBackend::pubBlobPath() const  { return m_baseDir + QStringLiteral("/device_key.pub"); }
QString TpmKeyBackend::privBlobPath() const { return m_baseDir + QStringLiteral("/device_key.priv"); }

void TpmKeyBackend::flushPrimary()
{
    if (m_ctx && m_primary != ESYS_TR_NONE) {
        Esys_FlushContext(m_ctx, m_primary);
        m_primary = ESYS_TR_NONE;
    }
}

void TpmKeyBackend::flushChild()
{
    if (m_ctx && m_child != ESYS_TR_NONE) {
        Esys_FlushContext(m_ctx, m_child);
        m_child = ESYS_TR_NONE;
    }
}

QString TpmKeyBackend::ensurePrimary()
{
    if (m_primary != ESYS_TR_NONE)
        return QString();

    TPM2B_SENSITIVE_CREATE inSensitive = {};
    TPM2B_PUBLIC inPublic = primaryTemplate();
    TPM2B_DATA outsideInfo = {};
    TPML_PCR_SELECTION creationPCR = {};

    ESYS_TR handle = ESYS_TR_NONE;
    TSS2_RC rc = Esys_CreatePrimary(m_ctx, ESYS_TR_RH_OWNER,
                                    ESYS_TR_PASSWORD, ESYS_TR_NONE, ESYS_TR_NONE,
                                    &inSensitive, &inPublic, &outsideInfo, &creationPCR,
                                    &handle, nullptr, nullptr, nullptr, nullptr);
    if (rc != TSS2_RC_SUCCESS)
        return QStringLiteral("Esys_CreatePrimary (owner): ") + rcToString(rc);

    m_primary = handle;
    return QString();
}

QString TpmKeyBackend::makeChild()
{
    const QString perr = ensurePrimary();
    if (!perr.isEmpty())
        return perr;
    flushChild();

    TPM2B_SENSITIVE_CREATE inSensitive = {};
    TPM2B_PUBLIC inPublic = signTemplate();
    TPM2B_DATA outsideInfo = {};
    TPML_PCR_SELECTION creationPCR = {};

    log("info", QStringLiteral("TPM: asking the chip to create a signing key inside itself..."));
    TPM2B_PRIVATE *outPrivate = nullptr;
    TPM2B_PUBLIC *outPublic = nullptr;
    TSS2_RC rc = Esys_Create(m_ctx, m_primary,
                             ESYS_TR_PASSWORD, ESYS_TR_NONE, ESYS_TR_NONE,
                             &inSensitive, &inPublic, &outsideInfo, &creationPCR,
                             &outPrivate, &outPublic, nullptr, nullptr, nullptr);
    if (rc != TSS2_RC_SUCCESS)
        return QStringLiteral("Esys_Create: ") + rcToString(rc);
    log("ok", QStringLiteral("TPM: key pair created. The PRIVATE key stays inside the TPM."));

    // Marshal and save the wrapped blobs so the key survives a restart.
    QByteArray pubBlob(sizeof(TPM2B_PUBLIC), 0);
    QByteArray privBlob(sizeof(TPM2B_PRIVATE), 0);
    size_t pubOff = 0, privOff = 0;
    TSS2_RC mr1 = Tss2_MU_TPM2B_PUBLIC_Marshal(outPublic,
                      reinterpret_cast<uint8_t *>(pubBlob.data()), pubBlob.size(), &pubOff);
    TSS2_RC mr2 = Tss2_MU_TPM2B_PRIVATE_Marshal(outPrivate,
                      reinterpret_cast<uint8_t *>(privBlob.data()), privBlob.size(), &privOff);

    QString err;
    bool saved = (mr1 == TSS2_RC_SUCCESS && mr2 == TSS2_RC_SUCCESS);
    if (saved) {
        pubBlob.resize(static_cast<int>(pubOff));
        privBlob.resize(static_cast<int>(privOff));
        saved = writeBlob(pubBlobPath(), pubBlob, err) && writeBlob(privBlobPath(), privBlob, err);
    }

    // Load it so it is ready to sign.
    log("info", QStringLiteral("TPM: loading the signing key into the chip..."));
    ESYS_TR handle = ESYS_TR_NONE;
    rc = Esys_Load(m_ctx, m_primary, ESYS_TR_PASSWORD, ESYS_TR_NONE, ESYS_TR_NONE,
                   outPrivate, outPublic, &handle);
    if (rc == TSS2_RC_SUCCESS) {
        m_child = handle;
        m_hasKey = true;
        log("info", QStringLiteral("TPM: reading only the PUBLIC key out of the chip..."));
        m_publicKeyPem = pubAreaToPem(*outPublic);
        if (!m_publicKeyPem.isEmpty())
            log("ok", QStringLiteral("TPM: public key exported (safe to share)."));
    }

    Esys_Free(outPrivate);
    Esys_Free(outPublic);

    if (rc != TSS2_RC_SUCCESS)
        return QStringLiteral("Esys_Load: ") + rcToString(rc);
    if (!saved)
        return err.isEmpty() ? QStringLiteral("could not save the key blob") : err;
    return QString();
}

QString TpmKeyBackend::loadChild()
{
    const QString perr = ensurePrimary();
    if (!perr.isEmpty())
        return perr;

    const QByteArray pubBlob = readBlob(pubBlobPath());
    const QByteArray privBlob = readBlob(privBlobPath());
    if (pubBlob.isEmpty() || privBlob.isEmpty())
        return QStringLiteral("no saved key");

    TPM2B_PUBLIC pub = {};
    TPM2B_PRIVATE priv = {};
    size_t off = 0;
    if (Tss2_MU_TPM2B_PUBLIC_Unmarshal(reinterpret_cast<const uint8_t *>(pubBlob.constData()),
                                       pubBlob.size(), &off, &pub) != TSS2_RC_SUCCESS)
        return QStringLiteral("bad saved public blob");
    off = 0;
    if (Tss2_MU_TPM2B_PRIVATE_Unmarshal(reinterpret_cast<const uint8_t *>(privBlob.constData()),
                                        privBlob.size(), &off, &priv) != TSS2_RC_SUCCESS)
        return QStringLiteral("bad saved private blob");

    flushChild();
    ESYS_TR handle = ESYS_TR_NONE;
    TSS2_RC rc = Esys_Load(m_ctx, m_primary, ESYS_TR_PASSWORD, ESYS_TR_NONE, ESYS_TR_NONE,
                           &priv, &pub, &handle);
    if (rc != TSS2_RC_SUCCESS)
        return QStringLiteral("Esys_Load: ") + rcToString(rc);

    m_child = handle;
    m_hasKey = true;
    m_publicKeyPem = pubAreaToPem(pub);
    return QString();
}

QString TpmKeyBackend::createKey()
{
    if (!m_available || !m_ctx)
        return QStringLiteral("TPM not available");
    m_hasKey = false;
    m_publicKeyPem.clear();
    return makeChild();
}

QString TpmKeyBackend::ensureKey()
{
    // Load only. This never creates a key. A new key is made solely by an
    // explicit call to createKey (the Register button). Startup validation
    // uses this, so it must not silently re-key the device.
    if (!m_available || !m_ctx)
        return QStringLiteral("TPM not available");

    if (m_child != ESYS_TR_NONE && m_hasKey)
        return QString(); // already loaded this run

    if (!QFileInfo::exists(pubBlobPath()) || !QFileInfo::exists(privBlobPath()))
        return QStringLiteral("no device key on this machine");

    log("info", QStringLiteral("TPM: device key found on disk (wrapped by this TPM) — loading it..."));
    const QString err = loadChild();
    if (!err.isEmpty()) {
        // The saved pair does not load (wrong TPM, cleared TPM, or the .pub and
        // .priv files do not belong together). Report it; do NOT make a new key.
        log("fail", QStringLiteral("TPM: saved device key will not load: ") + err);
        return err;
    }
    log("ok", QStringLiteral("TPM: device key loaded; public key ready."));
    return QString();
}

QString TpmKeyBackend::sign(const QByteArray &message, QByteArray &signature)
{
    if (!m_available || !m_ctx)
        return QStringLiteral("TPM not available");
    if (m_child == ESYS_TR_NONE || !m_hasKey)
        return QStringLiteral("no key");

    log("info", QStringLiteral("TPM: hashing the data (SHA-256) to a 32-byte digest..."));
    const QByteArray digestBytes = sha256(message);
    if (digestBytes.isEmpty())
        return QStringLiteral("hashing failed");

    TPM2B_DIGEST digest = {};
    digest.size = static_cast<UINT16>(digestBytes.size());
    memcpy(digest.buffer, digestBytes.constData(), digestBytes.size());

    TPMT_SIG_SCHEME scheme = {};
    scheme.scheme = TPM2_ALG_RSASSA;
    scheme.details.rsassa.hashAlg = TPM2_ALG_SHA256;

    TPMT_TK_HASHCHECK validation = {};
    validation.tag = TPM2_ST_HASHCHECK;
    validation.hierarchy = TPM2_RH_NULL;

    log("info", QStringLiteral("TPM: asking the TPM to sign the digest with the private key..."));
    TPMT_SIGNATURE *sig = nullptr;
    TSS2_RC rc = Esys_Sign(m_ctx, m_child, ESYS_TR_PASSWORD, ESYS_TR_NONE, ESYS_TR_NONE,
                           &digest, &scheme, &validation, &sig);
    if (rc != TSS2_RC_SUCCESS)
        return QStringLiteral("Esys_Sign: ") + rcToString(rc);

    const TPM2B_PUBLIC_KEY_RSA &s = sig->signature.rsassa.sig;
    signature = QByteArray(reinterpret_cast<const char *>(s.buffer), s.size);
    Esys_Free(sig);

    log("ok", QStringLiteral("TPM: signature produced by the chip."));
    return QString();
}

int TpmKeyBackend::verify(const QByteArray &message, const QByteArray &signature, QString &errorText)
{
    if (m_publicKeyPem.isEmpty()) {
        errorText = QStringLiteral("no key");
        return -1;
    }

    // Verify with the exported public key via OpenSSL — the same check a server
    // would run. The TPM signs RSASSA (PKCS#1 v1.5), which OpenSSL verifies.
    const QByteArray pem = m_publicKeyPem.toUtf8();
    BIO *bio = BIO_new_mem_buf(pem.constData(), pem.size());
    EVP_PKEY *pk = bio ? PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr) : nullptr;
    if (bio)
        BIO_free(bio);
    if (!pk) {
        errorText = QStringLiteral("bad public key");
        return -1;
    }

    EVP_MD_CTX *md = EVP_MD_CTX_new();
    const bool init = md
                      && EVP_DigestVerifyInit(md, nullptr, EVP_sha256(), nullptr, pk) == 1
                      && EVP_DigestVerifyUpdate(md, message.constData(), message.size()) == 1;
    int rc = -1;
    if (init)
        rc = EVP_DigestVerifyFinal(md, reinterpret_cast<const unsigned char *>(signature.constData()),
                                   signature.size());
    if (md)
        EVP_MD_CTX_free(md);
    EVP_PKEY_free(pk);

    if (rc == 1)
        return 1;
    if (rc == 0)
        return 0;
    errorText = QStringLiteral("verify error");
    return -1;
}

void TpmKeyBackend::destroyKey()
{
    flushChild();
    m_hasKey = false;
    m_publicKeyPem.clear();
    QFile::remove(pubBlobPath());
    QFile::remove(privBlobPath());
}
