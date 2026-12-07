#pragma once

#include "model/song.h"

#include <QString>

#include <vector>

namespace lcms {

enum class AudioFormat { Wav, Aiff, Au, Flac, Raw };
enum class SampleDepth { Pcm16, Pcm24, Float32 };

struct ExportOptions {
    AudioFormat format = AudioFormat::Wav;
    SampleDepth depth = SampleDepth::Pcm16;
    int sampleRate = 44100;
    int channels = 2;          // 1 (mono) or 2 (stereo)
    double tailSeconds = 1.0;  // silence rendered after the last note, so the reverb can fade out
};

bool depthSupported(AudioFormat format, SampleDepth depth);
QString formatName(AudioFormat format);
QString formatSuffix(AudioFormat format);

// Renders the song with FluidSynth and writes it in the chosen format. Muted notes and silenced tracks are skipped.
bool exportAudio(const Song &song, const QString &soundFontPath, const QString &path,
                 const ExportOptions &options, QString &error);
bool exportMidi(const Song &song, const QString &path, QString &error);
bool exportNotesCsv(const Song &song, const std::vector<PresetInfo> &presets,
                    const QString &path, QString &error);

}  // namespace lcms
