#pragma once

#include <QColor>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

namespace lcms {

constexpr int kLowestPitch = 0;
constexpr int kHighestPitch = 127;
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
    std::map<int, QString> barNames;   // bar index (0-based) -> nickname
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

inline QString pitchName(int midiPitch, bool chromaticSolfeggio = false)
{
    // Chromatic solfège names the raised notes Di, Ri, Fi, Si and Li.
    // Si intentionally appears twice: G♯ and the natural B note both use Si.
    static const char *const standardNames[] = {
        "Do", "Do♯", "Re", "Re♯", "Mi", "Fa", "Fa♯", "Sol", "Sol♯", "La", "La♯", "Si"};
    static const char *const chromaticNames[] = {
        "Do", "Di", "Re", "Ri", "Mi", "Fa", "Fi", "Sol", "Si", "La", "Li", "Si"};
    const int pitchClass = ((midiPitch % 12) + 12) % 12;
    const int octave = midiPitch / 12 - 1;
    const char *const *names = chromaticSolfeggio ? chromaticNames : standardNames;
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

// Inserts an empty bar (4 beats) at barStart: notes after it move right, sustained notes grow.
inline void insertBarInSong(Song &song, double barStart)
{
    const int bar = static_cast<int>(std::lround(barStart / 4.0));
    for (Track &track : song.tracks)
        for (Note &note : track.notes) {
            if (note.start >= barStart - 1e-9)
                note.start += 4.0;
            else if (note.start + note.length > barStart + 1e-9)
                note.length += 4.0;
        }
    std::map<int, QString> moved;
    for (const auto &[k, v] : song.barNames)
        moved[k >= bar ? k + 1 : k] = v;
    song.barNames = moved;
}

// Removes the bar starting at barStart: its notes are deleted, later notes move left, sustained notes shrink.
inline void removeBarFromSong(Song &song, double barStart)
{
    const int bar = static_cast<int>(std::lround(barStart / 4.0));
    const double barEnd = barStart + 4.0;
    for (Track &track : song.tracks) {
        auto &notes = track.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const Note &n) {
                        return n.start >= barStart - 1e-9 && n.start < barEnd - 1e-9;
                    }),
                    notes.end());
        for (Note &note : notes) {
            if (note.start >= barEnd - 1e-9) {
                note.start -= 4.0;
            } else if (note.start < barStart && note.start + note.length > barStart + 1e-9) {
                const double end = note.start + note.length;
                note.length = end <= barEnd ? barStart - note.start : note.length - 4.0;
                note.length = std::max(0.0625, note.length);
            }
        }
    }
    std::map<int, QString> moved;
    for (const auto &[k, v] : song.barNames) {
        if (k == bar)
            continue;
        moved[k > bar ? k - 1 : k] = v;
    }
    song.barNames = moved;
}

}  // namespace lcms
