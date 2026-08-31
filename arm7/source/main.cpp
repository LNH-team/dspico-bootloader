#include "common.h"
#include <libtwl/rtos/rtosIrq.h>
#include <libtwl/rtos/rtosThread.h>
#include <libtwl/rtos/rtosEvent.h>
#include <libtwl/ipc/ipcSync.h>
#include <libtwl/ipc/ipcFifoSystem.h>
#include <libtwl/gfx/gfxStatus.h>
#include "ipcChannels.h"
#include "picoLoaderBootstrap.h"

// Key X/Y Input. Only the arm7 can read this register, so the arm9 asks for it
// over IPC when it needs to know whether X or Y was held at boot. Active low,
// like REG_KEYINPUT. The remaining bits (debug button, pen down, hinge) are
// deliberately not reported.
#define REG_EXTKEYIN                (*(vu16*)0x04000136)
#define EXTKEYIN_KEY_X              (1 << 0)
#define EXTKEYIN_KEY_Y              (1 << 1)

static rtos_event_t sVBlankEvent;

static void vblankIrq(u32 irqMask)
{
    rtos_signalEvent(&sVBlankEvent);
}

/// @brief Answers the arm9's request for the X/Y buttons.
///
/// Runs in interrupt context, so the reply is sent with the non-blocking send:
/// a full fifo drops the answer rather than stalling here, and the arm9 falls
/// back to treating X and Y as not held.
static void extKeysHandler(u32 channel, u32 data, void* arg)
{
    (void)channel;
    (void)data;
    (void)arg;

    const u32 heldKeys = (~REG_EXTKEYIN) & (EXTKEYIN_KEY_X | EXTKEYIN_KEY_Y);
    ipc_trySendFifoMessage(IPC_CHANNEL_EXT_KEYS, heldKeys);
}

int main()
{
    rtos_initIrq();
    rtos_startMainThread();
    ipc_initFifoSystem();

    pload_init();

    // Registered before the sync bits go up, so the arm9 can never ask before
    // there is something here to answer.
    ipc_setChannelHandler(IPC_CHANNEL_EXT_KEYS, extKeysHandler, nullptr);

    rtos_createEvent(&sVBlankEvent);
    rtos_setIrqFunc(RTOS_IRQ_VBLANK, vblankIrq);
    rtos_enableIrqMask(RTOS_IRQ_VBLANK);

    gfx_setVBlankIrqEnabled(true);

    ipc_setArm7SyncBits(7);

    while (true)
    {
        rtos_waitEvent(&sVBlankEvent, true, true);

        if (pload_shouldStart())
        {
            pload_start();
        }
    }

    return 0;
}
