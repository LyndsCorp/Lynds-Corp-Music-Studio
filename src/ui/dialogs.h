#pragma once

#include "io/exporter.h"
#include "model/song.h"

#include <functional>
#include <vector>

class QWidget;
class QSettings;

namespace lcms {

class AudioEngine;

// Searchable instrument browser with a small test keyboard. Returns true when the user accepts.
bool choosePreset(QWidget *parent, AudioEngine &audio, const std::vector<PresetInfo> &presets,
                  QSettings &settings, int &bank, int &preset);

// Export options (format, depth, rate, channels, tail) with a live size estimate. Returns true when accepted.
bool chooseExportOptions(QWidget *parent, ExportOptions &opts, ExportMetadata &metadata, double songSeconds);

// Global effects editor. Calls onChange on every change so the caller can apply it live.
void editEffects(QWidget *parent, const Effects &initial,
                 const std::function<void(const Effects &)> &onChange);

}  // namespace lcms
