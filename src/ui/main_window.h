#pragma once

#include "audio/audio_engine.h"
#include "audio/transport.h"
#include "model/project.h"

#include <QMainWindow>
#include <QPoint>
#include <QSettings>

#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;

namespace lcms {

class MixerView;
class PianoRoll;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void restoreLastSession();

    // Refresh after any song change (edit, undo, redo, drag, open).
    void refreshAll();
    void refreshTrackList();
    void updateTrackPanel();
    void updateNotePanel();
    void updateTransportUi(double beat);
    void updateSoundFontLabels();
    void updateTitle();
    void onPosition(double beat);

    int currentTrack() const { return m_currentTrack; }
    void selectTrack(int row);
    std::vector<int> selectedTrackIndices() const;
    void showTrackContextMenu(const QPoint &position);
    void togglePlayback();

    bool loadSoundFontFile(const QString &path, QString *error);
    void chooseSoundFont();
    Song defaultSong() const;
    void newProject();
    bool openProjectFile(const QString &path);
    void openProject();
    bool saveProject(bool saveAs);
    bool confirmDiscard();
    void exportAudioDialog();
    void exportVideoDialog();
    void exportMidiDialog();
    void exportCsvDialog();

    void addTrack();
    void duplicateTrack();
    void removeTrack();
    void renameTrack();
    void chooseInstrument();
    void randomInstrument();
    void addBar();
    void removeBar();
    void confirmRemoveBar(double barStart);
    void insertBarAt(double barStart);
    void renameBar(int bar);
    void onTempoChanged(int value);

    AudioEngine m_audio;
    Project m_project;
    Transport m_transport;
    QSettings m_settings;
    std::vector<PresetInfo> m_presets;
    int m_currentTrack = 0;

    QAction *m_undoAction = nullptr;
    QAction *m_redoAction = nullptr;

    QLabel *m_soundFontStatus = nullptr;
    QLabel *m_soundFontName = nullptr;
    QLabel *m_timeLabel = nullptr;
    QLabel *m_totalLabel = nullptr;
    QLabel *m_trackName = nullptr;
    QLabel *m_trackInstrument = nullptr;
    QLabel *m_noteInfo = nullptr;
    QLabel *m_volumeValue = nullptr;
    QListWidget *m_trackList = nullptr;
    QPushButton *m_playButton = nullptr;
    QPushButton *m_muteNoteButton = nullptr;
    QPushButton *m_duplicateNoteButton = nullptr;
    QPushButton *m_quantizeButton = nullptr;
    QPushButton *m_deleteNoteButton = nullptr;
    QSlider *m_positionSlider = nullptr;
    QSlider *m_masterVolume = nullptr;
    QSpinBox *m_tempo = nullptr;
    QSpinBox *m_velocity = nullptr;
    QCheckBox *m_loop = nullptr;
    QCheckBox *m_trackMute = nullptr;
    QCheckBox *m_trackSolo = nullptr;
    QCheckBox *m_lightMode = nullptr;
    QComboBox *m_snap = nullptr;
    QComboBox *m_rollMode = nullptr;
    QComboBox *m_noteNaming = nullptr;
    QWidget *m_rollOverlay = nullptr;
    QWidget *m_rollTimeOverlay = nullptr;
    PianoRoll *m_roll = nullptr;
    MixerView *m_mixer = nullptr;
};

}  // namespace lcms
