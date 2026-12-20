#include "ui/main_window.h"

#include "io/exporter.h"
#include "io/project_file.h"
#include "ui/dialogs.h"
#include "ui/mixer_view.h"
#include "ui/piano_roll.h"
#include "ui/settings_utils.h"
#include "ui/theme.h"

#include <QAction>
#include <QAbstractItemView>
#include <QApplication>
#include <QFont>
#include <QLineEdit>
#include <QMenu>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDir>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QPoint>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QProgressDialog>
#include <QPainter>
#include <QRandomGenerator>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QSettings>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace lcms {

namespace {

QPushButton *makeButton(const QString &text, const char *kind = nullptr)
{
    auto *button = new QPushButton(text);
    button->setMinimumHeight(34);
    button->setCursor(Qt::PointingHandCursor);
    if (kind)
        button->setProperty("kind", kind);
    return button;
}

// Never rewrite a project's instrument selection just because the current SoundFont lacks it.
// Preserve the musical intent and report unavailable presets to the user instead.
QStringList unavailableTrackPresets(const Song &song, const std::vector<PresetInfo> &presets)
{
    QStringList unavailable;
    if (presets.empty()) {
        for (const Track &track : song.tracks) {
            unavailable.push_back(QStringLiteral("%1 (banco %2, programa %3)")
                                      .arg(track.name).arg(track.bank).arg(track.preset));
        }
        return unavailable;
    }

    for (const Track &track : song.tracks) {
        const bool found = std::any_of(presets.begin(), presets.end(), [&track](const PresetInfo &p) {
            return p.bank == track.bank && p.preset == track.preset;
        });
        if (!found) {
            unavailable.push_back(QStringLiteral("%1 (banco %2, programa %3)")
                                      .arg(track.name).arg(track.bank).arg(track.preset));
        }
    }
    return unavailable;
}

void warnUnavailableTrackPresets(QWidget *parent, const Song &song,
                                 const std::vector<PresetInfo> &presets)
{
    const QStringList unavailable = unavailableTrackPresets(song, presets);
    if (unavailable.isEmpty())
        return;

    QMessageBox::warning(
        parent, QStringLiteral("Instrumentos no disponibles"),
        QStringLiteral("El proyecto conserva sus instrumentos originales, pero el SoundFont actual "
                       "no contiene estos programas. Esas pistas no sonarán hasta cargar un SoundFont "
                       "que los incluya:\n\n%1")
            .arg(unavailable.join(QLatin1Char('\n'))));
}

class PianoKeyboardOverlay final : public QWidget {
public:
    PianoKeyboardOverlay(PianoRoll *roll, QScrollArea *scrollArea)
        : QWidget(scrollArea->viewport()), m_roll(roll), m_scrollArea(scrollArea)
    {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        m_scrollArea->viewport()->installEventFilter(this);
        connect(m_scrollArea->horizontalScrollBar(), &QScrollBar::valueChanged,
                this, [this] { syncPosition(); });
        connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged,
                this, [this] { syncPosition(); });
        connect(m_scrollArea->horizontalScrollBar(), &QScrollBar::rangeChanged,
                this, [this] { syncPosition(); });
        connect(m_scrollArea->verticalScrollBar(), &QScrollBar::rangeChanged,
                this, [this] { syncPosition(); });
        connect(m_roll, &PianoRoll::extentChanged, this, [this] { syncPosition(); });
        show();
        syncPosition();
    }

    void syncPosition()
    {
        if (!m_roll || !m_scrollArea)
            return;
        QWidget *viewport = m_scrollArea->viewport();
        if (m_roll->verticalMode()) {
            setGeometry(-m_scrollArea->horizontalScrollBar()->value(),
                        viewport->height() - m_roll->keyboardOverlayHeight(),
                        m_roll->keyboardOverlayWidth(), m_roll->keyboardOverlayHeight());
        } else {
            setGeometry(0, -m_scrollArea->verticalScrollBar()->value(),
                        m_roll->keyboardOverlayWidth(), m_roll->keyboardOverlayHeight());
        }
        raise();
        update();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_scrollArea->viewport() && event->type() == QEvent::Resize) {
            if (m_roll->verticalMode())
                m_roll->setVerticalMode(true, m_scrollArea->viewport()->width());
            syncPosition();
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (!m_roll)
            return;
        QPainter painter(this);
        m_roll->paintKeyboardOverlay(painter);
    }

private:
    PianoRoll *m_roll = nullptr;
    QScrollArea *m_scrollArea = nullptr;
};

class PianoTimeRulerOverlay final : public QWidget {
public:
    PianoTimeRulerOverlay(PianoRoll *roll, QScrollArea *scrollArea)
        : QWidget(scrollArea->viewport()), m_roll(roll), m_scrollArea(scrollArea)
    {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        m_scrollArea->viewport()->installEventFilter(this);
        connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged,
                this, [this] { syncPosition(); });
        connect(m_scrollArea->verticalScrollBar(), &QScrollBar::rangeChanged,
                this, [this] { syncPosition(); });
        connect(m_roll, &PianoRoll::extentChanged, this, [this] { syncPosition(); });
        connect(m_roll, &PianoRoll::rulerChanged, this, [this] { update(); });
        syncPosition();
    }

    void syncPosition()
    {
        if (!m_roll || !m_scrollArea)
            return;
        if (!m_roll->verticalMode()) {
            hide();
            return;
        }
        QWidget *viewport = m_scrollArea->viewport();
        const int visibleHeight = std::max(0, viewport->height() - m_roll->keyboardOverlayHeight());
        setGeometry(0, 0, m_roll->timeRulerOverlayWidth(), visibleHeight);
        show();
        raise();
        update();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_scrollArea->viewport() && event->type() == QEvent::Resize)
            syncPosition();
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (!m_roll || !m_roll->verticalMode())
            return;
        QPainter painter(this);
        m_roll->paintVerticalTimeRuler(painter, m_scrollArea->verticalScrollBar()->value(), height());
    }

private:
    PianoRoll *m_roll = nullptr;
    QScrollArea *m_scrollArea = nullptr;
};

}  // namespace

MainWindow::MainWindow()
    : m_transport(m_audio, m_project, this),
      m_settings(QDir::homePath() + QStringLiteral("/.config/LyndsCorp"), QSettings::IniFormat)
{
    QDir().mkpath(QDir::homePath() + QStringLiteral("/.config"));
    m_settings.setFallbacksEnabled(false);
    m_settings.beginGroup(QStringLiteral("Lynds Corp Music Studio"));
    // Migrate old percent-encoded section headers to LyndsCorp's literal-space format.
    syncLyndsSettings(m_settings);

    setWindowTitle(QStringLiteral("Lynds Corp Music Studio"));
    resize(1450, 920);
    setMinimumSize(1080, 720);
    buildUi();

    connect(&m_project, &Project::songChanged, this, [this] { refreshAll(); });
    connect(&m_project, &Project::modifiedChanged, this, [this](bool) { updateTitle(); });
    connect(&m_transport, &Transport::positionChanged, this, [this](double b) { onPosition(b); });
    connect(&m_transport, &Transport::playingChanged, this, [this](bool) { updateTransportUi(m_transport.position()); });

    const QByteArray geometry = m_settings.value(QStringLiteral("windowGeometry")).toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);

    const bool lightTheme = m_settings.value(QStringLiteral("lightTheme"), false).toBool();
    m_lightMode->blockSignals(true);
    m_lightMode->setChecked(lightTheme);
    m_lightMode->blockSignals(false);
    setStyleSheet(studioStyleSheet(lightTheme));
    m_roll->setLightMode(lightTheme);
    if (m_rollOverlay)
        m_rollOverlay->update();
    if (m_rollTimeOverlay)
        m_rollTimeOverlay->update();

    restoreLastSession();
    refreshAll();

    if (!m_audio.synthReady())
        statusBar()->showMessage(QStringLiteral("No se pudo iniciar FluidSynth. Revisa libfluidsynth."));
    else if (!m_audio.outputReady())
        statusBar()->showMessage(QStringLiteral("Sin salida de audio: %1").arg(m_audio.outputError()));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!confirmDiscard()) {
        event->ignore();
        return;
    }
    m_transport.stop();
    m_settings.setValue(QStringLiteral("windowGeometry"), saveGeometry());
    syncLyndsSettings(m_settings);
    QMainWindow::closeEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_trackList && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace) {
            removeTrack();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(16, 12, 16, 10);
    root->setSpacing(10);

    // ---- Header: file and edit actions ----
    auto *header = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("Lynds Corp Music Studio"));
    QFont titleFont = title->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    title->setFont(titleFont);
    header->addWidget(title);
    m_soundFontStatus = new QLabel(QStringLiteral("Sin SoundFont"));
    m_soundFontStatus->setObjectName(QStringLiteral("mutedLabel"));
    header->addWidget(m_soundFontStatus, 1);

    auto *newBtn = makeButton(QStringLiteral("Nuevo"));
    auto *sfBtn = makeButton(QStringLiteral("Abrir SF2"), "primary");
    auto *openBtn = makeButton(QStringLiteral("Abrir .lcms"));
    auto *saveBtn = makeButton(QStringLiteral("Guardar"));
    auto *saveAsBtn = makeButton(QStringLiteral("Guardar como"));
    auto *exportBtn = makeButton(QStringLiteral("Exportar…"), "success");

    m_undoAction = m_project.undoStack()->createUndoAction(this);
    m_undoAction->setShortcut(QKeySequence::Undo);
    m_redoAction = m_project.undoStack()->createRedoAction(this);
    m_redoAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    addAction(m_undoAction);
    addAction(m_redoAction);
    auto *undoBtn = makeButton(QStringLiteral("↶ Deshacer"));
    auto *redoBtn = makeButton(QStringLiteral("↷ Rehacer"));
    connect(undoBtn, &QPushButton::clicked, m_undoAction, &QAction::trigger);
    connect(redoBtn, &QPushButton::clicked, m_redoAction, &QAction::trigger);
    connect(m_undoAction, &QAction::changed, undoBtn, [undoBtn, this] {
        undoBtn->setEnabled(m_undoAction->isEnabled());
        undoBtn->setToolTip(m_undoAction->text());
    });
    connect(m_redoAction, &QAction::changed, redoBtn, [redoBtn, this] {
        redoBtn->setEnabled(m_redoAction->isEnabled());
        redoBtn->setToolTip(m_redoAction->text());
    });

    for (QWidget *w : {static_cast<QWidget *>(newBtn), static_cast<QWidget *>(sfBtn), static_cast<QWidget *>(openBtn),
                       static_cast<QWidget *>(saveBtn), static_cast<QWidget *>(saveAsBtn), static_cast<QWidget *>(undoBtn),
                       static_cast<QWidget *>(redoBtn), static_cast<QWidget *>(exportBtn)})
        header->addWidget(w);
    m_lightMode = new QCheckBox(QStringLiteral("Modo claro"));
    m_lightMode->setToolTip(QStringLiteral("Cambiar entre tema claro y oscuro"));
    header->addWidget(m_lightMode);
    connect(m_lightMode, &QCheckBox::toggled, this, [this](bool light) {
        setStyleSheet(studioStyleSheet(light));
        if (m_roll)
            m_roll->setLightMode(light);
        if (m_rollOverlay)
            m_rollOverlay->update();
        if (m_rollTimeOverlay)
            m_rollTimeOverlay->update();
        m_settings.setValue(QStringLiteral("lightTheme"), light);
        syncLyndsSettings(m_settings);
    });
    root->addLayout(header);

    connect(newBtn, &QPushButton::clicked, this, [this] { newProject(); });
    connect(sfBtn, &QPushButton::clicked, this, [this] { chooseSoundFont(); });
    connect(openBtn, &QPushButton::clicked, this, [this] { openProject(); });
    connect(saveBtn, &QPushButton::clicked, this, [this] { saveProject(false); });
    connect(saveAsBtn, &QPushButton::clicked, this, [this] { saveProject(true); });
    auto *exportMenu = new QMenu(exportBtn);
    exportMenu->addAction(QStringLiteral("Audio…"), this, [this] { exportAudioDialog(); });
    exportMenu->addAction(QStringLiteral("Vídeo piano…"), this, [this] { exportVideoDialog(); });
    exportMenu->addAction(QStringLiteral("MIDI…"), this, [this] { exportMidiDialog(); });
    exportMenu->addAction(QStringLiteral("Lista de notas CSV…"), this, [this] { exportCsvDialog(); });
    exportBtn->setMenu(exportMenu);

    // ---- Transport ----
    auto *transport = new QHBoxLayout;
    transport->setSpacing(8);
    m_playButton = makeButton(QStringLiteral("▶ Reproducir"), "success");
    auto *stopBtn = makeButton(QStringLiteral("⏹ Parar"));
    auto *startBtn = makeButton(QStringLiteral("⏮"));
    auto *backBtn = makeButton(QStringLiteral("⏪"));
    auto *fwdBtn = makeButton(QStringLiteral("⏩"));
    startBtn->setToolTip(QStringLiteral("Volver al principio"));
    backBtn->setToolTip(QStringLiteral("Retroceder un compás"));
    fwdBtn->setToolTip(QStringLiteral("Avanzar un compás"));
    for (QWidget *w : {static_cast<QWidget *>(m_playButton), static_cast<QWidget *>(stopBtn), static_cast<QWidget *>(startBtn),
                       static_cast<QWidget *>(backBtn), static_cast<QWidget *>(fwdBtn)})
        transport->addWidget(w);
    connect(m_playButton, &QPushButton::clicked, this, [this] { togglePlayback(); });
    connect(stopBtn, &QPushButton::clicked, this, [this] { m_transport.stop(); });
    connect(startBtn, &QPushButton::clicked, this, [this] { m_transport.seek(0.0); });
    connect(backBtn, &QPushButton::clicked, this, [this] { m_transport.jumpBars(-1); });
    connect(fwdBtn, &QPushButton::clicked, this, [this] { m_transport.jumpBars(1); });

    transport->addSpacing(12);
    transport->addWidget(new QLabel(QStringLiteral("Tempo")));
    m_tempo = new QSpinBox;
    m_tempo->setRange(30, 300);
    m_tempo->setSuffix(QStringLiteral(" BPM"));
    m_tempo->setFixedWidth(110);
    transport->addWidget(m_tempo);
    connect(m_tempo, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) { onTempoChanged(v); });

    m_loop = new QCheckBox(QStringLiteral("Bucle"));
    transport->addWidget(m_loop);
    connect(m_loop, &QCheckBox::toggled, this, [this](bool on) {
        if (m_project.song().loop != on)
            m_project.edit(QStringLiteral("Bucle"), [on](Song &s) { s.loop = on; return true; });
    });

    transport->addSpacing(10);
    transport->addWidget(new QLabel(QStringLiteral("Master")));
    m_masterVolume = new QSlider(Qt::Horizontal);
    m_masterVolume->setRange(0, 100);
    m_masterVolume->setFixedWidth(130);
    transport->addWidget(m_masterVolume);
    m_volumeValue = new QLabel;
    m_volumeValue->setMinimumWidth(42);
    transport->addWidget(m_volumeValue);
    connect(m_masterVolume, &QSlider::sliderPressed, this, [this] { m_project.beginDrag(); });
    connect(m_masterVolume, &QSlider::sliderReleased, this, [this] { m_project.commitDrag(QStringLiteral("Volumen general")); });
    connect(m_masterVolume, &QSlider::valueChanged, this, [this](int v) {
        const double vol = v / 100.0;
        if (std::abs(m_project.song().volume - vol) < 1e-9)
            return;
        if (m_masterVolume->isSliderDown())
            m_project.updateDrag([vol](Song &s) { s.volume = vol; });
        else
            m_project.edit(QStringLiteral("Volumen general"), [vol](Song &s) { s.volume = vol; return true; });
    });

    auto *effectsBtn = makeButton(QStringLiteral("Efectos"));
    transport->addWidget(effectsBtn);
    connect(effectsBtn, &QPushButton::clicked, this, [this] {
        m_project.beginDrag();
        editEffects(this, m_project.song().effects, [this](const Effects &fx) {
            m_project.updateDrag([fx](Song &s) { s.effects = fx; });
        });
        m_project.commitDrag(QStringLiteral("Efectos"));
    });

    transport->addStretch();
    m_snap = new QComboBox;
    m_snap->addItem(QStringLiteral("Cuadrícula 1/4"), 0.25);
    m_snap->addItem(QStringLiteral("Cuadrícula 1/8"), 0.125);
    m_snap->addItem(QStringLiteral("Cuadrícula 1/16"), 0.0625);
    m_snap->setFixedWidth(180);
    transport->addWidget(m_snap);
    root->addLayout(transport);

    // ---- Timeline: position in seconds ----
    auto *timeline = new QHBoxLayout;
    auto *hint = new QLabel(QStringLiteral("Posición"));
    hint->setObjectName(QStringLiteral("mutedLabel"));
    timeline->addWidget(hint);
    m_timeLabel = new QLabel;
    m_timeLabel->setMinimumWidth(230);
    timeline->addWidget(m_timeLabel);
    m_positionSlider = new QSlider(Qt::Horizontal);
    m_positionSlider->setRange(0, 10000);
    m_positionSlider->setToolTip(QStringLiteral("Arrastra para buscar cualquier punto de la canción"));
    timeline->addWidget(m_positionSlider, 1);
    m_totalLabel = new QLabel;
    m_totalLabel->setMinimumWidth(110);
    timeline->addWidget(m_totalLabel);
    root->addLayout(timeline);
    connect(m_positionSlider, &QSlider::sliderMoved, this, [this](int v) {
        m_transport.seek(songLengthBeats(m_project.song()) * v / 10000.0);
    });

    // ---- Main split: side panel + editor ----
    auto *splitter = new QSplitter(Qt::Horizontal);
    splitter->setChildrenCollapsible(false);

    auto *side = new QWidget;
    side->setMinimumWidth(280);
    side->setMaximumWidth(360);
    auto *sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(0, 0, 8, 0);

    auto *sfBox = new QFrame;
    sfBox->setObjectName(QStringLiteral("panel"));
    auto *sfLayout = new QVBoxLayout(sfBox);
    auto *sfTitle = new QLabel(QStringLiteral("SoundFont"));
    sfTitle->setObjectName(QStringLiteral("sectionTitle"));
    sfLayout->addWidget(sfTitle);
    m_soundFontName = new QLabel(QStringLiteral("Todavía no has cargado ningún SF2."));
    m_soundFontName->setWordWrap(true);
    m_soundFontName->setObjectName(QStringLiteral("mutedLabel"));
    sfLayout->addWidget(m_soundFontName);
    auto *browseBtn = makeButton(QStringLiteral("Explorar instrumentos"), "primary");
    sfLayout->addWidget(browseBtn);
    sideLayout->addWidget(sfBox);
    connect(browseBtn, &QPushButton::clicked, this, [this] { chooseInstrument(); });

    auto *trackHeader = new QHBoxLayout;
    auto *trackTitle = new QLabel(QStringLiteral("Pistas"));
    trackTitle->setObjectName(QStringLiteral("sectionTitle"));
    trackHeader->addWidget(trackTitle);
    trackHeader->addStretch();
    sideLayout->addLayout(trackHeader);

    m_trackList = new QListWidget;
    m_trackList->setMinimumHeight(170);
    m_trackList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_trackList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_trackList->setToolTip(QStringLiteral("Ctrl + click para seleccionar varias pistas. Click derecho para ver acciones."));
    m_trackList->installEventFilter(this);
    sideLayout->addWidget(m_trackList, 1);
    connect(m_trackList, &QListWidget::currentRowChanged, this, [this](int row) { selectTrack(row); });
    connect(m_trackList, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &position) { showTrackContextMenu(position); });

    auto *trackButtons = new QHBoxLayout;
    auto *addBtn = makeButton(QStringLiteral("Añadir"), "primary");
    auto *dupBtn = makeButton(QStringLiteral("Duplicar"));
    auto *delBtn = makeButton(QStringLiteral("🗑️"), "danger");
    trackButtons->addWidget(addBtn);
    trackButtons->addWidget(dupBtn);
    trackButtons->addWidget(delBtn);
    sideLayout->addLayout(trackButtons);
    connect(addBtn, &QPushButton::clicked, this, [this] { addTrack(); });
    connect(dupBtn, &QPushButton::clicked, this, [this] { duplicateTrack(); });
    connect(delBtn, &QPushButton::clicked, this, [this] { removeTrack(); });

    auto *trackBox = new QFrame;
    trackBox->setObjectName(QStringLiteral("panel"));
    auto *trackLayout = new QVBoxLayout(trackBox);
    m_trackName = new QLabel;
    m_trackName->setWordWrap(true);
    trackLayout->addWidget(m_trackName);
    m_trackInstrument = new QLabel;
    m_trackInstrument->setObjectName(QStringLiteral("mutedLabel"));
    m_trackInstrument->setWordWrap(true);
    trackLayout->addWidget(m_trackInstrument);
    auto *instrumentRow = new QHBoxLayout;
    auto *chooseBtn = makeButton(QStringLiteral("Elegir"), "primary");
    auto *randomBtn = makeButton(QStringLiteral("Aleatorio"));
    instrumentRow->addWidget(chooseBtn);
    instrumentRow->addWidget(randomBtn);
    trackLayout->addLayout(instrumentRow);
    connect(chooseBtn, &QPushButton::clicked, this, [this] { chooseInstrument(); });
    connect(randomBtn, &QPushButton::clicked, this, [this] { randomInstrument(); });
    auto *renameBtn = makeButton(QStringLiteral("Renombrar"));
    trackLayout->addWidget(renameBtn);
    connect(renameBtn, &QPushButton::clicked, this, [this] { renameTrack(); });
    auto *flags = new QHBoxLayout;
    m_trackMute = new QCheckBox(QStringLiteral("Silenciar pista"));
    m_trackSolo = new QCheckBox(QStringLiteral("Solo"));
    flags->addWidget(m_trackMute);
    flags->addWidget(m_trackSolo);
    trackLayout->addLayout(flags);
    connect(m_trackMute, &QCheckBox::toggled, this, [this](bool on) {
        const std::vector<int> indices = selectedTrackIndices();
        m_project.edit(on ? QStringLiteral("Silenciar pistas") : QStringLiteral("Activar pistas"),
                       [indices, on](Song &song) {
            bool changed = false;
            for (int index : indices) {
                if (index >= 0 && index < static_cast<int>(song.tracks.size()) &&
                    song.tracks[static_cast<std::size_t>(index)].muted != on) {
                    song.tracks[static_cast<std::size_t>(index)].muted = on;
                    changed = true;
                }
            }
            return changed;
        });
    });
    connect(m_trackSolo, &QCheckBox::toggled, this, [this](bool on) {
        const std::vector<int> indices = selectedTrackIndices();
        m_project.edit(QStringLiteral("Solo de pistas"), [indices, on](Song &song) {
            bool changed = false;
            for (int index : indices) {
                if (index >= 0 && index < static_cast<int>(song.tracks.size()) &&
                    song.tracks[static_cast<std::size_t>(index)].solo != on) {
                    song.tracks[static_cast<std::size_t>(index)].solo = on;
                    changed = true;
                }
            }
            return changed;
        });
    });
    sideLayout->addWidget(trackBox);


    // ---- Editor tabs ----
    auto *tabs = new QTabWidget;
    auto *compPage = new QWidget;
    auto *compLayout = new QVBoxLayout(compPage);
    compLayout->setContentsMargins(8, 8, 8, 8);
    auto *rollToolbar = new QHBoxLayout;
    rollToolbar->addWidget(new QLabel(QStringLiteral("Vista del piano:")));
    m_rollMode = new QComboBox;
    m_rollMode->addItem(QStringLiteral("Horizontal · piano roll"), false);
    m_rollMode->addItem(QStringLiteral("Vertical · teclado"), true);
    rollToolbar->addWidget(m_rollMode);
    rollToolbar->addSpacing(12);
    rollToolbar->addWidget(new QLabel(QStringLiteral("Nombres:")));
    m_noteNaming = new QComboBox;
    m_noteNaming->addItem(QStringLiteral("Sostenidos · Do♯, Re♯, Fa♯…"), false);
    m_noteNaming->addItem(QStringLiteral("Solfeo cromático · Di, Ri, Fi…"), true);
    m_noteNaming->setToolTip(QStringLiteral(
        "Solfeo cromático: los sostenidos se llaman Di, Ri, Fi, Si y Li. "
        "Si aparece dos veces: para Sol♯ y para la nota natural Si."));
    const bool useChromaticNames =
        m_settings.value(QStringLiteral("noteNaming"), QStringLiteral("standard")).toString()
        == QStringLiteral("chromatic");
    m_noteNaming->setCurrentIndex(useChromaticNames ? 1 : 0);
    rollToolbar->addWidget(m_noteNaming);
    rollToolbar->addStretch(1);
    compLayout->addLayout(rollToolbar);

    m_roll = new PianoRoll(m_project);
    m_roll->setAlternativeNoteNames(m_noteNaming->currentData().toBool());
    auto *rollScroll = new QScrollArea;
    rollScroll->setWidget(m_roll);
    rollScroll->setWidgetResizable(false);
    rollScroll->setFrameShape(QFrame::NoFrame);
    // The full MIDI range is taller than the viewport. Start around the normal
    // melodic register instead of showing only the very highest MIDI notes.
    QTimer::singleShot(0, rollScroll, [rollScroll] {
        rollScroll->verticalScrollBar()->setValue((kHighestPitch - 84) * 15);
    });
    m_rollOverlay = new PianoKeyboardOverlay(m_roll, rollScroll);
    m_rollTimeOverlay = new PianoTimeRulerOverlay(m_roll, rollScroll);
    connect(m_noteNaming, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        const bool chromatic = m_noteNaming->itemData(index).toBool();
        m_settings.setValue(QStringLiteral("noteNaming"),
                            chromatic ? QStringLiteral("chromatic") : QStringLiteral("standard"));
        m_roll->setAlternativeNoteNames(chromatic);
        if (m_rollOverlay)
            m_rollOverlay->update();
        if (m_rollTimeOverlay)
            m_rollTimeOverlay->update();
        updateNotePanel();
    });
    connect(m_rollMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this, rollScroll](int index) {
        const bool vertical = m_rollMode->itemData(index).toBool();
        m_roll->setVerticalMode(vertical, rollScroll->viewport()->width());
        rollScroll->horizontalScrollBar()->setValue(0);
        rollScroll->verticalScrollBar()->setValue(vertical ? 0 : (kHighestPitch - 84) * 15);
        if (auto *overlay = dynamic_cast<PianoKeyboardOverlay *>(m_rollOverlay))
            overlay->syncPosition();
    });
    compLayout->addWidget(rollScroll, 1);

    auto *noteRow = new QHBoxLayout;
    m_noteInfo = new QLabel;
    m_noteInfo->setMinimumWidth(300);
    noteRow->addWidget(m_noteInfo);
    noteRow->addWidget(new QLabel(QStringLiteral("Velocidad")));
    m_velocity = new QSpinBox;
    m_velocity->setRange(1, 127);
    noteRow->addWidget(m_velocity);
    m_muteNoteButton = makeButton(QStringLiteral("Silenciar nota"));
    m_quantizeButton = makeButton(QStringLiteral("Cuantizar"));
    m_duplicateNoteButton = makeButton(QStringLiteral("Duplicar nota"));
    m_deleteNoteButton = makeButton(QStringLiteral("Borrar nota"), "danger");
    for (QWidget *w : {static_cast<QWidget *>(m_muteNoteButton), static_cast<QWidget *>(m_quantizeButton),
                       static_cast<QWidget *>(m_duplicateNoteButton), static_cast<QWidget *>(m_deleteNoteButton)})
        noteRow->addWidget(w);
    compLayout->addLayout(noteRow);
    tabs->addTab(compPage, QStringLiteral("Composición"));

    m_mixer = new MixerView(m_project);
    tabs->addTab(m_mixer, QStringLiteral("Mezclador"));

    connect(m_roll, &PianoRoll::selectionChanged, this, [this] { updateNotePanel(); });
    connect(m_roll, &PianoRoll::seekRequested, this, [this](double b) { m_transport.seek(b); });
    connect(m_roll, &PianoRoll::playFromRequested, this, [this](double b) { m_transport.playFrom(b); });
    connect(m_roll, &PianoRoll::barRemoveRequested, this, [this](double b) { confirmRemoveBar(b); });
    connect(m_roll, &PianoRoll::addBarRequested, this, [this](double b) { insertBarAt(b); });
    connect(m_roll, &PianoRoll::renameBarRequested, this, [this](int bar) { renameBar(bar); });
    connect(m_mixer, &MixerView::trackSelected, this, [this](int row) { selectTrack(row); });
    connect(m_snap, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        m_roll->setSnap(m_snap->currentData().toDouble());
    });
    connect(m_velocity, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) { m_roll->setSelectedVelocity(v); });
    connect(m_muteNoteButton, &QPushButton::clicked, this, [this] { m_roll->toggleMuteSelectedNote(); });
    connect(m_quantizeButton, &QPushButton::clicked, this, [this] { m_roll->quantizeSelectedNote(); });
    connect(m_duplicateNoteButton, &QPushButton::clicked, this, [this] { m_roll->duplicateSelectedNote(); });
    connect(m_deleteNoteButton, &QPushButton::clicked, this, [this] { m_roll->deleteSelectedNote(); });

    splitter->addWidget(side);
    splitter->addWidget(tabs);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({320, 1080});
    root->addWidget(splitter, 1);

    setCentralWidget(central);
    setStyleSheet(studioStyleSheet());

    // ---- Shortcuts ----
    auto *playShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
    connect(playShortcut, &QShortcut::activated, this, [this] { togglePlayback(); });
    auto *saveShortcut = new QShortcut(QKeySequence::Save, this);
    connect(saveShortcut, &QShortcut::activated, this, [this] { saveProject(false); });
    auto *saveAsShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")), this);
    connect(saveAsShortcut, &QShortcut::activated, this, [this] { saveProject(true); });
    auto *newShortcut = new QShortcut(QKeySequence::New, this);
    connect(newShortcut, &QShortcut::activated, this, [this] { newProject(); });
    auto *openProjectShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")), this);
    connect(openProjectShortcut, &QShortcut::activated, this, [this] { openProject(); });
    auto *openSfShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+O")), this);
    connect(openSfShortcut, &QShortcut::activated, this, [this] { chooseSoundFont(); });
    auto *exportShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+E")), this);
    connect(exportShortcut, &QShortcut::activated, this, [this] { exportAudioDialog(); });
}

void MainWindow::restoreLastSession()
{
    const QString lastProject = m_settings.value(QStringLiteral("lastProjectPath")).toString();
    if (!lastProject.isEmpty() && QFileInfo::exists(lastProject) && openProjectFile(lastProject))
        return;

    Song song = defaultSong();
    const QString lastSf = m_settings.value(QStringLiteral("lastSoundFontPath")).toString();
    if (!lastSf.isEmpty() && QFileInfo::exists(lastSf)) {
        QString error;
        if (loadSoundFontFile(lastSf, &error)) {
            song.soundFontPath = QFileInfo(lastSf).canonicalFilePath();
        }
    }
    m_project.replace(song);
}

Song MainWindow::defaultSong() const
{
    Song song;
    Track t;
    t.name = QStringLiteral("Pista 1");
    t.color = trackColor(0);
    if (!m_presets.empty()) {
        t.bank = m_presets.front().bank;
        t.preset = m_presets.front().preset;
    }
    song.tracks.push_back(t);
    return song;
}

// ---------- Refresh ----------

void MainWindow::refreshAll()
{
    const Song &song = m_project.song();

    m_audio.setGain(static_cast<float>(song.volume));
    m_audio.applyEffects(song.effects);
    for (std::size_t i = 0; i < song.tracks.size(); ++i)
        m_audio.applyTrack(channelForTrack(i), song.tracks[i], trackAudible(song, i));

    updateSoundFontLabels();

    m_tempo->blockSignals(true);
    m_tempo->setValue(static_cast<int>(std::lround(song.bpm)));
    m_tempo->blockSignals(false);
    m_loop->blockSignals(true);
    m_loop->setChecked(song.loop);
    m_loop->blockSignals(false);
    m_masterVolume->blockSignals(true);
    m_masterVolume->setValue(static_cast<int>(std::lround(song.volume * 100.0)));
    m_masterVolume->blockSignals(false);
    m_volumeValue->setText(QStringLiteral("%1%").arg(static_cast<int>(std::lround(song.volume * 100.0))));

    refreshTrackList();
    m_roll->setBpm(song.bpm);
    m_roll->refresh();
    updateTransportUi(m_transport.position());
    updateTitle();
}

void MainWindow::refreshTrackList()
{
    const Song &song = m_project.song();
    m_currentTrack = std::clamp(m_currentTrack, 0, std::max(0, static_cast<int>(song.tracks.size()) - 1));

    std::vector<int> previouslySelected;
    for (QListWidgetItem *item : m_trackList->selectedItems())
        previouslySelected.push_back(m_trackList->row(item));

    m_trackList->blockSignals(true);
    const bool rebuildItems = m_trackList->count() != static_cast<int>(song.tracks.size());
    if (rebuildItems)
        m_trackList->clear();

    for (std::size_t i = 0; i < song.tracks.size(); ++i) {
        const Track &t = song.tracks[i];
        QString flags;
        if (t.muted)
            flags += QStringLiteral("  ·  Mute");
        if (t.solo)
            flags += QStringLiteral("  ·  Solo");
        const QString label = QStringLiteral("%1%2").arg(t.name, flags);
        QListWidgetItem *item = rebuildItems
            ? new QListWidgetItem(label, m_trackList)
            : m_trackList->item(static_cast<int>(i));
        if (!rebuildItems)
            item->setText(label);
        item->setForeground(t.color);
    }

    m_trackList->setCurrentRow(song.tracks.empty() ? -1 : m_currentTrack, QItemSelectionModel::NoUpdate);
    if (rebuildItems) {
        for (int row : previouslySelected) {
            if (row >= 0 && row < m_trackList->count())
                m_trackList->item(row)->setSelected(true);
        }
    }
    if (m_trackList->selectedItems().empty() && m_currentTrack >= 0 && m_currentTrack < m_trackList->count())
        m_trackList->item(m_currentTrack)->setSelected(true);
    m_trackList->blockSignals(false);

    if (m_roll->trackIndex() != m_currentTrack)
        m_roll->setTrack(m_currentTrack);
    updateTrackPanel();
}

void MainWindow::updateTrackPanel()
{
    const Song &song = m_project.song();
    const bool valid = m_currentTrack >= 0 && m_currentTrack < static_cast<int>(song.tracks.size());
    m_trackMute->setEnabled(valid);
    m_trackSolo->setEnabled(valid);
    m_trackMute->blockSignals(true);
    m_trackSolo->blockSignals(true);
    if (!valid) {
        m_trackName->setText(QStringLiteral("Ninguna pista"));
        m_trackInstrument->setText(QString());
        m_trackMute->setChecked(false);
        m_trackSolo->setChecked(false);
    } else {
        const Track &t = song.tracks[static_cast<std::size_t>(m_currentTrack)];
        m_trackName->setText(t.name);
        const auto it = std::find_if(m_presets.begin(), m_presets.end(), [&t](const PresetInfo &p) {
            return p.bank == t.bank && p.preset == t.preset;
        });
        m_trackInstrument->setText(it == m_presets.end()
            ? QStringLiteral("No disponible · Banco %1 · Programa %2").arg(t.bank).arg(t.preset)
            : QStringLiteral("%1 · Banco %2 · Programa %3").arg(it->name).arg(it->bank).arg(it->preset));
        m_trackMute->setChecked(t.muted);
        m_trackSolo->setChecked(t.solo);
    }
    m_trackMute->blockSignals(false);
    m_trackSolo->blockSignals(false);
    updateNotePanel();
}

void MainWindow::updateNotePanel()
{
    const Song &song = m_project.song();
    const int ti = m_currentTrack;
    const int si = m_roll->selectedNote();
    const int selectedCount = static_cast<int>(m_roll->selectedNotes().size());
    const bool valid = ti >= 0 && ti < static_cast<int>(song.tracks.size()) && si >= 0 &&
                       si < static_cast<int>(song.tracks[static_cast<std::size_t>(ti)].notes.size()) &&
                       selectedCount > 0;

    if (!valid) {
        m_noteInfo->setText(QStringLiteral("Ninguna nota seleccionada"));
    } else {
        const Note &n = song.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)];
        if (selectedCount > 1) {
            m_noteInfo->setText(QStringLiteral("%1 notas seleccionadas · edición en grupo")
                                    .arg(selectedCount));
        } else {
            m_noteInfo->setText(QStringLiteral("%1%2 · inicio %3 s · duración %4 s")
                                    .arg(pitchName(n.pitch, m_noteNaming && m_noteNaming->currentData().toBool()))
                                    .arg(n.muted ? QStringLiteral(" (silenciada)") : QString())
                                    .arg(beatsToSeconds(n.start, song.bpm), 0, 'f', 2)
                                    .arg(beatsToSeconds(n.length, song.bpm), 0, 'f', 2));
        }
        m_velocity->blockSignals(true);
        m_velocity->setValue(n.velocity);
        m_velocity->blockSignals(false);
        if (selectedCount > 1) {
            m_muteNoteButton->setText(n.muted ? QStringLiteral("Activar notas") : QStringLiteral("Silenciar notas"));
        } else {
            m_muteNoteButton->setText(n.muted ? QStringLiteral("Activar nota") : QStringLiteral("Silenciar nota"));
        }
    }
    m_velocity->setEnabled(valid);
    m_muteNoteButton->setEnabled(valid);
    m_duplicateNoteButton->setEnabled(valid);
    m_quantizeButton->setEnabled(valid);
    m_deleteNoteButton->setEnabled(valid);
}

void MainWindow::updateTransportUi(double beat)
{
    const Song &song = m_project.song();
    const double end = songLengthBeats(song);
    const double b = std::clamp(beat, 0.0, end);

    m_timeLabel->setText(QStringLiteral("%1 s · compás %2")
                             .arg(beatsToSeconds(b, song.bpm), 0, 'f', 2)
                             .arg(static_cast<int>(b / 4.0) + 1));
    m_totalLabel->setText(QStringLiteral("/ %1 s").arg(beatsToSeconds(end, song.bpm), 0, 'f', 2));

    if (!m_positionSlider->isSliderDown()) {
        m_positionSlider->blockSignals(true);
        m_positionSlider->setValue(static_cast<int>(std::lround(b / end * 10000.0)));
        m_positionSlider->blockSignals(false);
    }

    if (m_transport.isPlaying())
        m_playButton->setText(QStringLiteral("⏸ Pausar"));
    else if (b > 0.0001)
        m_playButton->setText(QStringLiteral("▶ Reanudar"));
    else
        m_playButton->setText(QStringLiteral("▶ Reproducir"));
}

void MainWindow::onPosition(double beat)
{
    m_roll->setPlayhead(beat);
    updateTransportUi(beat);
}

void MainWindow::updateSoundFontLabels()
{
    const QString path = m_project.song().soundFontPath;
    if (path.isEmpty() || !m_audio.hasSoundFont()) {
        m_soundFontStatus->setText(QStringLiteral("Sin SoundFont"));
        m_soundFontName->setText(QStringLiteral("Todavía no has cargado ningún SF2."));
        return;
    }
    const QFileInfo info(path);
    m_soundFontStatus->setText(QStringLiteral("%1 · %2 instrumentos").arg(info.fileName()).arg(m_presets.size()));
    m_soundFontName->setText(info.fileName() + QStringLiteral("\n") + path);
}

void MainWindow::updateTitle()
{
    QString title = QStringLiteral("Lynds Corp Music Studio");
    if (!m_project.filePath().isEmpty())
        title += QStringLiteral(" — %1").arg(QFileInfo(m_project.filePath()).fileName());
    if (m_project.isModified())
        title += QStringLiteral(" *");
    setWindowTitle(title);
}

void MainWindow::selectTrack(int row)
{
    const int count = static_cast<int>(m_project.song().tracks.size());
    if (row < 0 || row >= count || row == m_currentTrack)
        return;

    m_currentTrack = row;
    if (m_trackList && m_trackList->currentRow() != row)
        m_trackList->setCurrentRow(row, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (m_roll->trackIndex() != row)
        m_roll->setTrack(row);

    // Cuando hay un Solo activo, al cambiar la pista enfocada el Solo se desplaza a esa pista.
    const auto &tracks = m_project.song().tracks;
    const bool anySolo = std::any_of(tracks.begin(), tracks.end(), [](const Track &track) { return track.solo; });
    if (anySolo) {
        m_project.edit(QStringLiteral("Mover Solo a la pista seleccionada"), [row](Song &song) {
            bool changed = false;
            for (int i = 0; i < static_cast<int>(song.tracks.size()); ++i) {
                const bool shouldSolo = i == row;
                Track &track = song.tracks[static_cast<std::size_t>(i)];
                if (track.solo != shouldSolo) {
                    track.solo = shouldSolo;
                    changed = true;
                }
            }
            return changed;
        });
    } else {
        updateTrackPanel();
    }
}

std::vector<int> MainWindow::selectedTrackIndices() const
{
    std::vector<int> indices;
    if (m_trackList) {
        for (QListWidgetItem *item : m_trackList->selectedItems())
            indices.push_back(m_trackList->row(item));
    }
    if (indices.empty() && m_currentTrack >= 0 &&
        m_currentTrack < static_cast<int>(m_project.song().tracks.size()))
        indices.push_back(m_currentTrack);
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    return indices;
}

void MainWindow::showTrackContextMenu(const QPoint &position)
{
    QListWidgetItem *item = m_trackList->itemAt(position);
    if (!item)
        return;

    if (!item->isSelected()) {
        m_trackList->clearSelection();
        m_trackList->setCurrentItem(item, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    } else {
        m_trackList->setCurrentItem(item, QItemSelectionModel::NoUpdate);
    }

    const std::vector<int> indices = selectedTrackIndices();
    if (indices.empty())
        return;
    const int current = m_currentTrack;
    const Song &song = m_project.song();
    if (current < 0 || current >= static_cast<int>(song.tracks.size()))
        return;
    const Track &track = song.tracks[static_cast<std::size_t>(current)];

    QMenu menu(this);
    QAction *changeInstrument = menu.addAction(QStringLiteral("Cambiar instrumento…"));
    QAction *randomize = menu.addAction(QStringLiteral("Instrumento aleatorio"));
    menu.addSeparator();
    QAction *rename = menu.addAction(QStringLiteral("Renombrar pista…"));
    QAction *duplicate = menu.addAction(QStringLiteral("Duplicar selección"));
    QAction *mute = menu.addAction(track.muted ? QStringLiteral("Activar selección")
                                               : QStringLiteral("Silenciar selección"));
    QAction *solo = menu.addAction(track.solo ? QStringLiteral("Desactivar Solo de selección")
                                              : QStringLiteral("Activar Solo de selección"));
    menu.addSeparator();
    QAction *remove = menu.addAction(QStringLiteral("Eliminar selección"));

    QAction *chosen = menu.exec(m_trackList->mapToGlobal(position));
    if (chosen == changeInstrument)
        chooseInstrument();
    else if (chosen == randomize)
        randomInstrument();
    else if (chosen == rename)
        renameTrack();
    else if (chosen == duplicate)
        duplicateTrack();
    else if (chosen == mute) {
        const bool value = !track.muted;
        m_project.edit(QStringLiteral("Silenciar pistas"), [indices, value](Song &s) {
            bool changed = false;
            for (int index : indices) {
                if (index >= 0 && index < static_cast<int>(s.tracks.size())) {
                    Track &target = s.tracks[static_cast<std::size_t>(index)];
                    if (target.muted != value) {
                        target.muted = value;
                        changed = true;
                    }
                }
            }
            return changed;
        });
    } else if (chosen == solo) {
        const bool value = !track.solo;
        m_project.edit(QStringLiteral("Solo de pistas"), [indices, value](Song &s) {
            bool changed = false;
            for (int index : indices) {
                if (index >= 0 && index < static_cast<int>(s.tracks.size())) {
                    Track &target = s.tracks[static_cast<std::size_t>(index)];
                    if (target.solo != value) {
                        target.solo = value;
                        changed = true;
                    }
                }
            }
            return changed;
        });
    } else if (chosen == remove) {
        removeTrack();
    }
}

void MainWindow::togglePlayback()
{
    if (m_transport.isPlaying()) {
        m_transport.pause();
        return;
    }
    if (!m_audio.hasSoundFont()) {
        QMessageBox::information(this, QStringLiteral("Primero carga un SoundFont"),
                                 QStringLiteral("Pulsa «Abrir SF2» para escuchar los instrumentos."));
        return;
    }
    if (!m_audio.outputReady()) {
        QMessageBox::warning(this, QStringLiteral("No hay salida de audio"), m_audio.outputError());
        return;
    }
    m_transport.play();
}

// ---------- SoundFont ----------

bool MainWindow::loadSoundFontFile(const QString &path, QString *error)
{
    if (!m_audio.loadSoundFont(path, error))
        return false;
    m_presets = m_audio.presets();
    return true;
}

void MainWindow::chooseSoundFont()
{
    const QString start = m_settings.value(QStringLiteral("lastSoundFontPath")).toString();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir SoundFont"), start,
                                                      QStringLiteral("SoundFonts (*.sf2 *.sf3);;Todos los archivos (*)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!loadSoundFontFile(path, &error)) {
        QMessageBox::critical(this, QStringLiteral("No se pudo cargar el SoundFont"), error);
        return;
    }
    const QString canonical = QFileInfo(path).canonicalFilePath();
    m_project.edit(QStringLiteral("Cargar SoundFont"), [canonical](Song &s) {
        s.soundFontPath = canonical;
        return true;
    });
    warnUnavailableTrackPresets(this, m_project.song(), m_presets);
    m_settings.setValue(QStringLiteral("lastSoundFontPath"), canonical);
    syncLyndsSettings(m_settings);
    statusBar()->showMessage(QStringLiteral("SoundFont cargado: %1 · %2 instrumentos")
                                 .arg(QFileInfo(path).fileName()).arg(m_presets.size()), 4000);
}

// ---------- Project files ----------

bool MainWindow::confirmDiscard()
{
    if (!m_project.isModified())
        return true;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Cambios sin guardar"),
        QStringLiteral("Hay cambios sin guardar. ¿Quieres guardarlos antes de continuar?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel)
        return false;
    if (answer == QMessageBox::Save)
        return saveProject(false);
    return true;
}

void MainWindow::newProject()
{
    if (!confirmDiscard())
        return;
    m_transport.stop();
    Song song = defaultSong();
    song.soundFontPath = m_project.song().soundFontPath;
    song.effects = m_project.song().effects;
    song.volume = m_project.song().volume;
    m_currentTrack = 0;
    m_project.replace(song);
    statusBar()->showMessage(QStringLiteral("Proyecto nuevo listo."), 2500);
}

bool MainWindow::openProjectFile(const QString &path)
{
    Song song;
    QString sf2;
    QString error;
    if (!readProjectFile(path, song, sf2, error)) {
        QMessageBox::critical(this, QStringLiteral("Proyecto no válido"), error);
        return false;
    }
    m_transport.stop();

    if (sf2.isEmpty())
        sf2 = m_settings.value(QStringLiteral("lastSoundFontPath")).toString();
    if (!sf2.isEmpty() && QFileInfo::exists(sf2) && loadSoundFontFile(sf2, &error)) {
        song.soundFontPath = QFileInfo(sf2).canonicalFilePath();
    } else {
        m_audio.unloadSoundFont();
        m_presets.clear();
        song.soundFontPath.clear();
    }

    m_currentTrack = 0;
    m_project.replace(song, QFileInfo(path).absoluteFilePath());
    if (m_audio.hasSoundFont())
        warnUnavailableTrackPresets(this, m_project.song(), m_presets);
    m_settings.setValue(QStringLiteral("lastProjectPath"), path);
    syncLyndsSettings(m_settings);
    statusBar()->showMessage(QStringLiteral("Proyecto abierto: %1").arg(QFileInfo(path).fileName()), 4000);
    return true;
}

void MainWindow::openProject()
{
    if (!confirmDiscard())
        return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Abrir proyecto"), m_settings.value(QStringLiteral("lastProjectPath")).toString(),
        QStringLiteral("Proyectos LCMS (*.lcms);;Proyectos antiguos (*.sonora);;Todos los archivos (*)"));
    if (!path.isEmpty())
        openProjectFile(path);
}

bool MainWindow::saveProject(bool saveAs)
{
    QString path = m_project.filePath();
    if (path.isEmpty() || saveAs) {
        const QString suggested = path.isEmpty() ? QStringLiteral("Mi canción.lcms") : path;
        path = QFileDialog::getSaveFileName(this, QStringLiteral("Guardar proyecto"), suggested,
                                            QStringLiteral("Lynds Corp Music Studio (*.lcms)"));
        if (path.isEmpty())
            return false;
        if (!path.endsWith(QStringLiteral(".lcms"), Qt::CaseInsensitive))
            path += QStringLiteral(".lcms");
    }
    QString error;
    if (!writeProjectFile(path, m_project.song(), error)) {
        QMessageBox::critical(this, QStringLiteral("Error al guardar"), error);
        return false;
    }
    m_project.setFilePath(path);
    m_project.markSaved();
    m_settings.setValue(QStringLiteral("lastProjectPath"), path);
    m_settings.setValue(QStringLiteral("lastSoundFontPath"), m_project.song().soundFontPath);
    syncLyndsSettings(m_settings);
    statusBar()->showMessage(QStringLiteral("Guardado: %1").arg(QFileInfo(path).fileName()), 3000);
    return true;
}

// ---------- Export ----------

void MainWindow::exportAudioDialog()
{
    if (!m_audio.hasSoundFont()) {
        QMessageBox::information(this, QStringLiteral("Falta el SoundFont"),
                                 QStringLiteral("Carga un SoundFont para exportar audio. MIDI y CSV no lo necesitan."));
        return;
    }
    const Song &song = m_project.song();
    const QString base = QFileInfo(m_project.filePath().isEmpty() ? QStringLiteral("Mi canción.lcms")
                                                                   : m_project.filePath()).completeBaseName();
    ExportOptions opts;
    ExportMetadata metadata;
    metadata.title = base;
    const double seconds = beatsToSeconds(songLengthBeats(song), song.bpm);
    if (!chooseExportOptions(this, opts, metadata, seconds))
        return;

    const QString suffix = formatSuffix(opts.format);
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar audio"),
                                                base + QLatin1Char('.') + suffix,
                                                QStringLiteral("%1 (*.%2)").arg(formatName(opts.format), suffix));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QLatin1Char('.') + suffix, Qt::CaseInsensitive))
        path += QLatin1Char('.') + suffix;

    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = exportAudio(song, song.soundFontPath, path, opts, metadata, error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::critical(this, QStringLiteral("No se pudo exportar"), error);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Exportado: %1").arg(QFileInfo(path).fileName()), 5000);
}

void MainWindow::exportVideoDialog()
{
    if (!m_audio.hasSoundFont()) {
        QMessageBox::information(this, QStringLiteral("Falta el SoundFont"),
                                 QStringLiteral("Carga un SoundFont para exportar el vídeo con audio."));
        return;
    }
    const QString base = QFileInfo(m_project.filePath().isEmpty() ? QStringLiteral("Mi canción.lcms")
                                                                   : m_project.filePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar vídeo de piano"),
                                                base + QStringLiteral(".mp4"),
                                                QStringLiteral("Vídeo MP4 (*.mp4)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive))
        path += QStringLiteral(".mp4");

    VideoExportOptions options;
    options.chromaticSolfeggio = m_noteNaming && m_noteNaming->currentData().toBool();
    QProgressDialog progress(QStringLiteral("Renderizando las notas y el audio…"),
                             QStringLiteral("Cancelar"), 0, 100, this);
    progress.setWindowTitle(QStringLiteral("Exportar vídeo de piano"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);

    QString error;
    const bool ok = exportPianoVideo(
        m_project.song(), m_project.song().soundFontPath, path, options, base,
        [&progress](int current, int total) {
            progress.setMaximum(std::max(1, total));
            progress.setValue(current);
            QApplication::processEvents();
            return !progress.wasCanceled();
        }, error);
    if (!ok) {
        if (error != QStringLiteral("Exportación de vídeo cancelada."))
            QMessageBox::critical(this, QStringLiteral("No se pudo exportar el vídeo"), error);
        else
            statusBar()->showMessage(QStringLiteral("Exportación de vídeo cancelada."), 4000);
        return;
    }
    progress.setValue(progress.maximum());
    statusBar()->showMessage(QStringLiteral("Vídeo exportado: %1").arg(QFileInfo(path).fileName()), 6000);
}

void MainWindow::exportMidiDialog()
{
    const QString base = QFileInfo(m_project.filePath().isEmpty() ? QStringLiteral("Mi canción.lcms")
                                                                   : m_project.filePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar MIDI"), base + QStringLiteral(".mid"),
                                                QStringLiteral("MIDI estándar (*.mid *.midi)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".mid"), Qt::CaseInsensitive) && !path.endsWith(QStringLiteral(".midi"), Qt::CaseInsensitive))
        path += QStringLiteral(".mid");
    QString error;
    if (!exportMidi(m_project.song(), path, error)) {
        QMessageBox::critical(this, QStringLiteral("No se pudo exportar"), error);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Exportado: %1").arg(QFileInfo(path).fileName()), 5000);
}

void MainWindow::exportCsvDialog()
{
    const QString base = QFileInfo(m_project.filePath().isEmpty() ? QStringLiteral("Mi canción.lcms")
                                                                   : m_project.filePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar notas"), base + QStringLiteral(".csv"),
                                                QStringLiteral("Lista de notas CSV (*.csv)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
        path += QStringLiteral(".csv");
    QString error;
    if (!exportNotesCsv(m_project.song(), m_presets, path,
                        m_noteNaming && m_noteNaming->currentData().toBool(), error)) {
        QMessageBox::critical(this, QStringLiteral("No se pudo exportar"), error);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Exportado: %1").arg(QFileInfo(path).fileName()), 5000);
}

// ---------- Tracks ----------

void MainWindow::addTrack()
{
    if (static_cast<int>(m_project.song().tracks.size()) >= kMaxTracks) {
        QMessageBox::information(this, QStringLiteral("Límite de pistas"),
                                 QStringLiteral("Este proyecto admite hasta 15 pistas."));
        return;
    }
    m_currentTrack = static_cast<int>(m_project.song().tracks.size());
    m_project.edit(QStringLiteral("Añadir pista"), [this](Song &s) {
        Track t;
        t.name = QStringLiteral("Pista %1").arg(s.tracks.size() + 1);
        t.color = trackColor(s.tracks.size());
        if (!m_presets.empty()) {
            t.bank = m_presets.front().bank;
            t.preset = m_presets.front().preset;
        }
        s.tracks.push_back(t);
        return true;
    });
    m_trackList->clearSelection();
    m_trackList->setCurrentRow(m_currentTrack, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    updateTrackPanel();
}

void MainWindow::duplicateTrack()
{
    const std::vector<int> indices = selectedTrackIndices();
    const auto &tracks = m_project.song().tracks;
    if (indices.empty())
        return;
    const int available = kMaxTracks - static_cast<int>(tracks.size());
    if (available <= 0)
        return;

    std::vector<Track> copies;
    copies.reserve(static_cast<std::size_t>(std::min(available, static_cast<int>(indices.size()))));
    for (int index : indices) {
        if (static_cast<int>(copies.size()) >= available)
            break;
        if (index < 0 || index >= static_cast<int>(tracks.size()))
            continue;
        Track copy = tracks[static_cast<std::size_t>(index)];
        copy.name += QStringLiteral(" (copia)");
        copy.color = trackColor(tracks.size() + copies.size());
        copy.muted = false;
        copy.solo = false;
        copies.push_back(std::move(copy));
    }
    if (copies.empty())
        return;

    const int firstNewIndex = static_cast<int>(tracks.size());
    m_currentTrack = firstNewIndex;
    m_project.edit(QStringLiteral("Duplicar pistas"), [copies](Song &s) {
        for (const Track &copy : copies)
            s.tracks.push_back(copy);
        return true;
    });

    m_trackList->clearSelection();
    for (int i = 0; i < static_cast<int>(copies.size()); ++i) {
        const int row = firstNewIndex + i;
        if (row < m_trackList->count())
            m_trackList->item(row)->setSelected(true);
    }
    m_trackList->setCurrentRow(firstNewIndex, QItemSelectionModel::NoUpdate);
    updateTrackPanel();
}

void MainWindow::removeTrack()
{
    std::vector<int> indices = selectedTrackIndices();
    const int trackCount = static_cast<int>(m_project.song().tracks.size());
    if (indices.empty())
        return;
    if (static_cast<int>(indices.size()) >= trackCount) {
        QMessageBox::information(this, QStringLiteral("Necesitas una pista"),
                                 QStringLiteral("El proyecto debe conservar al menos una pista."));
        return;
    }

    QStringList names;
    int noteCount = 0;
    for (int index : indices) {
        const Track &track = m_project.song().tracks[static_cast<std::size_t>(index)];
        names.append(track.name);
        noteCount += static_cast<int>(track.notes.size());
    }
    QString description;
    if (indices.size() == 1) {
        description = QStringLiteral("¿Borrar la pista «%1» con sus %2 notas?")
                          .arg(names.front()).arg(noteCount);
    } else {
        description = QStringLiteral("¿Borrar las %1 pistas seleccionadas y sus %2 notas?\n\n%3")
                          .arg(indices.size()).arg(noteCount).arg(names.join(QStringLiteral("\n")));
    }
    const auto answer = QMessageBox::question(this, QStringLiteral("Borrar pistas"), description);
    if (answer != QMessageBox::Yes)
        return;

    std::sort(indices.begin(), indices.end(), std::greater<int>());
    const int nextCurrent = std::min(indices.back(), trackCount - static_cast<int>(indices.size()) - 1);
    m_currentTrack = std::max(0, nextCurrent);
    m_trackList->clearSelection();
    m_project.edit(QStringLiteral("Borrar pistas"), [indices](Song &s) {
        for (int index : indices) {
            if (index >= 0 && index < static_cast<int>(s.tracks.size()))
                s.tracks.erase(s.tracks.begin() + index);
        }
        return true;
    });
}

void MainWindow::renameTrack()
{
    const auto &tracks = m_project.song().tracks;
    if (m_currentTrack < 0 || m_currentTrack >= static_cast<int>(tracks.size()))
        return;
    bool ok = false;
    const QString current = tracks[static_cast<std::size_t>(m_currentTrack)].name;
    const QString name = QInputDialog::getText(this, QStringLiteral("Renombrar pista"),
                                               QStringLiteral("Nuevo nombre:"), QLineEdit::Normal, current, &ok).trimmed();
    if (!ok || name.isEmpty() || name == current)
        return;
    const int index = m_currentTrack;
    m_project.edit(QStringLiteral("Renombrar pista"), [index, name](Song &s) {
        s.tracks[static_cast<std::size_t>(index)].name = name;
        return true;
    });
}

void MainWindow::chooseInstrument()
{
    if (m_presets.empty()) {
        QMessageBox::information(this, QStringLiteral("Carga un SoundFont"),
                                 QStringLiteral("Abre primero un archivo .sf2 para explorar sus instrumentos."));
        return;
    }
    int bank = 0;
    int preset = 0;
    if (!choosePreset(this, m_audio, m_presets, m_settings, bank, preset))
        return;
    const std::vector<int> indices = selectedTrackIndices();
    m_project.edit(QStringLiteral("Cambiar instrumento"), [indices, bank, preset](Song &s) {
        bool changed = false;
        for (int index : indices) {
            if (index < 0 || index >= static_cast<int>(s.tracks.size()))
                continue;
            Track &t = s.tracks[static_cast<std::size_t>(index)];
            if (t.bank != bank || t.preset != preset) {
                t.bank = bank;
                t.preset = preset;
                changed = true;
            }
        }
        return changed;
    });
}

void MainWindow::randomInstrument()
{
    if (m_presets.empty()) {
        chooseInstrument();
        return;
    }
    const std::vector<int> indices = selectedTrackIndices();
    m_project.edit(QStringLiteral("Instrumento aleatorio"), [this, indices](Song &s) {
        bool changed = false;
        for (int index : indices) {
            if (index < 0 || index >= static_cast<int>(s.tracks.size()))
                continue;
            const PresetInfo &presetInfo = m_presets[static_cast<std::size_t>(
                QRandomGenerator::global()->bounded(static_cast<int>(m_presets.size())))];
            Track &track = s.tracks[static_cast<std::size_t>(index)];
            if (track.bank != presetInfo.bank || track.preset != presetInfo.preset) {
                track.bank = presetInfo.bank;
                track.preset = presetInfo.preset;
                changed = true;
            }
        }
        return changed;
    });
}

void MainWindow::onTempoChanged(int value)
{
    if (static_cast<int>(std::lround(m_project.song().bpm)) == value)
        return;
    const double beatNow = m_transport.position();
    m_project.edit(QStringLiteral("Cambiar tempo"), [value](Song &s) {
        s.bpm = value;
        return true;
    });
    m_transport.rebase(beatNow);
}

void MainWindow::addBar()
{
    insertBarAt(std::floor(m_transport.position() / 4.0) * 4.0);
}

void MainWindow::insertBarAt(double barStart)
{
    m_project.edit(QStringLiteral("Añadir compás"), [barStart](Song &s) {
        insertBarInSong(s, barStart);
        return true;
    });
    statusBar()->showMessage(QStringLiteral("Compás insertado en %1").arg(static_cast<int>(barStart / 4.0) + 1), 2500);
}

void MainWindow::renameBar(int bar)
{
    const auto &names = m_project.song().barNames;
    const auto it = names.find(bar);
    const QString current = it == names.end() ? QString() : it->second;
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Renombrar compás"),
                                               QStringLiteral("Apodo del compás %1 (vacío para quitarlo):").arg(bar + 1),
                                               QLineEdit::Normal, current, &ok).trimmed();
    if (!ok || name == current)
        return;
    m_project.edit(QStringLiteral("Renombrar compás"), [bar, name](Song &s) {
        if (name.isEmpty())
            s.barNames.erase(bar);
        else
            s.barNames[bar] = name;
        return true;
    });
}

void MainWindow::removeBar()
{
    confirmRemoveBar(std::floor(m_transport.position() / 4.0) * 4.0);
}

void MainWindow::confirmRemoveBar(double barStart)
{
    const int bar = static_cast<int>(barStart / 4.0) + 1;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Borrar compás"),
        QStringLiteral("¿Borrar el compás %1 y todas sus notas? Los compases posteriores se desplazan.").arg(bar));
    if (answer != QMessageBox::Yes)
        return;
    m_project.edit(QStringLiteral("Borrar compás"), [barStart](Song &s) {
        removeBarFromSong(s, barStart);
        return true;
    });
    statusBar()->showMessage(QStringLiteral("Compás %1 borrado").arg(bar), 2500);
}

}  // namespace lcms
