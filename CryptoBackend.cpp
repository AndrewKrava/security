#include "CryptoBackend.h"

#include "AppPaths.h"
#include "IKeyBackend.h"

// One backend per operating system, each using that system's native hardware
// key store. Only the one for the current platform is compiled (CMakeLists.txt).
#if defined(Q_OS_WIN)
#  include "WinTpmKeyBackend.h"
#elif defined(Q_OS_ANDROID)
#  include "AndroidKeystoreBackend.h"
#else
#  include "TpmKeyBackend.h"
#endif

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>

#include <cstdio>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

// Mirror every app-log line to the terminal too, so problems are visible when
// the app is started from a shell (the GUI log panel is not always open).
static void mirrorToTerminal(const QString &level, const QString &text)
{
    const QByteArray line = (QStringLiteral("[") + level + QStringLiteral("] ") + text + QStringLiteral("\n")).toLocal8Bit();
    std::fputs(line.constData(), stderr);
    std::fflush(stderr);
}

CryptoBackend::CryptoBackend(QObject *parent)
    : QObject(parent)
{
    // Hardware key store only. If it is not reachable, the app has no backend
    // and refuses to work. The concrete backend is chosen per operating system.
#if defined(Q_OS_WIN)
    auto hw = std::make_unique<WinTpmKeyBackend>();
#elif defined(Q_OS_ANDROID)
    auto hw = std::make_unique<AndroidKeystoreBackend>();
#else
    auto hw = std::make_unique<TpmKeyBackend>();
#endif

    if (hw->available()) {
        m_startupLog.append({ QStringLiteral("ok"),
                              QStringLiteral("Secure hardware ready. The private key lives inside it.") });
        m_startupLog.append({ QStringLiteral("info"),
                              QStringLiteral("Key store: ") + hw->storeLocation() });
        m_backend = std::move(hw);
        m_startupLog.append({ QStringLiteral("info"),
                              QStringLiteral("Active backend: ") + m_backend->name() });
        m_backend->setLogger([this](const QString &level, const QString &text) {
            mirrorToTerminal(level, text);
            emit logMessage(level, text);
        });
    } else {
        m_readyError = hw->initError();
        m_startupLog.append({ QStringLiteral("fail"),
                              QStringLiteral("No secure hardware access: ") + m_readyError });
#if defined(Q_OS_WIN)
        m_startupLog.append({ QStringLiteral("fail"),
                              QStringLiteral("This app needs the TPM. Check that it is on in the "
                                             "firmware and the Windows TPM service is running.") });
#elif defined(Q_OS_ANDROID)
        m_startupLog.append({ QStringLiteral("fail"),
                              QStringLiteral("This app needs the device's secure key store.") });
#else
        m_startupLog.append({ QStringLiteral("fail"),
                              QStringLiteral("This app needs the TPM. Run ./setup-tpm-access.sh, "
                                             "then log out and in.") });
#endif
    }
}

bool CryptoBackend::ready() const
{
    return m_backend != nullptr;
}

CryptoBackend::~CryptoBackend() = default;

QString CryptoBackend::backendName() const
{
    return m_backend ? m_backend->name() : QStringLiteral("No TPM access");
}

bool CryptoBackend::hasKey() const
{
    return m_backend && m_backend->hasKey();
}

QString CryptoBackend::publicKeyPem() const
{
    return m_backend ? m_backend->publicKeyPem() : QString();
}

QString CryptoBackend::signatureHex() const
{
    return QString::fromLatin1(m_signature.toHex());
}

void CryptoBackend::setKeyState(const QString &s)
{
    if (m_keyState != s) {
        m_keyState = s;
        emit stateChanged();
    }
}

void CryptoBackend::setSignState(const QString &s)
{
    if (m_signState != s) {
        m_signState = s;
        emit stateChanged();
    }
}

void CryptoBackend::setVerifyState(const QString &s)
{
    if (m_verifyState != s) {
        m_verifyState = s;
        emit stateChanged();
    }
}

void CryptoBackend::emitStartupLog()
{
    for (const auto &entry : m_startupLog) {
        mirrorToTerminal(entry.first, entry.second);
        emit logMessage(entry.first, entry.second);
    }
}

void CryptoBackend::createKey()
{
    if (!m_backend) { emit logMessage(QStringLiteral("fail"), QStringLiteral("No TPM. Cannot create a key.")); return; }
    emit logMessage(QStringLiteral("info"), QStringLiteral("Creating a key pair on: ") + backendName());
    setKeyState(QStringLiteral("busy"));

    m_signature.clear();
    m_signedMessage.clear();
    emit signatureChanged();
    setSignState(QStringLiteral("idle"));
    setVerifyState(QStringLiteral("idle"));

    const QString err = m_backend->createKey();
    if (!err.isEmpty()) {
        setKeyState(QStringLiteral("fail"));
        emit keyChanged();
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Key creation failed: ") + err);
        return;
    }

    setKeyState(QStringLiteral("ok"));
    emit keyChanged();
    emit logMessage(QStringLiteral("ok"),
                    QStringLiteral("Key pair ready. Private key kept inside, public key exported."));
}

void CryptoBackend::sign(const QString &message)
{
    if (!m_backend) { emit logMessage(QStringLiteral("fail"), QStringLiteral("No TPM. Cannot sign.")); return; }
    if (!m_backend->hasKey()) {
        emit logMessage(QStringLiteral("warn"), QStringLiteral("No key yet. Create a key pair first."));
        return;
    }

    const QByteArray data = message.toUtf8();
    emit logMessage(QStringLiteral("info"),
                    QStringLiteral("Signing %1 byte(s) with SHA-256...").arg(data.size()));
    setSignState(QStringLiteral("busy"));

    QByteArray sig;
    const QString err = m_backend->sign(data, sig);
    if (!err.isEmpty()) {
        setSignState(QStringLiteral("fail"));
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Signing failed: ") + err);
        return;
    }

    m_signature = sig;
    m_signedMessage = data;
    emit signatureChanged();
    emit keyChanged(); // public key may have been filled in on first sign (TPM)

    setSignState(QStringLiteral("ok"));
    setVerifyState(QStringLiteral("idle"));
    emit logMessage(QStringLiteral("ok"), QStringLiteral("Signed. Signature is %1 bytes.").arg(sig.size()));
}

void CryptoBackend::verify(const QString &message)
{
    if (!m_backend) { emit logMessage(QStringLiteral("fail"), QStringLiteral("No TPM. Cannot verify.")); return; }
    if (!m_backend->hasKey()) {
        emit logMessage(QStringLiteral("warn"), QStringLiteral("No key yet. Create a key pair first."));
        return;
    }
    if (m_signature.isEmpty()) {
        emit logMessage(QStringLiteral("warn"), QStringLiteral("No signature yet. Sign a message first."));
        return;
    }

    const QByteArray data = message.toUtf8();
    const bool sameAsSigned = (data == m_signedMessage);
    emit logMessage(QStringLiteral("info"),
                    QStringLiteral("Verifying signature against %1 message...")
                        .arg(sameAsSigned ? QStringLiteral("the original") : QStringLiteral("a changed")));
    setVerifyState(QStringLiteral("busy"));

    QString err;
    const int rc = m_backend->verify(data, m_signature, err);
    if (rc == 1) {
        setVerifyState(QStringLiteral("ok"));
        emit logMessage(QStringLiteral("ok"), QStringLiteral("Signature is VALID. The message is genuine."));
    } else if (rc == 0) {
        setVerifyState(QStringLiteral("fail"));
        emit logMessage(QStringLiteral("fail"),
                        QStringLiteral("Signature is INVALID. The message does not match (tampered)."));
    } else {
        setVerifyState(QStringLiteral("fail"));
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Verify error: ") + err);
    }
}

void CryptoBackend::clearAll()
{
    if (!m_backend) { emit logMessage(QStringLiteral("fail"), QStringLiteral("No TPM. Nothing to clear.")); return; }
    m_backend->destroyKey();
    m_signature.clear();
    m_signedMessage.clear();
    setKeyState(QStringLiteral("idle"));
    setSignState(QStringLiteral("idle"));
    setVerifyState(QStringLiteral("idle"));
    emit keyChanged();
    emit signatureChanged();
    emit logMessage(QStringLiteral("info"), QStringLiteral("Cleared. No key, no signature."));
}

// ---------------------------------------------------------------------------
// Enroll / licence workflow. Local disk stands in for the server: the "server
// store" folder holds the device's public key, as a real server DB would.
// ---------------------------------------------------------------------------

QString CryptoBackend::serverStorePath() const
{
    // Next to the running program, so it is easy to see and it travels when the
    // program is copied to another PC.
    return appBaseDir() + QStringLiteral("/server_store");
}

QString CryptoBackend::enrolledPubPath() const
{
    return serverStorePath() + QStringLiteral("/device_pub.pem");
}

bool CryptoBackend::enrolled() const
{
    return QFileInfo::exists(enrolledPubPath());
}

bool CryptoBackend::verifyExternal(const QString &publicKeyPem, const QByteArray &message,
                                   const QByteArray &signature, QString &errorText) const
{
    // This is what a server would do: verify with the stored public key only.
    const QByteArray pem = publicKeyPem.toUtf8();
    BIO *bio = BIO_new_mem_buf(pem.constData(), pem.size());
    EVP_PKEY *pk = bio ? PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr) : nullptr;
    if (bio)
        BIO_free(bio);
    if (!pk) {
        errorText = QStringLiteral("bad public key");
        return false;
    }

    EVP_MD_CTX *md = EVP_MD_CTX_new();
    const bool init = md
                      && EVP_DigestVerifyInit(md, nullptr, EVP_sha256(), nullptr, pk) == 1
                      && EVP_DigestVerifyUpdate(md, message.constData(), message.size()) == 1;
    const int rc = init
                       ? EVP_DigestVerifyFinal(md, reinterpret_cast<const unsigned char *>(signature.constData()),
                                               signature.size())
                       : -1;
    if (md)
        EVP_MD_CTX_free(md);
    EVP_PKEY_free(pk);

    if (rc == 1)
        return true;
    if (rc != 0)
        errorText = QStringLiteral("verify error");
    return false;
}

void CryptoBackend::enrollDevice()
{
    if (!m_backend) { emit logMessage(QStringLiteral("fail"), QStringLiteral("No TPM. Cannot register.")); return; }
    emit logMessage(QStringLiteral("info"), QStringLiteral("Registering this device..."));

    // Registration is the one explicit step that is allowed to create the key.
    // Reuse the device key if it already loads; only make a new one when there
    // is none yet.
    QString err = m_backend->ensureKey();
    if (!err.isEmpty()) {
        emit logMessage(QStringLiteral("info"), QStringLiteral("No device key yet. Creating one inside the TPM..."));
        err = m_backend->createKey();
    }
    if (!err.isEmpty()) {
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Registration failed (key): ") + err);
        return;
    }
    const QString pub = m_backend->publicKeyPem();
    if (pub.isEmpty()) {
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Registration failed: no public key."));
        return;
    }
    emit keyChanged();

    QDir().mkpath(serverStorePath());
    QFile f(enrolledPubPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Registration failed: cannot write server store."));
        return;
    }
    f.write(pub.toUtf8());
    f.close();

    m_licenseState = QStringLiteral("unknown");
    emit licenseChanged();
    emit logMessage(QStringLiteral("ok"),
                    QStringLiteral("Registered. Public key saved to the server store: ") + enrolledPubPath());
    emit logMessage(QStringLiteral("info"), QStringLiteral("Now press 'Check licence' to prove this device."));
}

void CryptoBackend::checkLicense()
{
    if (!m_backend) {
        m_licenseState = QStringLiteral("error");
        emit licenseChanged();
        emit logMessage(QStringLiteral("fail"), QStringLiteral("No TPM access. The app cannot run the licence check."));
        return;
    }
    emit logMessage(QStringLiteral("info"), QStringLiteral("Checking licence for this machine..."));

    if (!enrolled()) {
        m_licenseState = QStringLiteral("not_enrolled");
        emit licenseChanged();
        emit logMessage(QStringLiteral("warn"), QStringLiteral("Not registered yet. Press 'Register this device' first."));
        return;
    }

    QFile f(enrolledPubPath());
    if (!f.open(QIODevice::ReadOnly)) {
        m_licenseState = QStringLiteral("error");
        emit licenseChanged();
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Cannot read the server store."));
        return;
    }
    const QString enrolledPub = QString::fromUtf8(f.readAll());
    f.close();

    const QString err = m_backend->ensureKey();
    if (!err.isEmpty()) {
        m_licenseState = QStringLiteral("error");
        emit licenseChanged();
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Cannot load the device key: ") + err);
        return;
    }
    emit keyChanged();

    // Server-style challenge: sign a fresh random nonce with the device key,
    // then verify it against the public key the server stored at enroll time.
    QByteArray nonce(32, 0);
    QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(nonce.data()), nonce.size() / 4);
    emit logMessage(QStringLiteral("info"), QStringLiteral("Signing a random challenge with the device key..."));

    QByteArray sig;
    const QString serr = m_backend->sign(nonce, sig);
    if (!serr.isEmpty()) {
        m_licenseState = QStringLiteral("error");
        emit licenseChanged();
        emit logMessage(QStringLiteral("fail"), QStringLiteral("Challenge signing failed: ") + serr);
        return;
    }

    QString verr;
    const bool ok = verifyExternal(enrolledPub, nonce, sig, verr);
    if (ok) {
        m_licenseState = QStringLiteral("valid");
        emit licenseChanged();
        emit logMessage(QStringLiteral("ok"),
                        QStringLiteral("LICENCE VALID. This is the registered device."));
    } else {
        m_licenseState = QStringLiteral("invalid");
        emit licenseChanged();
        emit logMessage(QStringLiteral("fail"),
                        QStringLiteral("LICENCE INVALID. The device key does not match the "
                                       "registered one (copied to another machine?). ") + verr);
    }
}

void CryptoBackend::revokeEnrollment()
{
    QFile::remove(enrolledPubPath());
    m_licenseState = QStringLiteral("not_enrolled");
    emit licenseChanged();
    emit logMessage(QStringLiteral("info"), QStringLiteral("Registration removed from the server store."));
}

QString CryptoBackend::sha256Hex(const QString &message) const
{
    const QByteArray data = message.toUtf8();
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int outLen = 0;

    EVP_MD_CTX *md = EVP_MD_CTX_new();
    const bool ok = md
                    && EVP_DigestInit_ex(md, EVP_sha256(), nullptr) == 1
                    && EVP_DigestUpdate(md, data.constData(), data.size()) == 1
                    && EVP_DigestFinal_ex(md, out, &outLen) == 1;
    if (md)
        EVP_MD_CTX_free(md);

    if (!ok)
        return QString();
    return QString::fromLatin1(QByteArray(reinterpret_cast<char *>(out), outLen).toHex());
}
