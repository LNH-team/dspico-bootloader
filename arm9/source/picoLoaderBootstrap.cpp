#include "common.h"
#include <stdlib.h>
#include <string.h>
#include <nds/arm9/cache.h>
#include <libtwl/gfx/gfx.h>
#include <libtwl/rtos/rtosIrq.h>
#include <libtwl/mem/memVram.h>
#include <libtwl/dma/dmaNitro.h>
#include <libtwl/dma/dmaTwl.h>
#include <libtwl/ipc/ipcFifoSystem.h>
#include <libtwl/mem/memExtern.h>
#include "core/Environment.h"
#include "ipcChannels.h"
#include "errorDisplay/ErrorDisplay.h"
#include "fat/dldi.h"
#include "fat/ff.h"
#include "bootConfig.h"
#include "picoLoaderBootstrap.h"

#define PICO_LOADER_9_PATH    "/_pico/picoLoader9.bin"
#define PICO_LOADER_7_PATH    "/_pico/picoLoader7.bin"

/// @brief Prefix every rom path is handed to Pico Loader with.
#define ROM_PATH_PREFIX       "fat:"

/// @brief Booted when no configuration file selects anything else. Every
/// failure in the configuration path ends up here, and it is the direct-launch
/// return target unless a valid DEFAULT= entry replaces it.
#define DEFAULT_ROM_PATH      ROM_PATH_PREFIX "/_picoboot.nds"

#define PICOLOADER_BUFFER_SIZE (128 * 1024) // 128KB

typedef void (*pico_loader_9_func_t)(void);

static pload_params_t sLoadParams;
static char sLauncherPath[sizeof(sLoadParams.romPath)] alignas(32);
static PicoLoaderBootDrive sBootDrive;
static u32 sBootKeys;

static FATFS sFatFs;
static FIL sFile;

static char sBootConfigBuffer[BOOT_CONFIG_FILE_MAX + 1];

static uint8_t picoLoader9[PICOLOADER_BUFFER_SIZE];
static uint8_t picoLoader7[PICOLOADER_BUFFER_SIZE];

static void showErrorScreen(const char* text)
{
    // Enable DS display only on errors
    REG_DISPCNT = 0x10000;
    REG_DISPCNT_SUB = 0x10000;
    ErrorDisplay().PrintError(text);
    while (true);
}

static u32 loadFile(const char* path, void* destination)
{
    if (f_open(&sFile, path, FA_OPEN_EXISTING | FA_READ) != FR_OK)
    {
        showErrorScreen("ERROR: Failed to open Pico Loader file.");
    }

    u32 size = f_size(&sFile);

    UINT bytesRead;
    if (f_read(&sFile, destination, size, &bytesRead) != FR_OK)
    {
        showErrorScreen("ERROR: Failed to read Pico Loader file.");
    }

    f_close(&sFile);

    return size;
}

/// @brief Reports whether a file can be opened for reading.
///
/// f_stat() is not available: this FatFs is built with FF_FS_MINIMIZE 3, which
/// compiles it out. Opening and closing costs no more here and also rejects a
/// directory, which f_stat() on its own would not.
static bool canOpen(const char* path)
{
    if (f_open(&sFile, path, FA_OPEN_EXISTING | FA_READ) != FR_OK)
    {
        return false;
    }

    f_close(&sFile);
    return true;
}

static void setRomPath(const char* path)
{
    const size_t length = strlen(path);
    memcpy(sLoadParams.romPath, path, length);
    sLoadParams.romPath[length] = '\0';
}

static void setLauncherPath(const char* path)
{
    const size_t length = strlen(path);
    memcpy(sLauncherPath, path, length);
    sLauncherPath[length] = '\0';
}

static bool buildFullPath(const char* path, char* fullPath, size_t fullPathSize)
{
    const size_t prefixLength = sizeof(ROM_PATH_PREFIX) - 1;
    const size_t pathLength = strlen(path);

    if (prefixLength + pathLength + 1 > fullPathSize)
    {
        return false;
    }

    memcpy(fullPath, ROM_PATH_PREFIX, prefixLength);
    memcpy(fullPath + prefixLength, path, pathLength);
    fullPath[prefixLength + pathLength] = '\0';
    return true;
}

/// @brief Prefixes a configured path with "fat:" and keeps it only if the file
/// is actually there. Anything else leaves the rom path untouched so the
/// caller can fall through to the next candidate.
static bool trySetRomPath(const char* path)
{
    char fullPath[sizeof(sLoadParams.romPath)];

    if (!buildFullPath(path, fullPath, sizeof(fullPath)))
    {
        return false;
    }

    if (!canOpen(fullPath))
    {
        return false;
    }

    setRomPath(fullPath);
    return true;
}

/// @brief Validates and records the return target used by direct boot.cfg
/// launches. A launcher replaces this with its own path for applications it
/// starts, so this affects only the first application selected by the bootloader.
static bool trySetLauncherPath(const char* path)
{
    char fullPath[sizeof(sLauncherPath)];

    if (!buildFullPath(path, fullPath, sizeof(fullPath)) || !canOpen(fullPath))
    {
        return false;
    }

    setLauncherPath(fullPath);
    return true;
}

/// @brief Reads the boot configuration file into sBootConfigBuffer.
///
/// Oversized and short reads are rejected outright: parsing the first kilobyte
/// of a larger file could match a truncated entry pointing somewhere else.
static bool readBootConfig(size_t* outLength)
{
    if (f_open(&sFile, BOOT_CONFIG_FILE_PATH, FA_OPEN_EXISTING | FA_READ) != FR_OK)
    {
        return false;
    }

    const u32 size = f_size(&sFile);
    if (size > BOOT_CONFIG_FILE_MAX)
    {
        f_close(&sFile);
        return false;
    }

    UINT bytesRead = 0;
    const FRESULT result = f_read(&sFile, sBootConfigBuffer, size, &bytesRead);
    f_close(&sFile);

    if (result != FR_OK || bytesRead != size)
    {
        return false;
    }

    sBootConfigBuffer[size] = '\0';
    *outLength = size;
    return true;
}

/// @brief Picks the rom to boot and its direct-launch return path.
///
/// Every failure -- no configuration file, an unreadable or malformed one, an
/// entry pointing at a file that is gone -- ends at DEFAULT_ROM_PATH, which is
/// what the bootloader did before this existed. A valid DEFAULT= entry replaces
/// that fallback for both the unmodified boot target and the return path of a
/// different application selected by a held key.
static void resolveRomPaths()
{
    setRomPath(DEFAULT_ROM_PATH);
    setLauncherPath(DEFAULT_ROM_PATH);

    // The recovery chord skips the configuration file entirely, for an entry
    // that points at a file which opens but does not boot.
    if ((sBootKeys & BOOT_KEY_RECOVERY) == BOOT_KEY_RECOVERY)
    {
        return;
    }

    size_t length = 0;
    if (!readBootConfig(&length))
    {
        return;
    }

    char path[BOOT_CONFIG_MAX_PATH + 1];
    const bool hasDefault = bootConfigFindDefault(sBootConfigBuffer, length, path, sizeof(path)) &&
                            trySetLauncherPath(path);

    if (bootConfigFindForKeys(sBootConfigBuffer, length, sBootKeys, path, sizeof(path)) &&
        trySetRomPath(path))
    {
        return;
    }

    if (hasDefault)
    {
        setRomPath(sLauncherPath);
    }
}

pload_params_t* pload_getLoadParams()
{
    return &sLoadParams;
}

void pload_setBootDrive(PicoLoaderBootDrive bootDrive)
{
    sBootDrive = bootDrive;
}

void pload_setBootKeys(u32 heldKeys)
{
    sBootKeys = heldKeys;
}

void pload_start()
{
    rtos_disableIrqs();
    REG_IME = 0;

    REG_DISPCNT = 0;
    REG_DISPCNT_SUB = 0;

    dma_ntrStopSafe(0);
    dma_ntrStopSafe(1);
    dma_ntrStopSafe(2);
    dma_ntrStopSafe(3);

    if (Environment::IsDsiMode())
    {
        REG_NDMA0CNT = 0;
        REG_NDMA1CNT = 0;
        REG_NDMA2CNT = 0;
        REG_NDMA3CNT = 0;
    }

    // Mount the SD card
    if (f_mount(&sFatFs, "fat:", 1) != FR_OK)
    {
        showErrorScreen("Error: Failed to mount SD card.");
    }

    // Pick the rom to boot now that the card is mounted. Kept here, after the
    // one mount this bootloader performs, so the configuration read shares the
    // same filesystem phase as the Pico Loader binaries below.
    resolveRomPaths();

    // Load Pico Loader from the SD card
    mem_setVramAMapping(MEM_VRAM_AB_LCDC);
    mem_setVramCMapping(MEM_VRAM_C_LCDC);
    mem_setVramDMapping(MEM_VRAM_D_LCDC);

    u32 picoLoader9size = loadFile(PICO_LOADER_9_PATH, (void*)picoLoader9);
    u32 picoLoader7size = loadFile(PICO_LOADER_7_PATH, (void*)picoLoader7);

    DC_FlushAll();
    DC_InvalidateAll();
    IC_InvalidateAll();

    dma_ntrCopy16(3, picoLoader9, (void*)0x06800000, picoLoader9size);
    dma_ntrCopy16(3, picoLoader7, (void*)0x06840000, picoLoader7size);

    // Setup the Pico Loader header
    auto header = (pload_header7_t*)0x06840000;
    header->bootDrive = sBootDrive;
    dma_ntrCopy16(3, &sLoadParams, &header->loadParams, sizeof(pload_params_t));
    header->dldiDriver = gDldiStub;
    if (header->apiVersion >= 2)
    {
        dma_ntrCopy16(3, sLauncherPath, header->v2.launcherPath, sizeof(header->v2.launcherPath));
    }

    // Boot into Pico Loader
    mem_setVramCMapping(MEM_VRAM_C_ARM7_00000);
    mem_setVramDMapping(MEM_VRAM_D_ARM7_20000);
    mem_setDsCartridgeCpu(EXMEMCNT_SLOT1_CPU_ARM7);
    ipc_sendFifoMessage(IPC_CHANNEL_LOADER, 1);
    ((pico_loader_9_func_t)0x06800000)();
}
