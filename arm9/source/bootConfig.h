#pragma once
#include <stddef.h>
#include <stdint.h>

/// @brief Path of the boot configuration file on the DSpico SD card.
#define BOOT_CONFIG_FILE_PATH   "/_pico/boot.cfg"

/// @brief Largest boot configuration file that is read. Larger files are
/// rejected rather than truncated, so a half-read entry can never be parsed.
#define BOOT_CONFIG_FILE_MAX    1024

/// @brief Longest path an entry may hold.
///
/// pload_params_t::romPath is 256 bytes and every path is handed to Pico Loader
/// with a "fat:" prefix, so the prefix and the terminator leave 251 bytes.
#define BOOT_CONFIG_MAX_PATH    251

// Key masks, matching the hardware bit order of REG_KEYINPUT (GBATEK). Note
// that libtwl's own KEYINPUT_KEY_DPAD_LEFT/DPAD_RIGHT have those two bits
// swapped relative to the hardware, so these are defined here rather than
// taken from libtwl (which is an arm7 header in this tree anyway).
#define BOOT_KEY_A          (1u << 0)
#define BOOT_KEY_B          (1u << 1)
#define BOOT_KEY_SELECT     (1u << 2)
#define BOOT_KEY_START      (1u << 3)
#define BOOT_KEY_RIGHT      (1u << 4)
#define BOOT_KEY_LEFT       (1u << 5)
#define BOOT_KEY_UP         (1u << 6)
#define BOOT_KEY_DOWN       (1u << 7)
#define BOOT_KEY_R          (1u << 8)
#define BOOT_KEY_L          (1u << 9)

// X and Y are not in REG_KEYINPUT: they live in REG_EXTKEYIN, which only the
// arm7 can read, so the arm9 asks for them over IPC and folds the answer into
// these two bits. They continue the REG_KEYINPUT numbering purely for
// convenience -- the hardware has no bits 10 and 11.
#define BOOT_KEY_X          (1u << 10)
#define BOOT_KEY_Y          (1u << 11)

/// @brief All keys readable from REG_KEYINPUT on the arm9.
#define BOOT_KEY_MASK       0x3FFu

/// @brief The keys that have to come from the arm7.
#define BOOT_KEY_EXT_MASK   (BOOT_KEY_X | BOOT_KEY_Y)

/// @brief Chord that bypasses the boot configuration entirely and always boots
/// the built-in default. The escape hatch for an entry that points at a file
/// which exists but is not bootable.
#define BOOT_KEY_RECOVERY   (BOOT_KEY_L | BOOT_KEY_R | BOOT_KEY_SELECT)

/// @brief Looks up the entry for the keys held at boot.
///
/// Entries are `KEY=/absolute/path`, one per line, where KEY is one of A, B,
/// SELECT, START, UP, DOWN, LEFT, RIGHT, L, R, X, Y. Lines whose first
/// non-blank character is '#' are comments, blank lines are ignored, and so are
/// entries that are malformed, name an unknown key, or hold a path that is
/// relative, empty, too long for @p outSize, longer than BOOT_CONFIG_MAX_PATH,
/// or contains control characters. The first entry whose key is held wins, so
/// the order of the file is the user's priority control. Only the first '=' is
/// structural, and '#' is a legal path character anywhere but the line start.
///
/// @param text The configuration file contents. Need not be NUL terminated.
/// @param length Length of @p text in bytes.
/// @param heldKeys Keys held at boot, as BOOT_KEY_* bits (active high).
/// @param outPath Receives the path, NUL terminated, on a match.
/// @param outSize Size of @p outPath in bytes.
/// @return true when an entry matched and @p outPath was written.
bool bootConfigFindForKeys(const char* text, size_t length, uint32_t heldKeys,
                           char* outPath, size_t outSize);

/// @brief Looks up the `DEFAULT=` entry, used when no key entry matched or the
/// one that did pointed at a file that could not be opened.
///
/// Parsing and validation are identical to bootConfigFindForKeys().
///
/// @param text The configuration file contents. Need not be NUL terminated.
/// @param length Length of @p text in bytes.
/// @param outPath Receives the path, NUL terminated, on a match.
/// @param outSize Size of @p outPath in bytes.
/// @return true when a DEFAULT entry matched and @p outPath was written.
bool bootConfigFindDefault(const char* text, size_t length,
                           char* outPath, size_t outSize);
