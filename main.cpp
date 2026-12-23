#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>

#include <cstdio>

#include "CryptoBackend.h"

// Headless check of the whole flow, run with KEYSIGN_SELFTEST=1. It enrolls,
// checks the licence, then makes a brand new backend (as if the app restarted)
// and checks again, so the saved-key reload path is tested too.
static int runSelfTest()
{
    auto hook = [](CryptoBackend *b) {
        QObject::connect(b, &CryptoBackend::logMessage, b, [](const QString &lvl, const QString &t) {
            std::fprintf(stderr, "    (%s) %s\n", lvl.toUtf8().constData(), t.toUtf8().constData());
        });
    };

    std::fputs("=== SELF TEST: enroll + licence check ===\n", stderr);
    {
        CryptoBackend b;
        hook(&b);
        if (!b.ready()) {
            std::fputs("FAIL: TPM not ready\n", stderr);
            return 1;
        }
        b.revokeEnrollment();
        b.checkLicense();   // expect NOT ENROLLED
        b.enrollDevice();
        b.checkLicense();   // expect VALID
        std::fprintf(stderr, "after enroll, licence = %s\n", b.licenseState().toUtf8().constData());
    }
    std::fputs("=== SELF TEST: restart, reload saved key, check again ===\n", stderr);
    bool restartValid = false;
    {
        CryptoBackend b;   // fresh backend = simulated restart
        hook(&b);
        b.checkLicense();  // expect VALID from the reloaded key
        std::fprintf(stderr, "after restart, licence = %s\n", b.licenseState().toUtf8().constData());
        restartValid = (b.licenseState() == QStringLiteral("valid"));
    }

    std::fputs("=== SELF TEST: manual sign / verify / tampered ===\n", stderr);
    bool signState = false, tamperState = false;
    {
        CryptoBackend b;
        hook(&b);
        b.createKey();
        b.sign(QStringLiteral("license-data-123"));
        b.verify(QStringLiteral("license-data-123"));
        signState = (b.verifyState() == QStringLiteral("ok"));
        b.verify(QStringLiteral("license-data-123 [tampered]"));
        tamperState = (b.verifyState() == QStringLiteral("fail"));
        std::fprintf(stderr, "good sig verifies=%d, tampered rejected=%d\n", signState, tamperState);
    }

    return (restartValid && signState && tamperState) ? 0 : 2;
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("KeySignDemo"));
    app.setApplicationName(QStringLiteral("KeySignDemo"));

    if (qEnvironmentVariableIntValue("KEYSIGN_SELFTEST") == 1)
        return runSelfTest();

    // Declare the backend BEFORE the engine. Locals are destroyed in reverse
    // order, so the engine (and the QML tree that reads "crypto") is torn down
    // first, while the backend is still alive. The other way round, the backend
    // dies first and QML bindings re-read a dangling "crypto" during shutdown,
    // which prints a burst of "Cannot read property ... of null" errors.
    CryptoBackend backend;

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("crypto"), &backend);

    engine.loadFromModule("SecurityDemo", "Main");
    if (engine.rootObjects().isEmpty())
        return -1;

    return app.exec();
}
