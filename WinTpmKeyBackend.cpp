#include "WinTpmKeyBackend.h"

#include <windows.h>
#include <ncrypt.h>
#include <bcrypt.h>

#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/bn.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

// The name Windows stores the device key under, inside the Platform Crypto
// Provider. The same name is reopened on every launch.
static const wchar_t *kKeyName = L"KeySignDemo.device";

namespace {

QString statusHex(SECURITY_STATUS s)
{
    return QStringLiteral("0x") + QString::number(static_cast<quint32>(s), 16);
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

// Build a PEM public key from a raw RSA modulus + exponent (same final step the
// Linux backend uses, just fed from the CNG blob layout instead of the TPM one).
QString rsaPem(const QByteArray &modulus, const QByteArray &exponent)
{
    QString pem;
    BIGNUM *n = BN_bin2bn(reinterpret_cast<const unsigned char *>(modulus.constData()), modulus.size(), nullptr);
    BIGNUM *e = BN_bin2bn(reinterpret_cast<const unsigned char *>(exponent.constData()), exponent.size(), nullptr);
    RSA *rkey = RSA_new();
    EVP_PKEY *pkey = EVP_PKEY_new();
    BIO *bio = BIO_new(BIO_s_mem());

    if (n && e && rkey && pkey && bio && RSA_set0_key(rkey, n, e, nullptr) == 1) {
        n = nullptr; e = nullptr; // owned by rkey
        if (EVP_PKEY_assign_RSA(pkey, rkey) == 1) {
            rkey = nullptr; // owned by pkey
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

} // namespace

WinTpmKeyBackend::WinTpmKeyBackend()
{
    m_store = QStringLiteral("Platform Crypto Provider / KeySignDemo.device");

    NCRYPT_PROV_HANDLE prov = 0;
    // The Platform Crypto Provider routes keys to the TPM.
    SECURITY_STATUS st = NCryptOpenStorageProvider(&prov, MS_PLATFORM_CRYPTO_PROVIDER, 0);
    if (st != ERROR_SUCCESS) {
        m_initError = QStringLiteral("no TPM provider: ") + statusHex(st)
                      + QStringLiteral(" (is the TPM on and the Windows TPM service running?)");
        return;
    }
    m_prov = reinterpret_cast<void *>(prov);
    m_available = true;
}

WinTpmKeyBackend::~WinTpmKeyBackend()
{
    closeKey();
    if (m_prov)
        NCryptFreeObject(reinterpret_cast<NCRYPT_PROV_HANDLE>(m_prov));
}

QString WinTpmKeyBackend::name() const
{
    return QStringLiteral("TPM 2.0 (Windows CNG)");
}

void WinTpmKeyBackend::closeKey()
{
    if (m_key) {
        NCryptFreeObject(reinterpret_cast<NCRYPT_KEY_HANDLE>(m_key));
        m_key = nullptr;
    }
}

QString WinTpmKeyBackend::createKey()
{
    if (!m_available)
        return QStringLiteral("TPM not available");

    const auto prov = reinterpret_cast<NCRYPT_PROV_HANDLE>(m_prov);

    // Start clean: if our named key already exists, delete it first.
    closeKey();
    NCRYPT_KEY_HANDLE old = 0;
    if (NCryptOpenKey(prov, &old, kKeyName, 0, 0) == ERROR_SUCCESS)
        NCryptDeleteKey(old, 0); // also frees the handle

    log("info", QStringLiteral("CNG: asking the TPM to create a signing key inside itself..."));
    NCRYPT_KEY_HANDLE key = 0;
    SECURITY_STATUS st = NCryptCreatePersistedKey(prov, &key, BCRYPT_RSA_ALGORITHM, kKeyName, 0, 0);
    if (st != ERROR_SUCCESS)
        return QStringLiteral("NCryptCreatePersistedKey: ") + statusHex(st);

    DWORD bits = 2048;
    NCryptSetProperty(key, NCRYPT_LENGTH_PROPERTY, reinterpret_cast<PBYTE>(&bits), sizeof(bits), 0);
    // Note: NCRYPT_ALLOW_EXPORT is deliberately NOT set, so the private key can
    // never leave the TPM.

    st = NCryptFinalizeKey(key, 0);
    if (st != ERROR_SUCCESS) {
        NCryptFreeObject(key);
        return QStringLiteral("NCryptFinalizeKey: ") + statusHex(st);
    }
    log("ok", QStringLiteral("CNG: key pair created. The PRIVATE key stays inside the TPM."));

    m_key = reinterpret_cast<void *>(key);
    m_hasKey = true;
    const QString perr = exportPublicPem();
    if (!perr.isEmpty())
        return perr;
    log("ok", QStringLiteral("CNG: public key exported (safe to share)."));
    return QString();
}

QString WinTpmKeyBackend::openKey()
{
    const auto prov = reinterpret_cast<NCRYPT_PROV_HANDLE>(m_prov);
    NCRYPT_KEY_HANDLE key = 0;
    SECURITY_STATUS st = NCryptOpenKey(prov, &key, kKeyName, 0, 0);
    if (st != ERROR_SUCCESS)
        return QStringLiteral("no device key on this machine");
    m_key = reinterpret_cast<void *>(key);
    m_hasKey = true;
    return exportPublicPem();
}

QString WinTpmKeyBackend::ensureKey()
{
    // Load only. Never creates a key (createKey is the one place that does).
    if (!m_available)
        return QStringLiteral("TPM not available");
    if (m_key)
        return QString(); // already open this run

    log("info", QStringLiteral("CNG: opening the saved device key from the TPM store..."));
    const QString err = openKey();
    if (err.isEmpty())
        log("ok", QStringLiteral("CNG: device key opened; public key ready."));
    else
        log("fail", QStringLiteral("CNG: ") + err);
    return err;
}

QString WinTpmKeyBackend::exportPublicPem()
{
    const auto key = reinterpret_cast<NCRYPT_KEY_HANDLE>(m_key);

    DWORD cb = 0;
    SECURITY_STATUS st = NCryptExportKey(key, 0, BCRYPT_RSAPUBLIC_BLOB, nullptr, nullptr, 0, &cb, 0);
    if (st != ERROR_SUCCESS || cb < sizeof(BCRYPT_RSAKEY_BLOB))
        return QStringLiteral("NCryptExportKey (size): ") + statusHex(st);

    QByteArray blob(static_cast<int>(cb), 0);
    st = NCryptExportKey(key, 0, BCRYPT_RSAPUBLIC_BLOB, nullptr,
                         reinterpret_cast<PBYTE>(blob.data()), cb, &cb, 0);
    if (st != ERROR_SUCCESS)
        return QStringLiteral("NCryptExportKey: ") + statusHex(st);

    // Layout: BCRYPT_RSAKEY_BLOB header, then PublicExponent, then Modulus.
    const auto *hdr = reinterpret_cast<const BCRYPT_RSAKEY_BLOB *>(blob.constData());
    const int headerSize = static_cast<int>(sizeof(BCRYPT_RSAKEY_BLOB));
    const int expSize = static_cast<int>(hdr->cbPublicExp);
    const int modSize = static_cast<int>(hdr->cbModulus);
    if (headerSize + expSize + modSize > blob.size())
        return QStringLiteral("bad public key blob");

    const QByteArray exponent = blob.mid(headerSize, expSize);
    const QByteArray modulus  = blob.mid(headerSize + expSize, modSize);

    log("info", QStringLiteral("CNG: reading only the PUBLIC key out of the chip..."));
    m_publicKeyPem = rsaPem(modulus, exponent);
    if (m_publicKeyPem.isEmpty())
        return QStringLiteral("could not build the public PEM");
    return QString();
}

QString WinTpmKeyBackend::sign(const QByteArray &message, QByteArray &signature)
{
    if (!m_available)
        return QStringLiteral("TPM not available");
    if (!m_key)
        return QStringLiteral("no key");

    log("info", QStringLiteral("CNG: hashing the data (SHA-256) to a 32-byte digest..."));
    const QByteArray digest = sha256(message);
    if (digest.isEmpty())
        return QStringLiteral("hashing failed");

    BCRYPT_PKCS1_PADDING_INFO pad = {};
    pad.pszAlgId = BCRYPT_SHA256_ALGORITHM;

    const auto key = reinterpret_cast<NCRYPT_KEY_HANDLE>(m_key);

    log("info", QStringLiteral("CNG: asking the TPM to sign the digest with the private key..."));
    DWORD cb = 0;
    SECURITY_STATUS st = NCryptSignHash(key, &pad,
                                        reinterpret_cast<PBYTE>(const_cast<char *>(digest.constData())),
                                        digest.size(), nullptr, 0, &cb, NCRYPT_PAD_PKCS1_FLAG);
    if (st != ERROR_SUCCESS)
        return QStringLiteral("NCryptSignHash (size): ") + statusHex(st);

    signature.resize(static_cast<int>(cb));
    st = NCryptSignHash(key, &pad,
                        reinterpret_cast<PBYTE>(const_cast<char *>(digest.constData())),
                        digest.size(),
                        reinterpret_cast<PBYTE>(signature.data()), cb, &cb, NCRYPT_PAD_PKCS1_FLAG);
    if (st != ERROR_SUCCESS)
        return QStringLiteral("NCryptSignHash: ") + statusHex(st);
    signature.resize(static_cast<int>(cb));

    log("ok", QStringLiteral("CNG: signature produced by the chip."));
    return QString();
}

int WinTpmKeyBackend::verify(const QByteArray &message, const QByteArray &signature, QString &errorText)
{
    // Same check a server would run: verify with the exported public key via
    // OpenSSL. CNG signs PKCS#1 v1.5, which OpenSSL verifies.
    if (m_publicKeyPem.isEmpty()) {
        errorText = QStringLiteral("no key");
        return -1;
    }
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

    if (rc == 1) return 1;
    if (rc == 0) return 0;
    errorText = QStringLiteral("verify error");
    return -1;
}

void WinTpmKeyBackend::destroyKey()
{
    if (m_key) {
        NCryptDeleteKey(reinterpret_cast<NCRYPT_KEY_HANDLE>(m_key), 0); // frees the handle too
        m_key = nullptr;
    }
    m_hasKey = false;
    m_publicKeyPem.clear();
}
