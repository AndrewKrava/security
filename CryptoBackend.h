#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>

#include <memory>

class IKeyBackend;

// The object QML talks to. It owns the TPM signing backend and exposes the
// three steps: create key, sign, verify. If the TPM is not reachable there is
// no backend and the app refuses to work (ready() is false).
class CryptoBackend : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready CONSTANT)
    Q_PROPERTY(QString readyError READ readyError CONSTANT)
    Q_PROPERTY(QString backendName READ backendName NOTIFY backendChanged)
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY keyChanged)
    Q_PROPERTY(bool hasSignature READ hasSignature NOTIFY signatureChanged)
    Q_PROPERTY(QString publicKeyPem READ publicKeyPem NOTIFY keyChanged)
    Q_PROPERTY(QString signatureHex READ signatureHex NOTIFY signatureChanged)
    Q_PROPERTY(QString keyState READ keyState NOTIFY stateChanged)
    Q_PROPERTY(QString signState READ signState NOTIFY stateChanged)
    Q_PROPERTY(QString verifyState READ verifyState NOTIFY stateChanged)
    // Enroll / licence workflow (local disk stands in for the server).
    Q_PROPERTY(bool enrolled READ enrolled NOTIFY licenseChanged)
    Q_PROPERTY(QString licenseState READ licenseState NOTIFY licenseChanged)
    Q_PROPERTY(QString serverStorePath READ serverStorePath CONSTANT)

public:
    explicit CryptoBackend(QObject *parent = nullptr);
    ~CryptoBackend() override;

    bool ready() const;
    QString readyError() const { return m_readyError; }
    QString backendName() const;
    bool hasKey() const;
    bool hasSignature() const { return !m_signature.isEmpty(); }
    QString publicKeyPem() const;
    QString signatureHex() const;
    QString keyState() const { return m_keyState; }
    QString signState() const { return m_signState; }
    QString verifyState() const { return m_verifyState; }
    bool enrolled() const;
    QString licenseState() const { return m_licenseState; }
    QString serverStorePath() const;

    Q_INVOKABLE void createKey();
    Q_INVOKABLE void sign(const QString &message);
    Q_INVOKABLE void verify(const QString &message);
    Q_INVOKABLE void clearAll();
    Q_INVOKABLE QString sha256Hex(const QString &message) const;
    // Replays the "which backend" messages once QML has attached its log.
    Q_INVOKABLE void emitStartupLog();

    // Workflow: bind this device, then prove it on later launches.
    Q_INVOKABLE void enrollDevice();   // create/keep key, save public key to "server"
    Q_INVOKABLE void checkLicense();   // sign a nonce, verify with the saved public key
    Q_INVOKABLE void revokeEnrollment(); // remove the "server" record

signals:
    void backendChanged();
    void keyChanged();
    void signatureChanged();
    void stateChanged();
    void licenseChanged();
    // level is one of: info, ok, warn, fail.
    void logMessage(const QString &level, const QString &text);

private:
    void setKeyState(const QString &s);
    void setSignState(const QString &s);
    void setVerifyState(const QString &s);
    QString enrolledPubPath() const;
    bool verifyExternal(const QString &publicKeyPem, const QByteArray &message,
                        const QByteArray &signature, QString &errorText) const;

    std::unique_ptr<IKeyBackend> m_backend;
    QByteArray m_signature;
    QByteArray m_signedMessage;
    QString m_keyState = QStringLiteral("idle");
    QString m_signState = QStringLiteral("idle");
    QString m_verifyState = QStringLiteral("idle");
    QString m_licenseState = QStringLiteral("unknown");
    QString m_readyError;
    QList<QPair<QString, QString>> m_startupLog; // level, text
};
