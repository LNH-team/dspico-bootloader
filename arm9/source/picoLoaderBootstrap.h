#pragma once
#include "picoLoader7.h"

pload_params_t* pload_getLoadParams();
void pload_setBootDrive(PicoLoaderBootDrive bootDrive);

/// @brief Sets the keys held at boot, as BOOT_KEY_* bits (see bootConfig.h).
///
/// pload_start() uses them to pick an entry out of /_pico/boot.cfg. Leaving
/// them at zero boots the built-in default, which is what happens when no
/// configuration file is present.
void pload_setBootKeys(u32 heldKeys);

void pload_start();
