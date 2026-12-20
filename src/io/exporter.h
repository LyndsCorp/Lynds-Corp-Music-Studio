#pragma once

#include "model/song.h"

#include <QString>

#include <functional>
#include <vector>

namespace lcms {

enum class AudioFormat { Wav, Aiff, Au, Flac, Raw, Mp3 };
enum class SampleDepth { Pcm16, Pcm24, Float32 };

struct ExportOptions {
    AudioFormat format = AudioFormat::Wav;
    SampleDepth depth = SampleDepth::Pcm16;
    int sampleRate = 44100;
    int channels = 2;          // 1 (mono) or 2 (stereo)
    double tailSeconds = 1.0;  // silence rendered after the last note, so the reverb can fade out
    int mp3Bitrate = 192;
};

struct ExportMetadata {
    QString title;
    QString artist;
    QString album;
    QString year;
    QString genre;
    QString comment;
    QString coverPath;
};

struct VideoExportOptions {
    int width = 1280;
    int height = 720;
    int framesPerSecond = 30;
    int sampleRate = 44100;
    double tailSeconds = 1.0;
    bool chromaticSolfeggio = false;
};

using ExportProgress = std::function<bool(int current, int total)>;

bool ffmpegAvailable();
bool depthSupported(AudioFormat format, SampleDepth depth);
QString formatName(AudioFormat format);
QString formatSuffix(AudioFormat format);

// Renders the song with FluidSynth and writes it in the chosen format. MP3 tags and cover art use ID3.
bool exportAudio(const Song &song, const QString &soundFontPath, const QString &path,
                 const ExportOptions &options, const ExportMetadata &metadata, QString &error);
bool exportPianoVideo(const Song &song, const QString &soundFontPath, const QString &path,
                      const VideoExportOptions &options, const QString &videoTitle,
                      const ExportProgress &progress, QString &error);
bool exportMidi(const Song &song, const QString &path, QString &error);
bool exportNotesCsv(const Song &song, const std::vector<PresetInfo> &presets,
                    const QString &path, bool chromaticSolfeggio, QString &error);

}  // namespace lcms
