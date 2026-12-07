#pragma once

#include <QColor>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace lcms {

constexpr int kLowestPitch = 36;
constexpr int kHighestPitch = 96;
constexpr int kMaxTracks = 15;
constexpr int kPreviewChannel = 9;   // MIDI channel 10 stays free for SoundFont auditioning
constexpr int kTicksPerBeat = 480;

struct Note {
    int pitch = 60;
    double start = 0.0;     // in beats
    double length = 1.0;    // in beats
    int velocity = 100;
    bool muted = false;
};

struct Track {
    QString name;
    int bank = 0;
    int preset = 0;
    QColor color = QColor("#6c9df5");
    int volume = 100;
    int pan = 64;
    int reverbSend = 75;
    int chorusSend = 35;
    bool muted = false;
    bool solo = false;
    std::vector<Note> notes;
};

struct Effects {
    bool reverbEnabled = true;
    double reverbRoom = 0.65;
    double reverbDamping = 0.35;
    double reverbWidth = 100.0;
    double reverbLevel = 0.42;
    bool chorusEnabled = true;
    int chorusVoices = 3;
    double chorusLevel = 0.35;
    double chorusSpeed = 0.25;
    double chorusDepth = 7.0;
};

struct Song {
    double bpm = 110.0;
    double volume = 0.72;
    bool loop = true;
    QString soundFontPath;
    Effects effects;
    std::vector<Track> tracks;
};

struct PresetInfo {
    QString name;
    int bank = 0;
    int preset = 0;
};

inline int channelForTrack(std::size_t index)
{
    const int i = static_cast<int>(index);
    return i < 9 ? i : i + 1;
}

inline bool trackAudible(const Song &song, std::size_t index)
{
    const bool anySolo = std::any_of(song.tracks.begin(), song.tracks.end(),
                                     [](const Track &t) { return t.solo; });
    const Track &track = song.tracks[index];
    return !track.muted && (!anySolo || track.solo);
}

inline bool noteAudible(const Song &song, std::size_t trackIndex, const Note &note)
{
    return !note.muted && trackAudible(song, trackIndex);
}

inline double songLengthBeats(const Song &song)
{
    double end = 16.0;
    for (const Track &track : song.tracks)
        for (const Note &note : track.notes)
            end = std::max(end, note.start + note.length);
    return std::ceil(end / 4.0) * 4.0;
}

inline double beatsToSeconds(double beats, double bpm) { return beats * 60.0 / bpm; }

inline QString pitchName(int midiPitch)
{
    static const char *const names[] = {"Do", "Do♯", "Re", "Re♯", "Mi", "Fa",
                                        "Fa♯", "Sol", "Sol♯", "La", "La♯", "Si"};
    const int pitchClass = ((midiPitch % 12) + 12) % 12;
    const int octave = midiPitch / 12 - 1;
    return QString::fromUtf8(names[pitchClass]) + QString::number(octave);
}

inline QColor trackColor(std::size_t index)
{
    static const QColor colors[] = {
        QColor("#6c9df5"), QColor("#55c6a9"), QColor("#e8a65b"),
        QColor("#bd91ef"), QColor("#ed8295"), QColor("#7cbad8"),
        QColor("#b7c96a"), QColor("#e08a5b"), QColor("#d28ac7")};
    return colors[index % (sizeof(colors) / sizeof(colors[0]))];
}

}  // namespace lcms
