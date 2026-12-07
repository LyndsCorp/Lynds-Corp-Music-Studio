#pragma once

#include "model/song.h"

#include <functional>
#include <vector>

class QWidget;

namespace lcms {

class AudioEngine;

// Searchable instrument browser with a small test keyboard. Returns true when the user accepts.
bool choosePreset(QWidget *parent, AudioEngine &audio, const std::vector<PresetInfo> &presets,
                  int &bank, int &preset);

// Global effects editor. Calls onChange on every change so the caller can apply it live.
void editEffects(QWidget *parent, const Effects &initial,
                 const std::function<void(const Effects &)> &onChange);

}  // namespace lcms
