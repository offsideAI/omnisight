// Screen narration (text to speech).
//
// On Xbox this is XSpeechSynthesizer played through XAudio2 — the route the
// platform provides to titles for menu narration. On a Windows development PC
// it is SAPI, so narration can be heard while developing.
#pragma once

#include <memory>

#include "core/services.h"

namespace omni {

/** Returns null when no speech engine is available. Call on the main thread. */
std::unique_ptr<INarrator> createNarrator();

}  // namespace omni
