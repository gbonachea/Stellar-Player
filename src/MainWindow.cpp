#include "MainWindow.h"
#include "ui_MainWindow.h"
#include "MpvWidget.h"
#include "PlayerController.h"
#include "PlaylistModel.h"
#include "SubtitleSettingsDialog.h"
#include "SettingsManager.h"
#include "ThemeManager.h"

#include <QApplication>
#include <QClipboard>
#include <QInputDialog>
#include <QLineEdit>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QMenuBar>
#include <QDateTime>
#include <QDesktopServices>
#include <QMessageBox>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QCloseEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QResizeEvent>
#include <QMoveEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QBrush>
#include <QPen>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPixmap>
#include <QIcon>
#include <QSize>
#include <QPoint>
#include <QRect>
#include <QPropertyAnimation>
#include <QTimer>
#include <QEventLoop>
#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QSemaphore>
#include <QReadWriteLock>
#include <QStyle>
#include <QWindow>

namespace {
enum ChromeIcon {
    PreviousIcon, PlayIcon, StopIcon, NextIcon, PauseIcon, VolumeIcon, MutedIcon,
    SettingsIcon, FullscreenIcon, MinimizeIcon, MaximizeIcon, RestoreIcon, CloseIcon
};

bool usesWayland()
{
    return QGuiApplication::platformName().startsWith("wayland");
}

QIcon chromeIcon(ChromeIcon icon)
{
    constexpr int tile = 96;
    static const QPixmap atlas = [] {
        QPixmap image(13 * tile, tile);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        QSvgRenderer svg(QStringLiteral(":/icons/neon-controls.svg"));
        svg.render(&painter);
        return image;
    }();
    return QIcon(atlas.copy(icon * tile, 0, tile, tile));
}

QWidget *chromeDivider(QWidget *parent)
{
    auto *divider = new QWidget(parent);
    divider->setObjectName("chromeDivider");
    divider->setStyleSheet("background: #55516f;");
    return divider;
}
}

// Slider that jumps directly to click position and also supports drag
class SeekSlider : public QSlider
{
public:
    using QSlider::QSlider;
protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            QStyleOptionSlider opt;
            initStyleOption(&opt);
            QRect knobRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
            if (knobRect.contains(event->pos())) {
                QSlider::mousePressEvent(event);
            } else {
                int val = QStyle::sliderValueFromPosition(minimum(), maximum(), event->pos().x(), width());
                setValue(val);
                event->accept();
            }
            return;
        }
        QSlider::mousePressEvent(event);
    }
};

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui_MainWindow)
    , mpvWidget(nullptr)
    , playerController(nullptr)
    , playlistModel(nullptr)
    , subtitleDialog(nullptr)
    , settingsManager(nullptr)
    , themeManager(nullptr)
    , trayIcon(nullptr)
    , trayMenu(nullptr)
    , controlsTimer(nullptr)
    , controlsAnimation(nullptr)
    , timeLabel(nullptr)
    , durationLabel(nullptr)
    , remainingLabel(nullptr)
    , clockLabel(nullptr)
    , progressSlider(nullptr)
    , volumeSlider(nullptr)
    , playPauseButton(nullptr)
    , stopButton(nullptr)
    , nextButton(nullptr)
    , previousButton(nullptr)
    , muteButton(nullptr)
    , fullscreenButton(nullptr)
    , controlsWidget(nullptr)
    , titleBar(nullptr)
    , titleLabel(nullptr)
    , minButton(nullptr)
    , maxButton(nullptr)
    , closeButton(nullptr)
    , dragging(false)
    , isFullscreen(false)
    , controlsVisible(false)
    , muted(false)
    , seeking(false)
    , updatingSlider(false)
{
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowSystemMenuHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_NoSystemBackground);

    setupUI();
    setupTray();
    setupAnimations();
    loadSettings();
    qApp->installEventFilter(this);

    connect(themeManager, &ThemeManager::themeChanged, this, [this]() { this->update(); });
}

MainWindow::~MainWindow()
{
    saveSettings();
    delete ui;
}

void MainWindow::openFileFromPath(const QString &path)
{
    playerController->openFile(path);
}

void MainWindow::setupUI()
{
    ui->setupUi(this);
    ui->menubar->hide();

    QWidget *centralWidget = new QWidget(this);
    setCentralWidget(centralWidget);

    QVBoxLayout *mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setSpacing(0);

    titleBar = new QWidget(centralWidget);
    QHBoxLayout *titleLayout = new QHBoxLayout(titleBar);
    titleLayout->setSpacing(0);
    titleMark = new QLabel(titleBar);
    titleMark->setAlignment(Qt::AlignCenter);
    titleMark->setAttribute(Qt::WA_TransparentForMouseEvents);
    titleLayout->addWidget(titleMark);
    titleLabel = new QLabel("Stellar Player", titleBar);
    titleLabel->setStyleSheet("color: #faf9ff; font-weight: bold;");
    titleLayout->addWidget(titleLabel);
    titleLayout->addWidget(chromeDivider(titleBar));

    const auto addMenu = [this, titleLayout](const QString &label, int index) {
        auto *button = new QPushButton(label, titleBar);
        connect(button, &QPushButton::clicked, this, [this, button, index]() {
            showMenu(button, index);
        });
        titleLayout->addWidget(button);
        return button;
    };
    menuArchivo = addMenu(tr("Archivo"), 0);
    menuReproduccion = addMenu(tr("Reproducción"), 1);
    menuSubtitulos = addMenu(tr("Subtítulos"), 2);
    menuVer = addMenu(tr("Ver"), 3);
    menuAyuda = addMenu(tr("Ayuda"), 4);
    titleLayout->addStretch();

    const auto addIcon = [this](QHBoxLayout *layout, ChromeIcon icon, const QString &label,
                               void (MainWindow::*slot)()) {
        auto *button = new QPushButton(chromeIcon(icon), QString(), layout->parentWidget());
        button->setToolTip(label);
        button->setAccessibleName(label);
        connect(button, &QPushButton::clicked, this, slot);
        layout->addWidget(button);
        return button;
    };
    minButton = addIcon(titleLayout, MinimizeIcon, tr("Minimizar"), &MainWindow::onMinimizeClicked);
    maxButton = addIcon(titleLayout, MaximizeIcon, tr("Maximizar"), &MainWindow::onMaximizeClicked);
    closeButton = addIcon(titleLayout, CloseIcon, tr("Cerrar"), &MainWindow::onCloseClicked);
    closeButton->setObjectName("closeButton");
    mainLayout->addWidget(titleBar);

    mpvWidget = new MpvWidget(centralWidget);
    mpvWidget->initializeMpv();
    mpvWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    mainLayout->addWidget(mpvWidget, 1);

    auto *controlsInset = new QWidget(centralWidget);
    auto *controlsRow = new QHBoxLayout(controlsInset);
    controlsWidget = new QWidget(controlsInset);
    controlsWidget->setObjectName("controlsWidget");
    auto *controlsLayout = new QHBoxLayout(controlsWidget);
    previousButton = addIcon(controlsLayout, PreviousIcon, tr("Anterior"), &MainWindow::onPreviousClicked);
    playPauseButton = addIcon(controlsLayout, PlayIcon, tr("Reproducir / Pausar"), &MainWindow::onPlayPauseClicked);
    stopButton = addIcon(controlsLayout, StopIcon, tr("Detener"), &MainWindow::onStopClicked);
    nextButton = addIcon(controlsLayout, NextIcon, tr("Siguiente"), &MainWindow::onNextClicked);
    for (auto *button : {previousButton, stopButton, nextButton})
        button->setProperty("transport", true);
    playPauseButton->setObjectName("playPauseButton");
    controlsLayout->addWidget(chromeDivider(controlsWidget));

    timeLabel = new QLabel("00:00", controlsWidget);
    controlsLayout->addWidget(timeLabel);

    progressSlider = new SeekSlider(Qt::Horizontal, controlsWidget);
    progressSlider->setObjectName("progressSlider");
    progressSlider->setAccessibleName(tr("Posición de reproducción"));
    progressSlider->setRange(0, 0);
    connect(progressSlider, &QSlider::sliderPressed, this, [this]() { seeking = true; });
    connect(progressSlider, &QSlider::sliderReleased, this, [this]() { seeking = false; });
    connect(progressSlider, &QSlider::sliderMoved, this, &MainWindow::onSeek);
    connect(progressSlider, &QSlider::valueChanged, this, [this](int value) {
        if (!updatingSlider)
            playerController->seek(static_cast<double>(value));
    });
    controlsLayout->addWidget(progressSlider, 1);
    durationLabel = new QLabel("00:00", controlsWidget);
    durationLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    controlsLayout->addWidget(durationLabel);
    controlsLayout->addWidget(chromeDivider(controlsWidget));

    muteButton = addIcon(controlsLayout, VolumeIcon, tr("Silenciar"), &MainWindow::onMuteClicked);
    volumeSlider = new SeekSlider(Qt::Horizontal, controlsWidget);
    volumeSlider->setObjectName("volumeSlider");
    volumeSlider->setAccessibleName(tr("Volumen"));
    volumeSlider->setRange(0, 100);
    volumeSlider->setValue(50);
    connect(volumeSlider, &QSlider::valueChanged, this, &MainWindow::onVolumeChanged);
    controlsLayout->addWidget(volumeSlider);
    controlsLayout->addWidget(chromeDivider(controlsWidget));
    settingsButton = addIcon(controlsLayout, SettingsIcon, tr("Ajustes de subtítulos"), &MainWindow::onSettings);
    fullscreenButton = addIcon(controlsLayout, FullscreenIcon, tr("Pantalla completa"), &MainWindow::onFullscreenClicked);
    controlsRow->addWidget(controlsWidget);
    mainLayout->addWidget(controlsInset);

    // Initialize models and controllers
    playlistModel = new PlaylistModel(this);
    playerController = new PlayerController(mpvWidget, playlistModel, this);
    subtitleDialog = new SubtitleSettingsDialog(this);
    settingsManager = SettingsManager::instance();
    themeManager = ThemeManager::instance();

    // Connect signals
    connect(playerController, &PlayerController::durationChanged, this, &MainWindow::onDurationChanged);
    connect(playerController, &PlayerController::positionChanged, this, &MainWindow::onPositionChanged);
    connect(playerController, &PlayerController::stateChanged, this, &MainWindow::onPlayerStateChanged);
    connect(playerController, &PlayerController::errorOccurred, this, &MainWindow::onPlayerError);
    connect(mpvWidget, &MpvWidget::fileClosed, this, [this]() {
        updatingSlider = true;
        progressSlider->setRange(0, 0);
        updatingSlider = false;
        timeLabel->setText("00:00");
        durationLabel->setText("00:00");
        remainingLabel->clear();
    });

    statusBar()->setSizeGripEnabled(false);
    remainingLabel = new QLabel(this);
    statusBar()->addWidget(remainingLabel);
    clockLabel = new QLabel(this);
    statusBar()->addPermanentWidget(clockLabel);

    QTimer *clockTimer = new QTimer(this);
    connect(clockTimer, &QTimer::timeout, this, [this]() {
        clockLabel->setText(QDateTime::currentDateTime().toString("HH:mm"));
    });
    clockTimer->start(10000);
    clockLabel->setText(QDateTime::currentDateTime().toString("HH:mm"));

    // Set window properties
    setMinimumSize(800, 600);
    setWindowTitle("Stellar Player");
    openUrlAction = new QAction(tr("Abrir enlace de video..."), this);
    openUrlAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    addAction(openUrlAction);
    connect(openUrlAction, &QAction::triggered, this, &MainWindow::onOpenUrl);

    setAcceptDrops(true);

    // Initialize controls visibility
    controlsVisible = true;
    controlsTimer = new QTimer(this);
    controlsTimer->setSingleShot(true);
    controlsTimer->setInterval(3000);
    connect(controlsTimer, &QTimer::timeout, this, &MainWindow::onControlsTimeout);

    setMouseTracking(true);
    centralWidget->setMouseTracking(true);
    mpvWidget->setMouseTracking(true);
    updateChromeLayout();
}

void MainWindow::updateChromeLayout()
{
    const qreal scale = qBound(0.55, qMin(width() / 1448.0, height() / 1086.0), 1.5);
    const auto px = [scale](int value) { return qRound(value * scale); };
    const bool edgeToEdge = isMaximized() || isFullscreen;
    const int edge = edgeToEdge ? 0 : px(2);
    centralWidget()->layout()->setContentsMargins(edge, edge, edge, 0);
    titleBar->setFixedHeight(px(72));
    auto *titleLayout = static_cast<QHBoxLayout *>(titleBar->layout());
    titleLayout->setContentsMargins(px(43), 0, px(4), 0);
    titleMark->setFixedSize(px(44), px(49));
    static const QPixmap mark(":/icons/neon-mark.png");
    const qreal pixelRatio = devicePixelRatioF();
    auto scaledMark = mark.scaled(qRound(px(43) * pixelRatio), qRound(px(45) * pixelRatio),
                                  Qt::KeepAspectRatio, Qt::SmoothTransformation);
    scaledMark.setDevicePixelRatio(pixelRatio);
    titleMark->setPixmap(scaledMark);
    titleLabel->setIndent(px(14));
    titleLabel->setFixedWidth(px(227));
    auto font = titleLabel->font();
    font.setPixelSize(px(25));
    titleLabel->setFont(font);
    titleBar->findChild<QWidget *>("chromeDivider")->setFixedSize(1, px(30));
    const std::pair<QPushButton *, int> menuWidths[] = {
        {menuArchivo, 156}, {menuReproduccion, 170}, {menuSubtitulos, 185},
        {menuVer, 65}, {menuAyuda, 135}
    };
    for (const auto &[button, width] : menuWidths)
        button->setFixedSize(px(width), px(48));
    for (auto *button : {minButton, maxButton, closeButton}) {
        button->setFixedSize(px(75), px(48));
        button->setIconSize(QSize(px(28), px(28)));
    }
    titleBar->setStyleSheet(QStringLiteral(R"(
        QPushButton { background: transparent; border: 0; color: #faf9ff;
                      border-radius: %1px; font-size: %2px; }
        QPushButton:hover, QPushButton:focus { background: #282443; }
        QPushButton#closeButton:hover { background: #8f2852; }
    )").arg(px(9)).arg(px(24)));

    controlsWidget->parentWidget()->layout()->setContentsMargins(px(12), 0, px(12), 0);
    controlsWidget->setFixedHeight(px(94));
    auto *controlsLayout = controlsWidget->layout();
    controlsLayout->setContentsMargins(px(32), 0, px(17), px(3));
    controlsLayout->setSpacing(px(20));
    for (auto *divider : controlsWidget->findChildren<QWidget *>("chromeDivider"))
        divider->setFixedSize(1, px(39));
    for (auto *button : {previousButton, stopButton, nextButton}) {
        button->setFixedSize(px(58), px(45));
        button->setIconSize(QSize(px(28), px(28)));
    }
    playPauseButton->setFixedSize(px(65), px(65));
    playPauseButton->setIconSize(QSize(px(37), px(37)));
    for (auto *button : {muteButton, settingsButton, fullscreenButton}) {
        button->setFixedSize(px(43), px(47));
        button->setIconSize(QSize(px(33), px(33)));
    }
    volumeSlider->setFixedSize(px(125), px(32));
    progressSlider->setFixedHeight(px(32));
    timeLabel->setMinimumWidth(px(53));
    durationLabel->setMinimumWidth(px(56));
    controlsWidget->setStyleSheet(QStringLiteral(R"(
        QWidget#controlsWidget {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                       stop:0 #1b1a35, stop:0.28 #111427, stop:1 #0e101b);
            border: 1px solid qlineargradient(x1:0, y1:0, x2:1, y2:0,
                       stop:0 #655b91, stop:0.5 #525e89, stop:1 #343750);
            border-radius: %1px;
        }
        QLabel { color: #faf9ff; font-size: %2px; }
        QPushButton { color: white; border: 0; background: transparent; border-radius: %3px; }
        QPushButton[transport="true"] {
            border: 1px solid #383550;
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #23213a, stop:1 #141525);
            border-radius: %4px;
        }
        QPushButton:hover, QPushButton:focus { background: #302854; }
        QPushButton[transport="true"]:hover, QPushButton[transport="true"]:focus {
            border-color: #7866be; background: #302854;
        }
        QPushButton#playPauseButton {
            border-radius: %5px;
            border: 1px solid #8877ff;
            background: qlineargradient(x1:0.1, y1:0, x2:0.8, y2:1,
                stop:0 #9c5aff, stop:0.34 #4d21cc, stop:0.72 #29268b, stop:1 #2369c5);
        }
        QPushButton#playPauseButton:hover, QPushButton#playPauseButton:focus { border-color: #e0d7ff; }
        QSlider::groove:horizontal, QSlider::add-page:horizontal {
            height: %6px; border-radius: %7px; background: #414460;
        }
        QSlider::sub-page:horizontal {
            height: %6px; border-radius: %7px;
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #9554fc, stop:1 #364eea);
        }
        QSlider::handle:horizontal {
            width: %8px; margin: -%9px 0; border-radius: %10px;
            background: #d9d8f6; border: 1px solid #f3ebff;
        }
        QSlider#progressSlider::handle:horizontal {
            background: #faf6ff; border: %11px solid #653cda; margin: -%12px 0; border-radius: %13px;
        }
    )").arg(px(22)).arg(px(21)).arg(px(10)).arg(px(22)).arg(px(32))
       .arg(px(8)).arg(px(4)).arg(px(16)).arg(px(5)).arg(px(9)).arg(qMax(2, px(4)))
       .arg(px(8)).arg(px(8) + px(4)));

    statusBar()->setFixedHeight(px(77));
    clockLabel->setContentsMargins(0, px(4), px(32), 0);
    statusBar()->setStyleSheet(QStringLiteral(R"(
        QStatusBar { background: transparent; color: #c8c7dc; font-size: %1px; padding: 0 %2px; }
        QStatusBar::item { border: 0; }
        QLabel { color: #c8c7dc; font-size: %1px; }
    )").arg(px(21)).arg(px(32)));
}

void MainWindow::showMenu(QPushButton *button, int index)
{
    QMenu menu(this);
    menu.setStyleSheet("QMenu { background: #15152a; color: #faf9ff; border: 1px solid #514776; padding: 4px; }"
                       "QMenu::item { padding: 6px 20px; }"
                       "QMenu::item:selected { background: #392969; }");

    switch (index) {
    case 0: { // Archivo
        QAction *openFile = menu.addAction("Abrir archivo...");
        connect(openFile, &QAction::triggered, this, &MainWindow::onOpenFile);
        menu.addAction(openUrlAction);
        menu.addSeparator();
        QAction *exit = menu.addAction("Salir");
        connect(exit, &QAction::triggered, this, &QWidget::close);
        break;
    }
    case 1: { // Reproducción
        QAction *playPause = menu.addAction("Reproducir/Pausar");
        connect(playPause, &QAction::triggered, this, &MainWindow::onPlayPauseClicked);
        QAction *stop = menu.addAction("Detener");
        connect(stop, &QAction::triggered, this, &MainWindow::onStopClicked);
        menu.addSeparator();
        QAction *next = menu.addAction("Siguiente");
        connect(next, &QAction::triggered, this, &MainWindow::onNextClicked);
        QAction *prev = menu.addAction("Anterior");
        connect(prev, &QAction::triggered, this, &MainWindow::onPreviousClicked);
        break;
    }
    case 2: { // Subtítulos
        QAction *loadSubs = menu.addAction("Cargar subtítulos...");
        connect(loadSubs, &QAction::triggered, this, &MainWindow::onLoadSubtitles);
        QAction *subSettings = menu.addAction("Ajustes de subtítulos...");
        connect(subSettings, &QAction::triggered, this, &MainWindow::onSubtitleSettings);
        break;
    }
    case 3: { // Ver
        QAction *fullscreen = menu.addAction("Pantalla completa");
        connect(fullscreen, &QAction::triggered, this, &MainWindow::onFullscreenClicked);
        QAction *alwaysOnTop = menu.addAction("Siempre encima");
        alwaysOnTop->setCheckable(true);
        alwaysOnTop->setChecked(windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        if (usesWayland()) {
            alwaysOnTop->setEnabled(false);
            alwaysOnTop->setText(tr("Siempre encima (gestionado por el compositor)"));
        }
        connect(alwaysOnTop, &QAction::toggled, this, &MainWindow::onAlwaysOnTopToggled);
        break;
    }
    case 4: { // Ayuda
        QAction *about = menu.addAction("Acerca de");
        connect(about, &QAction::triggered, this, &MainWindow::onAbout);
        break;
    }
    }

    QPoint pos = button->mapToGlobal(QPoint(0, button->height()));
    menu.exec(pos);
}

void MainWindow::setupTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }

    trayIcon = new QSystemTrayIcon(this);
    trayIcon->setIcon(QIcon(":/icons/stellarpalyer.png"));
    trayIcon->setToolTip("Stellar Player");

    trayMenu = new QMenu(this);
    QAction *showAction = trayMenu->addAction("Mostrar");
    connect(showAction, &QAction::triggered, this, &QWidget::show);
    QAction *hideAction = trayMenu->addAction("Ocultar");
    connect(hideAction, &QAction::triggered, this, &QWidget::hide);
    trayMenu->addSeparator();
    QAction *quitAction = trayMenu->addAction("Salir");
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    trayIcon->setContextMenu(trayMenu);
    connect(trayIcon, &QSystemTrayIcon::activated, this, &MainWindow::onTrayActivated);

    trayIcon->show();
}

void MainWindow::setupAnimations()
{
    controlsAnimation = new QPropertyAnimation(this);
    controlsAnimation->setDuration(300);
    controlsAnimation->setEasingCurve(QEasingCurve::InOutQuad);
}

void MainWindow::loadSettings()
{
    settingsManager = SettingsManager::instance();
    resize(settingsManager->getWindowSize());
    if (!usesWayland())
        move(settingsManager->getWindowPosition());
    volumeSlider->setValue(settingsManager->getVolume());
    // Load other settings...
}

void MainWindow::saveSettings()
{
    settingsManager->setWindowSize(size());
    if (!usesWayland())
        settingsManager->setWindowPosition(pos());
    settingsManager->setVolume(volumeSlider->value());
    // Save other settings...
}

void MainWindow::updateControlsVisibility()
{
    const bool showChrome = !isFullscreen || controlsVisible;
    titleBar->setVisible(showChrome);
    controlsWidget->parentWidget()->setVisible(showChrome);
    statusBar()->setVisible(showChrome);
}

void MainWindow::updateTimeLabels()
{
    double pos = playerController ? playerController->getPosition() : 0;
    double dur = playerController ? playerController->getDuration() : 0;

    int ph = static_cast<int>(pos) / 3600;
    int pm = (static_cast<int>(pos) % 3600) / 60;
    int ps = static_cast<int>(pos) % 60;

    int dh = static_cast<int>(dur) / 3600;
    int dm = (static_cast<int>(dur) % 3600) / 60;
    int ds = static_cast<int>(dur) % 60;

    if (dh > 0 || ph > 0) {
        timeLabel->setText(QString("%1:%2:%3")
            .arg(ph, 2, 10, QChar('0'))
            .arg(pm, 2, 10, QChar('0'))
            .arg(ps, 2, 10, QChar('0')));
        durationLabel->setText(QString("%1:%2:%3")
            .arg(dh, 2, 10, QChar('0'))
            .arg(dm, 2, 10, QChar('0'))
            .arg(ds, 2, 10, QChar('0')));
    } else {
        timeLabel->setText(QString("%1:%2")
            .arg(pm, 2, 10, QChar('0'))
            .arg(ps, 2, 10, QChar('0')));
        durationLabel->setText(QString("%1:%2")
            .arg(dm, 2, 10, QChar('0'))
            .arg(ds, 2, 10, QChar('0')));
    }
}

void MainWindow::updateWindowTitle()
{
    // Implementation for updating window title
}

// Event handlers
void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QMimeData *mimeData = event->mimeData();
    if (mimeData->hasUrls()) {
        QList<QUrl> urls = mimeData->urls();
        if (!urls.isEmpty()) {
            QUrl url = urls.first();
            if (url.isLocalFile()) {
                playerController->openFile(url.toLocalFile());
            } else {
                playerController->openUrl(url.toString(QUrl::FullyEncoded));
            }
        }
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    saveSettings();
    if (trayIcon && trayIcon->isVisible()) {
        hide();
        event->ignore();
    } else {
        event->accept();
    }
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
}

void MainWindow::hideEvent(QHideEvent *event)
{
    QMainWindow::hideEvent(event);
}

Qt::Edges MainWindow::resizeEdgesAt(const QPointF &position) const
{
    if (isFullscreen || isFullScreen() || isMaximized())
        return {};

    constexpr int grip = 6;
    Qt::Edges edges;
    if (position.x() < grip)
        edges |= Qt::LeftEdge;
    else if (position.x() >= width() - grip)
        edges |= Qt::RightEdge;
    if (position.y() < grip)
        edges |= Qt::TopEdge;
    else if (position.y() >= height() - grip)
        edges |= Qt::BottomEdge;
    return edges;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Enter) {
        auto *widget = qobject_cast<QWidget *>(watched);
        if (widget && widget != this && isAncestorOf(widget))
            unsetCursor();
    } else if (watched == this && event->type() == QEvent::Leave) {
        unsetCursor();
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !isFullscreen && !isMaximized()) {
        QWindow *window = windowHandle();
        const Qt::Edges edges = resizeEdgesAt(event->position());
        if (edges && window && window->startSystemResize(edges)) {
            event->accept();
            return;
        }

        QWidget *child = childAt(event->position().toPoint());
        if (child == titleBar || child == titleLabel) {
            const bool systemMove = window && window->startSystemMove();
            if (!systemMove && !usesWayland()) {
                dragging = true;
                dragPosition = event->globalPosition().toPoint() - frameGeometry().topLeft();
            }
            event->accept();
            return;
        }
    }
    QMainWindow::mousePressEvent(event);
}

void MainWindow::mouseMoveEvent(QMouseEvent *event)
{
    if (dragging && (event->buttons() & Qt::LeftButton) && !isFullscreen) {
        move(event->globalPosition().toPoint() - dragPosition);
        event->accept();
        return;
    }
    const Qt::Edges edges = resizeEdgesAt(event->position());
    switch (edges.toInt()) {
    case Qt::TopEdge | Qt::LeftEdge:
    case Qt::BottomEdge | Qt::RightEdge:
        setCursor(Qt::SizeFDiagCursor);
        break;
    case Qt::TopEdge | Qt::RightEdge:
    case Qt::BottomEdge | Qt::LeftEdge:
        setCursor(Qt::SizeBDiagCursor);
        break;
    case Qt::LeftEdge:
    case Qt::RightEdge:
        setCursor(Qt::SizeHorCursor);
        break;
    case Qt::TopEdge:
    case Qt::BottomEdge:
        setCursor(Qt::SizeVerCursor);
        break;
    default:
        unsetCursor();
        break;
    }
    QMainWindow::mouseMoveEvent(event);
    if (isFullscreen) {
        controlsVisible = true;
        updateControlsVisibility();
        controlsTimer->start();
    }
}

void MainWindow::mouseReleaseEvent(QMouseEvent *event)
{
    unsetCursor();
    if (dragging && event->button() == Qt::LeftButton) {
        dragging = false;
        event->accept();
        return;
    }
    QMainWindow::mouseReleaseEvent(event);
}

void MainWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !isFullscreen) {
        QWidget *child = childAt(event->position().toPoint());
        if (child == titleBar || child == titleLabel) {
            onMaximizeClicked();
            event->accept();
            return;
        }
    }
    QMainWindow::mouseDoubleClickEvent(event);
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Space:
        onPlayPauseClicked();
        break;
    case Qt::Key_F:
        onFullscreenClicked();
        break;
    case Qt::Key_Escape:
        if (isFullscreen) {
            onFullscreenClicked();
        }
        break;
    case Qt::Key_Left:
        playerController->seek(playerController->getPosition() - 5);
        break;
    case Qt::Key_Right:
        playerController->seek(playerController->getPosition() + 5);
        break;
    case Qt::Key_Up:
        volumeSlider->setValue(volumeSlider->value() + 5);
        break;
    case Qt::Key_Down:
        volumeSlider->setValue(volumeSlider->value() - 5);
        break;
    case Qt::Key_M:
        onMuteClicked();
        break;
    case Qt::Key_O:
        onOpenFile();
        break;
    case Qt::Key_S:
        onLoadSubtitles();
        break;
    default:
        QMainWindow::keyPressEvent(event);
        break;
    }
}

void MainWindow::wheelEvent(QWheelEvent *event)
{
    if (event->angleDelta().y() > 0) {
        volumeSlider->setValue(volumeSlider->value() + 5);
    } else {
        volumeSlider->setValue(volumeSlider->value() - 5);
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::WindowStateChange && clockLabel) {
        unsetCursor();
        maxButton->setIcon(chromeIcon(isMaximized() ? RestoreIcon : MaximizeIcon));
        updateChromeLayout();
        update();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (clockLabel)
        updateChromeLayout();
    update();
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    // Update layout if necessary
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    QMainWindow::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1);
    if (isMaximized() || isFullscreen) {
        painter.fillRect(rect(), QColor("#10101f"));
        return;
    }

    const qreal radius = qBound(16.0, qMin(width() / 1448.0, height() / 1086.0) * 30, 45.0);
    QPainterPath shape;
    shape.addRoundedRect(frame, radius, radius);
    QLinearGradient chrome(0, 0, 0, height());
    chrome.setColorAt(0, QColor("#161426"));
    chrome.setColorAt(0.10, QColor("#0c0b23"));
    chrome.setColorAt(0.82, QColor("#090c22"));
    chrome.setColorAt(1, QColor("#18142c"));
    painter.fillPath(shape, chrome);
    painter.save();
    painter.setClipPath(shape);
    QRadialGradient glow(QPointF(width() * 0.55, height() * 1.15), width() * 0.50);
    glow.setColorAt(0, QColor(31, 57, 137, 145));
    glow.setColorAt(1, QColor(31, 57, 137, 0));
    painter.fillRect(frame, glow);
    painter.restore();
    QLinearGradient rim(0, height() * 0.13, width(), height() * 1.30);
    rim.setColorAt(0, QColor("#5852ed"));
    rim.setColorAt(0.24, QColor("#8c63ff"));
    rim.setColorAt(0.42, QColor("#a23af0"));
    rim.setColorAt(0.53, QColor("#50417d"));
    rim.setColorAt(0.70, QColor("#4284ff"));
    rim.setColorAt(1, QColor("#7e24c5"));
    painter.setPen(QPen(QColor(113, 64, 216, 70), 3.5));
    painter.drawPath(shape);
    painter.setPen(QPen(rim, 1.5));
    painter.drawPath(shape);
}

// Slot implementations
void MainWindow::onPlayPauseClicked()
{
    playerController->play();
}

void MainWindow::onStopClicked()
{
    playerController->stop();
}

void MainWindow::onNextClicked()
{
    playerController->next();
}

void MainWindow::onPreviousClicked()
{
    playerController->previous();
}

void MainWindow::onSeek(int position)
{
    playerController->seek(static_cast<double>(position));
}

void MainWindow::onVolumeChanged(int volume)
{
    playerController->setVolume(volume);
}

void MainWindow::onMuteClicked()
{
    muted = !muted;
    playerController->setMute(muted);
    muteButton->setIcon(chromeIcon(muted ? MutedIcon : VolumeIcon));
    const auto label = muted ? tr("Activar sonido") : tr("Silenciar");
    muteButton->setToolTip(label);
    muteButton->setAccessibleName(label);
}

void MainWindow::onFullscreenClicked()
{
    if (isFullscreen) {
        showNormal();
        isFullscreen = false;
        controlsVisible = true;
        updateControlsVisibility();
        controlsTimer->stop();
    } else {
        showFullScreen();
        isFullscreen = true;
        controlsVisible = true;
        updateControlsVisibility();
        controlsTimer->start();
    }
}

void MainWindow::onOpenFile()
{
    QFileDialog dialog(this, "Abrir archivo de video", QDir::homePath());
    dialog.setNameFilter("Archivos de video (*.mp4 *.avi *.mkv *.mov *.wmv *.flv *.webm);;Archivos de audio (*.mp3 *.wav *.flac *.aac *.ogg);;Todos los archivos (*)");
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setOption(QFileDialog::DontUseNativeDialog);

    if (dialog.exec() == QDialog::Accepted) {
        QStringList files = dialog.selectedFiles();
        if (!files.isEmpty()) {
            playerController->openFile(files.first());
        }
    }
}

void MainWindow::onOpenUrl()
{
    const QUrl clipboardUrl(QApplication::clipboard()->text().trimmed(), QUrl::StrictMode);
    QString initialText;
    if (clipboardUrl.isValid() && !clipboardUrl.host().isEmpty()) {
        initialText = clipboardUrl.toString(QUrl::FullyEncoded);
    }

    bool accepted = false;
    const QString url = QInputDialog::getText(this, tr("Abrir enlace de video"),
        tr("Pega el enlace del video o de la transmisión:"),
        QLineEdit::Normal, initialText, &accepted);
    if (accepted) {
        playerController->openUrl(url);
    }
}

void MainWindow::onLoadSubtitles()
{
    QFileDialog dialog(this, "Cargar subtítulos", QDir::homePath());
    dialog.setNameFilter("Archivos de subtítulos (*.srt *.ass *.ssa);;Todos los archivos (*)");
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setOption(QFileDialog::DontUseNativeDialog);

    if (dialog.exec() == QDialog::Accepted) {
        QStringList files = dialog.selectedFiles();
        if (!files.isEmpty()) {
            playerController->loadSubtitles(files.first());
        }
    }
}

void MainWindow::onSettings()
{
    onSubtitleSettings();
}

void MainWindow::onAbout()
{
    QDialog dlg(this);
    dlg.setWindowTitle("Acerca de Stellar Player");
    dlg.setFixedSize(420, 360);

    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setAlignment(Qt::AlignCenter);

    QLabel *img = new QLabel(&dlg);
    img->setPixmap(QPixmap(":/icons/StellarPlayerAbout.png").scaled(380, 200, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    img->setAlignment(Qt::AlignCenter);
    lay->addWidget(img);

    QLabel *txt = new QLabel(tr("Stellar Player v%1\n\nUn reproductor de video moderno.\nConstruido con Qt 6 y libmpv.")
        .arg(QApplication::applicationVersion()), &dlg);
    txt->setAlignment(Qt::AlignCenter);
    txt->setStyleSheet("font-size: 13px; color: #ccc;");
    lay->addWidget(txt);

    QPushButton *btn = new QPushButton("Cerrar", &dlg);
    btn->setFixedWidth(100);
    connect(btn, &QPushButton::clicked, &dlg, &QDialog::accept);
    QHBoxLayout *btnLay = new QHBoxLayout();
    btnLay->setAlignment(Qt::AlignCenter);
    btnLay->addWidget(btn);
    lay->addLayout(btnLay);

    dlg.exec();
}

void MainWindow::onTrayActivated(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::DoubleClick) {
        show();
        activateWindow();
    }
}

void MainWindow::onControlsTimeout()
{
    if (isFullscreen) {
        controlsVisible = false;
        updateControlsVisibility();
    }
}

void MainWindow::onPlayerStateChanged()
{
    playPauseButton->setIcon(chromeIcon(mpvWidget->isPlaying() ? PauseIcon : PlayIcon));
}

void MainWindow::onDurationChanged(double duration)
{
    updatingSlider = true;
    progressSlider->setRange(0, static_cast<int>(duration));
    updatingSlider = false;
    updateTimeLabels();
}

void MainWindow::onPositionChanged(double position)
{
    if (!seeking) {
        updatingSlider = true;
        progressSlider->setValue(static_cast<int>(position));
        updatingSlider = false;
    }
    updateTimeLabels();

    double dur = playerController ? playerController->getDuration() : 0;
    double remain = dur - position;
    if (remain > 0) {
        int rh = static_cast<int>(remain) / 3600;
        int rm = (static_cast<int>(remain) % 3600) / 60;
        int rs = static_cast<int>(remain) % 60;
        if (rh > 0)
            remainingLabel->setText(QString("-%1:%2:%3")
                .arg(rh, 2, 10, QChar('0'))
                .arg(rm, 2, 10, QChar('0'))
                .arg(rs, 2, 10, QChar('0')));
        else
            remainingLabel->setText(QString("-%1:%2")
                .arg(rm, 2, 10, QChar('0'))
                .arg(rs, 2, 10, QChar('0')));
    } else {
        remainingLabel->setText("");
    }
}

void MainWindow::onPlayerError(const QString &error)
{
    statusBar()->showMessage("Error: " + error, 8000);
    qWarning() << "Player error:" << error;
}

// Additional slots for menu actions
void MainWindow::onSubtitleSettings()
{
    subtitleDialog->exec();
}

void MainWindow::onAlwaysOnTopToggled(bool checked)
{
    Qt::WindowFlags flags = windowFlags();
    if (checked) {
        flags |= Qt::WindowStaysOnTopHint;
    } else {
        flags &= ~Qt::WindowStaysOnTopHint;
    }
    setWindowFlags(flags);
    show();
}

void MainWindow::onMinimizeClicked()
{
    showMinimized();
}

void MainWindow::onMaximizeClicked()
{
    if (isMaximized()) {
        showNormal();
    } else {
        showMaximized();
    }
}

void MainWindow::onCloseClicked()
{
    qApp->quit();
}
