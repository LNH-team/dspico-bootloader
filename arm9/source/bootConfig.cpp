#include "bootConfig.h"
#include <string.h>

// Parser for /_pico/boot.cfg. Deliberately free of NDS headers, FatFs and
// hardware access: the caller reads the file and validates the target, so this
// stays a pure function and runs unchanged in the host tests.

namespace
{
    struct KeyName
    {
        const char* name;
        uint32_t mask;
    };

    // Names are uppercase; input is uppercased before comparing.
    const KeyName kKeyNames[] =
    {
        { "A",      BOOT_KEY_A      },
        { "B",      BOOT_KEY_B      },
        { "SELECT", BOOT_KEY_SELECT },
        { "START",  BOOT_KEY_START  },
        { "RIGHT",  BOOT_KEY_RIGHT  },
        { "LEFT",   BOOT_KEY_LEFT   },
        { "UP",     BOOT_KEY_UP     },
        { "DOWN",   BOOT_KEY_DOWN   },
        { "R",      BOOT_KEY_R      },
        { "L",      BOOT_KEY_L      },
        { "X",      BOOT_KEY_X      },
        { "Y",      BOOT_KEY_Y      },
    };

    const char kDefaultName[] = "DEFAULT";

    bool isBlank(char c)
    {
        return c == ' ' || c == '\t';
    }

    char toUpperAscii(char c)
    {
        return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    }

    /// @brief Case-insensitive compare of [begin, end) against a NUL terminated
    /// uppercase name.
    bool tokenEquals(const char* begin, const char* end, const char* name)
    {
        while (begin != end)
        {
            if (*name == '\0' || toUpperAscii(*begin) != *name)
            {
                return false;
            }
            begin++;
            name++;
        }
        return *name == '\0';
    }

    /// @brief Copies a validated path out of the line, rejecting anything that
    /// cannot be handed to Pico Loader as-is.
    bool copyPath(const char* text, size_t begin, size_t end, char* outPath, size_t outSize)
    {
        const size_t length = end - begin;

        if (length == 0 || length > BOOT_CONFIG_MAX_PATH || length + 1 > outSize)
        {
            return false;
        }

        // Paths are absolute from the card root; the "fat:" prefix is added by
        // the caller, so an entry must not carry one of its own.
        if (text[begin] != '/')
        {
            return false;
        }

        for (size_t i = begin; i < end; i++)
        {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            if (c < 0x20 || c == 0x7F)
            {
                return false;
            }
        }

        memcpy(outPath, text + begin, length);
        outPath[length] = '\0';
        return true;
    }

    enum class MatchMode
    {
        Keys,
        Default
    };

    bool findEntry(const char* text, size_t length, uint32_t heldKeys, MatchMode mode,
                   char* outPath, size_t outSize)
    {
        if (text == nullptr || outPath == nullptr || outSize == 0)
        {
            return false;
        }

        size_t pos = 0;
        while (pos < length)
        {
            size_t lineEnd = pos;
            while (lineEnd < length && text[lineEnd] != '\n')
            {
                lineEnd++;
            }

            const size_t nextLine = (lineEnd < length) ? lineEnd + 1 : length;

            // Trim the CR of a CRLF pair, then leading blanks.
            size_t end = lineEnd;
            if (end > pos && text[end - 1] == '\r')
            {
                end--;
            }

            size_t begin = pos;
            while (begin < end && isBlank(text[begin]))
            {
                begin++;
            }

            pos = nextLine;

            // Blank line, or a comment. '#' only starts a comment at the start
            // of a line: it is a legal character inside a file name.
            if (begin >= end || text[begin] == '#')
            {
                continue;
            }

            // Only the first '=' is structural, so a path may contain more.
            size_t separator = begin;
            while (separator < end && text[separator] != '=')
            {
                separator++;
            }
            if (separator >= end)
            {
                continue;
            }

            size_t keyEnd = separator;
            while (keyEnd > begin && isBlank(text[keyEnd - 1]))
            {
                keyEnd--;
            }
            if (keyEnd == begin)
            {
                continue;
            }

            if (mode == MatchMode::Default)
            {
                if (!tokenEquals(text + begin, text + keyEnd, kDefaultName))
                {
                    continue;
                }
            }
            else
            {
                uint32_t mask = 0;
                for (size_t i = 0; i < sizeof(kKeyNames) / sizeof(kKeyNames[0]); i++)
                {
                    if (tokenEquals(text + begin, text + keyEnd, kKeyNames[i].name))
                    {
                        mask = kKeyNames[i].mask;
                        break;
                    }
                }

                // Unknown key name, or that key is not held. Other keys may be
                // held at the same time without stopping the match.
                if (mask == 0 || (heldKeys & mask) != mask)
                {
                    continue;
                }
            }

            size_t valueBegin = separator + 1;
            while (valueBegin < end && isBlank(text[valueBegin]))
            {
                valueBegin++;
            }

            size_t valueEnd = end;
            while (valueEnd > valueBegin && isBlank(text[valueEnd - 1]))
            {
                valueEnd--;
            }

            if (copyPath(text, valueBegin, valueEnd, outPath, outSize))
            {
                return true;
            }

            // An entry that matched but carries an unusable path is skipped
            // like any other malformed line, leaving later entries and the
            // caller's fallback chain to decide.
        }

        return false;
    }
}

bool bootConfigFindForKeys(const char* text, size_t length, uint32_t heldKeys,
                           char* outPath, size_t outSize)
{
    return findEntry(text, length, heldKeys, MatchMode::Keys, outPath, outSize);
}

bool bootConfigFindDefault(const char* text, size_t length,
                           char* outPath, size_t outSize)
{
    return findEntry(text, length, 0, MatchMode::Default, outPath, outSize);
}
