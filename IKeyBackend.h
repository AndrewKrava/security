#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

// One signing backend bound to the device's hardware key store. There is one
// implementation per operating system, each using that system's native API:
//   - Linux   : the TPM via tss2 ESYS        (TpmKeyBackend)
//   - Windows : CNG Platform Crypto Provider  (WinTpmKeyBackend)
//   - Android : the Android Keystore          (AndroidKeystoreBackend)
// CryptoBackend talks to them only through this interface, so the QML front end
// and the licence workflow do not depend on the platform.
class IKeyBackend
{
public:
    virtual ~IKeyBackend() = default;

    // level is one of: info, ok, warn, fail. CryptoBackend routes this to the
    // app log, so each backend step is visible to the user.
    using LogFn = std::function<void(const QString &level, const QString &text)>;
    void setLogger(LogFn fn) { m_log = std::move(fn); }

    // True once the hardware key store is reachable. If false, the app refuses
    // to work and shows initError() to the user.
    virtual bool available() const = 0;
    // Why the backend is not available (empty when available).
    virtual QString initError() const = 0;
    // Where the device key lives, for display: a folder on Linux, the provider
    // and key name on Windows, the key alias on Android.
    virtual QString storeLocation() const = 0;

    // Human readable name for the badge, e.g. "TPM 2.0 (tss2 ESYS)".
    virtual QString name() const = 0;

    virtual bool hasKey() const = 0;
    // Public key in PEM. May be empty until a key exists.
    virtual QString publicKeyPem() const = 0;

    // Fresh key every call (for the manual demo). "" on success, else error.
    virtual QString createKey() = 0;

    // Persistent device key: reuse the existing one, create it only if missing.
    // This is what the enroll / licence workflow uses. "" on success, else error.
    virtual QString ensureKey() = 0;

    // Return an empty string on success, else an error message. Fills signature.
    virtual QString sign(const QByteArray &message, QByteArray &signature) = 0;

    // Return 1 = valid, 0 = invalid (tampered), -1 = error (fills errorText).
    virtual int verify(const QByteArray &message, const QByteArray &signature,
                       QString &errorText) = 0;

    virtual void destroyKey() = 0;

protected:
    void log(const QString &level, const QString &text) const
    {
        if (m_log)
            m_log(level, text);
    }

private:
    LogFn m_log;
};
