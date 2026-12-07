#pragma once

#include "model/song.h"

#include <QString>

namespace lcms {

// Reads a .lcms project (also accepts the legacy Sonora format). soundFontPath is the
// resolved SoundFont path, or empty when it cannot be found on disk.
bool readProjectFile(const QString &path, Song &song, QString &soundFontPath, QString &error);
bool writeProjectFile(const QString &path, const Song &song, QString &error);

}  // namespace lcms
