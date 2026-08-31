#pragma once

#define IPC_CHANNEL_LOADER  18

/// @brief Channel the arm9 uses to ask the arm7 for the X/Y buttons.
///
/// They live in REG_EXTKEYIN, which only the arm7 can read. The arm9 sends an
/// empty request and the arm7 answers on the same channel with the held bits.
#define IPC_CHANNEL_EXT_KEYS  19
