#pragma once

#include <QCoreApplication>
#include <QFileInfo>
#include <QString>

// The folder the app runs from, used for the (simulated) server store so it
// sits next to the program and travels when the program is copied.
//
// For a normal build this is the executable's directory. For an AppImage the
// executable lives in a read-only temp mount, so we use the folder that holds
// the .AppImage file instead (the runtime exports its path in APPIMAGE).
inline QString appBaseDir()
{
    const QByteArray appImage = qgetenv("APPIMAGE");
    if (!appImage.isEmpty())
        return QFileInfo(QString::fromLocal8Bit(appImage)).absolutePath();
    return QCoreApplication::applicationDirPath();
}
