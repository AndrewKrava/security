#include "AndroidKeystoreBackend.h"

#include <QJniEnvironment>
#include <QJniObject>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

// The Java helper that talks to the Android Keystore. Its source lives in
// android/src/net/roboneers/keysigndemo/KeySignDemoKeystore.java and must be in
// the app's Android package (QT_ANDROID_PACKAGE_SOURCE_DIR).
static const char *kClass = "net/roboneers/keysigndemo/KeySignDemoKeystore";

// The alias Android stores the device key under.
static const QString kAlias = QStringLiteral("KeySignDemo.device");

namespace {

QJniObject jstr(const QString &s) { return QJniObject::fromString(s); }

bool callBool(const char *method, const QString &arg)
{
    return QJniObject::callStaticMethod<jboolean>(
        kClass, method, "(Ljava/lang/String;)Z", jstr(arg).object<jstring>());
}

QString callString(const char *method, const QString &arg)
{
    QJniObject r = QJniObject::callStaticObjectMethod(
        kClass, method, "(Ljava/lang/String;)Ljava/lang/String;", jstr(arg).object<jstring>());
    return r.isValid() ? r.toString() : QString();
}

} // namespace

AndroidKeystoreBackend::AndroidKeystoreBackend()
{
    m_store = QStringLiteral("Android Keystore / ") + kAlias;

    // available(): opens the keystore in Java; false if the class is missing or
    // the keystore cannot be loaded.
    const bool ok = QJniObject::callStaticMethod<jboolean>(kClass, "available", "()Z");
    if (!ok) {
        m_initError = QStringLiteral("Android Keystore not available on this device");
        return;
    }
    m_available = true;
}

QString AndroidKeystoreBackend::name() const
{
    return QStringLiteral("Hardware key (Android Keystore)");
}

QString AndroidKeystoreBackend::loadPublicPem()
{
    m_publicKeyPem = callString("publicKeyPem", kAlias);
    if (m_publicKeyPem.isEmpty())
        return QStringLiteral("could not read the public key");
    return QString();
}

QString AndroidKeystoreBackend::createKey()
{
    if (!m_available)
        return QStringLiteral("keystore not available");

    log("info", QStringLiteral("Keystore: asking the secure hardware to create a signing key..."));
    if (!callBool("createKey", kAlias))
        return QStringLiteral("key generation failed");
    log("ok", QStringLiteral("Keystore: key pair created. The PRIVATE key stays in secure hardware."));

    m_hasKey = true;
    const QString perr = loadPublicPem();
    if (!perr.isEmpty())
        return perr;
    log("ok", QStringLiteral("Keystore: public key exported (safe to share)."));
    return QString();
}

QString AndroidKeystoreBackend::ensureKey()
{
    // Load only. Never creates a key.
    if (!m_available)
        return QStringLiteral("keystore not available");
    if (m_hasKey && !m_publicKeyPem.isEmpty())
        return QString();

    log("info", QStringLiteral("Keystore: looking for the saved device key..."));
    if (!callBool("hasKey", kAlias))
        return QStringLiteral("no device key on this device");

    m_hasKey = true;
    const QString perr = loadPublicPem();
    if (perr.isEmpty())
        log("ok", QStringLiteral("Keystore: device key found; public key ready."));
    else
        log("fail", QStringLiteral("Keystore: ") + perr);
    return perr;
}

QString AndroidKeystoreBackend::sign(const QByteArray &message, QByteArray &signature)
{
    if (!m_available)
        return QStringLiteral("keystore not available");
    if (!m_hasKey)
        return QStringLiteral("no key");

    // Java signs with "SHA256withRSA" (hash + PKCS#1 v1.5 in one call), so pass
    // the raw message, not a digest. OpenSSL verify with SHA-256 matches this.
    QJniEnvironment env;
    jbyteArray in = env->NewByteArray(message.size());
    env->SetByteArrayRegion(in, 0, message.size(),
                            reinterpret_cast<const jbyte *>(message.constData()));

    log("info", QStringLiteral("Keystore: asking the secure hardware to sign the data..."));
    QJniObject out = QJniObject::callStaticObjectMethod(
        kClass, "sign", "(Ljava/lang/String;[B)[B",
        jstr(kAlias).object<jstring>(), in);
    env->DeleteLocalRef(in);

    if (!out.isValid())
        return QStringLiteral("signing failed");

    jbyteArray arr = out.object<jbyteArray>();
    const jsize n = env->GetArrayLength(arr);
    signature.resize(n);
    env->GetByteArrayRegion(arr, 0, n, reinterpret_cast<jbyte *>(signature.data()));

    log("ok", QStringLiteral("Keystore: signature produced by the secure hardware."));
    return QString();
}

int AndroidKeystoreBackend::verify(const QByteArray &message, const QByteArray &signature, QString &errorText)
{
    // Same OpenSSL check as the other backends, against the exported public key.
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

void AndroidKeystoreBackend::destroyKey()
{
    callBool("deleteKey", kAlias);
    m_hasKey = false;
    m_publicKeyPem.clear();
}
