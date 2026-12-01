// Services only the console provides: the system keyboard, title storage,
// which console this is, and the system accessibility preferences.
//
// Everything in xbox_services.cpp is GDK code that has not been compiled in
// this repository (see PLAN.md, "What has not been verified").
#pragma once

#if defined(_GAMING_XBOX)

#include <memory>

#include "core/services.h"

namespace omni {

/** The system virtual keyboard (XGameUiShowTextEntryAsync). */
std::unique_ptr<ITextInput> createXboxTextInput();
/** Run completion callbacks for finished system UI on the calling (main) thread. */
void pumpXboxTaskQueue();

DeviceProfile xboxDeviceProfile();
/** Assets in the package, settings in persistent local storage, cache on the temp drive. */
StoragePaths xboxStoragePaths();
bool xboxHighContrastEnabled();

}  // namespace omni

#endif
