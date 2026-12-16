#include "audio/transport.h"

#include "audio/audio_engine.h"

#include <algorithm>

namespace lcms {

Transport::Transport(AudioEngine &audio, Project &project, QObject *parent)
    : QObject(parent), m_audio(audio), m_project(project)
{
    m_timer.setTimerType(Qt::PreciseTimer);
    // A shorter precise timer reduces the event quantisation of real-time playback.
    m_timer.setInterval(4);
    connect(&m_timer, &QTimer::timeout, this, &Transport::tick);
}

double Transport::position() const
{
    if (!m_playing)
        return m_pausedAt;
    return m_startBeat + m_clock.elapsed() * m_project.song().bpm / 60000.0;
}

void Transport::startAt(double beat)
{
    const Song &song = m_project.song();
    m_audio.allSoundsOff();
    m_audio.setGain(static_cast<float>(song.volume));
    m_audio.applyEffects(song.effects);
    // Re-apply programs and channel controllers whenever playback starts or seeks.
    // This keeps the live synth aligned with the current project and SoundFont.
    for (std::size_t t = 0; t < song.tracks.size(); ++t)
        m_audio.applyTrack(channelForTrack(t), song.tracks[t], trackAudible(song, t));
    m_startBeat = beat;
    m_lastBeat = beat;
    m_clock.restart();
    for (std::size_t t = 0; t < song.tracks.size(); ++t) {
        const int channel = channelForTrack(t);
        for (const Note &note : song.tracks[t].notes) {
            if (noteAudible(song, t, note) && note.start <= beat + 1e-6 &&
                note.start + note.length > beat + 1e-6)
                m_audio.noteOn(channel, note.pitch, note.velocity);
        }
    }
}

void Transport::play()
{
    if (m_playing)
        return;
    const Song &song = m_project.song();
    if (m_pausedAt >= songLengthBeats(song) - 1e-4)
        m_pausedAt = 0.0;
    m_playing = true;
    startAt(m_pausedAt);
    m_timer.start();
    emit playingChanged(true);
}

void Transport::pause()
{
    if (!m_playing)
        return;
    m_pausedAt = position();
    m_playing = false;
    m_timer.stop();
    m_audio.allSoundsOff();
    emit playingChanged(false);
    emit positionChanged(m_pausedAt);
}

void Transport::stop()
{
    pause();
    m_pausedAt = 0.0;
    emit positionChanged(0.0);
}

void Transport::seek(double beat)
{
    beat = std::clamp(beat, 0.0, songLengthBeats(m_project.song()));
    if (m_playing)
        startAt(beat);
    else
        m_pausedAt = beat;
    emit positionChanged(beat);
}

void Transport::playFrom(double beat)
{
    seek(beat);
    play();
}

void Transport::jumpBars(int bars)
{
    seek(position() + bars * 4.0);
}

void Transport::rebase(double beatNow)
{
    if (!m_playing)
        return;
    m_startBeat = beatNow;
    m_lastBeat = beatNow;
    m_clock.restart();
}

void Transport::tick()
{
    if (!m_playing)
        return;
    const Song &song = m_project.song();
    const double end = songLengthBeats(song);
    const double beat = position();

    if (beat >= end) {
        if (song.loop) {
            startAt(0.0);
            emit positionChanged(0.0);
            return;
        }
        m_pausedAt = end;
        m_playing = false;
        m_timer.stop();
        m_audio.allSoundsOff();
        emit playingChanged(false);
        emit positionChanged(end);
        return;
    }

    // Process note-offs before note-ons at the same musical instant. This matches the
    // offline renderer and prevents a boundary note-off from cutting a newly started note.
    for (std::size_t t = 0; t < song.tracks.size(); ++t) {
        const int channel = channelForTrack(t);
        for (const Note &note : song.tracks[t].notes) {
            if (!noteAudible(song, t, note))
                continue;
            const double off = note.start + note.length;
            if (off > m_lastBeat && off <= beat)
                m_audio.noteOff(channel, note.pitch);
        }
    }
    for (std::size_t t = 0; t < song.tracks.size(); ++t) {
        const int channel = channelForTrack(t);
        for (const Note &note : song.tracks[t].notes) {
            if (noteAudible(song, t, note) && note.start > m_lastBeat && note.start <= beat)
                m_audio.noteOn(channel, note.pitch, note.velocity);
        }
    }
    m_lastBeat = beat;
    emit positionChanged(beat);
}

}  // namespace lcms
