#include "common.h"
#include <libtwl/card/card.h>
#include <libtwl/mem/memExtern.h>
#include <libtwl/rtos/rtosIrq.h>
#include <libtwl/rtos/rtosThread.h>
#include <libtwl/ipc/ipcSync.h>
#include <libtwl/ipc/ipcFifoSystem.h>
#include "core/Environment.h"
#include "ipcChannels.h"
#include "bootConfig.h"
#include "picoLoaderBootstrap.h"

#define NTR_CMD_ID_GAME_DISABLE_SCRAMBLING      0xFC00000000000000ull

#define REG_KEYINPUT                            (*(vu16*)0x04000130)

/// @brief How long to wait for the arm7's X/Y answer, in spin iterations.
///
/// Only ever reached if the arm7 never answers, in which case X and Y are
/// reported as not held and boot carries on. Sized to be a blink rather than a
/// hang: the cost of guessing too low is a lost X/Y binding, the cost of no
/// limit at all is a cart that never boots.
#define EXT_KEYS_TIMEOUT                        200000

static volatile u32 sExtKeys;
static volatile bool sExtKeysReceived;

static void extKeysHandler(u32 channel, u32 data, void* arg)
{
    (void)channel;
    (void)arg;

    sExtKeys = data;
    sExtKeysReceived = true;
}

/// @brief Asks the arm7 for the X/Y buttons and folds them into BOOT_KEY bits.
///
/// X and Y are in REG_EXTKEYIN, which the arm9 cannot read. Returns no keys if
/// the answer does not arrive, so a silent arm7 costs the X/Y bindings and
/// nothing else.
static u32 requestExtKeys()
{
    sExtKeysReceived = false;
    ipc_setChannelHandler(IPC_CHANNEL_EXT_KEYS, extKeysHandler, nullptr);

    if (!ipc_trySendFifoMessage(IPC_CHANNEL_EXT_KEYS, 0))
    {
        return 0;
    }

    for (u32 i = 0; i < EXT_KEYS_TIMEOUT && !sExtKeysReceived; i++)
    {
        // Spin: the handler runs from the fifo interrupt.
    }

    if (!sExtKeysReceived)
    {
        return 0;
    }

    const u32 extKeys = sExtKeys;
    return ((extKeys & (1u << 0)) ? BOOT_KEY_X : 0) |
           ((extKeys & (1u << 1)) ? BOOT_KEY_Y : 0);
}

/// @brief Reads the keys held at boot.
///
/// REG_KEYINPUT is active low, so the value is inverted into BOOT_KEY_* bits;
/// X and Y come from the arm7 on top of that. A single sample is enough: by
/// the time this runs the arm7 handshake has completed, so a button held
/// through power-on has long settled. Buttons pressed after that point are not
/// seen, which matters most on an autoboot build where there is no prompt to
/// react to.
static u32 readHeldKeys()
{
    return ((~REG_KEYINPUT) & BOOT_KEY_MASK) | requestExtKeys();
}

/// @brief Switches the DSpico into unscrambled game mode and disables scrambling.
static void disableScrambling()
{
    // Map slot 1 to arm9
    mem_setDsCartridgeCpu(EXMEMCNT_SLOT1_CPU_ARM9);

    // Switch the DSpico into unscrambled game mode
    card_romSetCmd(NTR_CMD_ID_GAME_DISABLE_SCRAMBLING);
    card_romStartXfer(MCCNT1_DIR_READ | MCCNT1_RESET_OFF | MCCNT1_CLK_6_7_MHZ | MCCNT1_LEN_0 | MCCNT1_CMD_SCRAMBLE |
        MCCNT1_LATENCY2(0) | MCCNT1_CLOCK_SCRAMBLER | MCCNT1_LATENCY1(24), false);
    card_romWaitBusy();

    // Set the seed of the scrambler to zero. As a result, it will only ever produce zero's.
    // This means that even if a command is send with scrambling enabled, it will have no effect.
    REG_MCCNT1 = 0;
    REG_MCSCR0 = 0;
    REG_MCSCR1 = 0;
    REG_MCSCR2 = 0;
    REG_MCCNT1 = MCCNT1_RESET_OFF | MCCNT1_APPLY_SCRAMBLE_SEED | MCCNT1_CLOCK_SCRAMBLER | MCCNT1_READ_DATA_DESCRAMBLE;
}

int main(int argc, char* argv[])
{
    Environment::Initialize();
    mem_setDsCartridgeCpu(EXMEMCNT_SLOT1_CPU_ARM9);

    rtos_initIrq();
    rtos_startMainThread();
    ipc_initFifoSystem();

    while (ipc_getArm7SyncBits() != 7);

    disableScrambling();

    // Boot from the DSpico SD card: _picoboot.nds, or whatever /_pico/boot.cfg
    // maps the held keys to. pload_start() resolves the path once the card is
    // mounted.
    pload_setBootDrive(PLOAD_BOOT_DRIVE_DLDI);
    auto loadParams = pload_getLoadParams();
    loadParams->savePath[0] = 0;
    pload_setBootKeys(readHeldKeys());
    pload_start();

    while(1);
}
