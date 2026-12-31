#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QStyleFactory>
#include <QDir>
#include <QStandardPaths>
#include <QLocale>
#include <QTranslator>
#include <QIcon>
#include <QSplashScreen>
#include <QPixmap>
#include <QTimer>
#include <clocale>

#include "MainWindow.h"
#include "SettingsManager.h"
#include "ThemeManager.h"

int main(int argc, char *argv[])
{
#ifdef Q_OS_LINUX
    const bool waylandSession = qgetenv("XDG_SESSION_TYPE") == "wayland"
        || !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
        || !qEnvironmentVariableIsEmpty("WAYLAND_SOCKET");
    if (waylandSession && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "wayland;xcb");
#endif

    QApplication app(argc, argv);

    // mpv requires LC_NUMERIC to be "C" - Qt sets it to system locale
    setlocale(LC_NUMERIC, "C");

    // Set application properties
    app.setApplicationName("Stellar Player");
    app.setDesktopFileName("StellarPlayer");
    app.setApplicationVersion(QStringLiteral(STELLAR_PLAYER_VERSION));
    app.setOrganizationName("StellarSoft");
    app.setOrganizationDomain("stellarsoft.com");

    // Set application icon
    app.setWindowIcon(QIcon(":/icons/stellarpalyer.png"));

    // Initialize managers
    SettingsManager::instance();
    ThemeManager::instance();

    // Load translations
    QTranslator translator;
    const QStringList uiLanguages = QLocale::system().uiLanguages();
    for (const QString &locale : uiLanguages) {
        const QString baseName = "StellarPlayer_" + QLocale(locale).name().toLower();
        if (translator.load(":/translations/" + baseName)) {
            app.installTranslator(&translator);
            break;
        }
    }

    // Show splash screen
    QPixmap pixmap(":/icons/splash.png");
    QSplashScreen splash(pixmap);
    splash.show();
    app.processEvents();

    // Let mpv find the extractor bundled next to the application.
    const QDir executableDir(QCoreApplication::applicationDirPath());
    for (const QString &relativePath : {QStringLiteral("tools"),
                                      QStringLiteral("../StellarPlayer-Portable/tools")}) {
        const QDir toolsDir(executableDir.absoluteFilePath(relativePath));
        if (QFileInfo(toolsDir.filePath("yt-dlp")).isExecutable()) {
            QByteArray path = QFile::encodeName(toolsDir.absolutePath());
            const QByteArray currentPath = qgetenv("PATH");
            if (!currentPath.isEmpty())
                path += QDir::listSeparator().toLatin1() + currentPath;
            qputenv("PATH", path);
            break;
        }
    }

    MainWindow window;

    // Open file from command line argument after window is ready
    if (app.arguments().size() > 1) {
        QString filePath = app.arguments().at(1);
        QFileInfo fi(filePath);
        if (fi.exists() && fi.isFile()) {
            QTimer::singleShot(2200, [&window, filePath]() {
                window.openFileFromPath(filePath);
            });
        }
    }

    // Hide splash screen and show main window
    QTimer::singleShot(2000, &splash, &QSplashScreen::close);
    QTimer::singleShot(2000, &window, &MainWindow::show);

    return app.exec();
}
