#pragma once

#include "model/song.h"

#include <QString>

#include <vector>

namespace lcms {

enum class WavDepth { Pcm16, Pcm24, Float32 };

// Muted notes and silenced tracks are not rendered or exported.
bool renderWav(const Song &song, const QString &soundFontPath, const QString &path,
               WavDepth depth, QString &error);
bool exportCompressed(const Song &song, const QString &soundFontPath, const QString &path,
                      const QString &codec, QString &error);   // codec: "flac", "ogg", "mp3"
bool exportMidi(const Song &song, const QString &path, QString &error);
bool exportNotesCsv(const Song &song, const std::vector<PresetInfo> &presets,
                    const QString &path, QString &error);

}  // namespace lcms
