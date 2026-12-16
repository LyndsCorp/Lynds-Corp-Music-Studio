#pragma once

#include "model/song.h"

#include <fluidsynth.h>

namespace lcms {

// Keep the real-time engine and offline renderer on the same FluidSynth settings.
inline bool configureSynthSettings(fluid_settings_t *settings, double sampleRate, double gain)
{
    if (!settings)
        return false;

    bool ok = true;
    ok = fluid_settings_setnum(settings, "synth.sample-rate", sampleRate) == FLUID_OK && ok;
    ok = fluid_settings_setnum(settings, "synth.gain", gain) == FLUID_OK && ok;
    ok = fluid_settings_setint(settings, "synth.polyphony", 512) == FLUID_OK && ok;
    ok = fluid_settings_setint(settings, "synth.reverb.active", 1) == FLUID_OK && ok;
    ok = fluid_settings_setint(settings, "synth.chorus.active", 1) == FLUID_OK && ok;
    return ok;
}

inline void applySynthEffects(fluid_synth_t *synth, const Effects &effects)
{
    if (!synth)
        return;

    fluid_synth_set_reverb(synth, effects.reverbRoom, effects.reverbDamping, effects.reverbWidth,
                           effects.reverbEnabled ? effects.reverbLevel : 0.0);
    fluid_synth_set_chorus(synth, effects.chorusVoices,
                           effects.chorusEnabled ? effects.chorusLevel : 0.0,
                           effects.chorusSpeed, effects.chorusDepth, FLUID_CHORUS_MOD_SINE);
}

inline bool applySynthTrack(fluid_synth_t *synth, int soundFontId, int channel,
                            const Track &track, bool audible)
{
    if (!synth || soundFontId < 0 || channel < 0 || channel >= 16)
        return false;

    if (fluid_synth_program_select(synth, channel, soundFontId, track.bank, track.preset) != FLUID_OK) {
        // Do not let an invalid preset accidentally keep playing the previous track's instrument.
        fluid_synth_all_sounds_off(synth, channel);
        fluid_synth_cc(synth, channel, 7, 0);
        return false;
    }

    fluid_synth_cc(synth, channel, 7, audible ? track.volume : 0);
    fluid_synth_cc(synth, channel, 10, track.pan);
    fluid_synth_cc(synth, channel, 91, track.reverbSend);
    fluid_synth_cc(synth, channel, 93, track.chorusSend);
    return true;
}

}  // namespace lcms
