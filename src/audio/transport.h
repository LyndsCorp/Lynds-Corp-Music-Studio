#pragma once

#include "model/project.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

namespace lcms {

class AudioEngine;

// Playback clock: plays, pauses, seeks and loops the project, triggering notes on the AudioEngine.
class Transport : public QObject {
    Q_OBJECT
public:
    Transport(AudioEngine &audio, Project &project, QObject *parent = nullptr);

    bool isPlaying() const { return m_playing; }
    double position() const;   // current position in beats

    void play();
    void pause();
    void stop();               // pause and return to the beginning
    void seek(double beat);    // keeps the playing state; sounding notes are re-triggered
    void playFrom(double beat);
    void jumpBars(int bars);
    void rebase(double beatNow); // call after a tempo change so the position does not jump

signals:
    void positionChanged(double beat);
    void playingChanged(bool playing);

private:
    void startAt(double beat);
    void tick();

    AudioEngine &m_audio;
    Project &m_project;
    QTimer m_timer;
    QElapsedTimer m_clock;
    bool m_playing = false;
    double m_startBeat = 0.0;
    double m_lastBeat = 0.0;
    double m_pausedAt = 0.0;
};

}  // namespace lcms
