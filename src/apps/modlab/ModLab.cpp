// ModLab: minimal custom firmware for the PER|FORMER hardware (STM32 entry point).
//
// Controls
//   T1..T8            select output channel (CV n + Gate n)
//   F1..F5            select parameter
//   Encoder turn      edit selected parameter (hold SHIFT for x10)
//   Encoder press+turn  change engine type of selected channel (OFF / LFO / TURING / SLEW / RANDOM)
//   Hold S1..S16 + turn encoder   per-step level (Turing channels)
//   Clock in          advances Turing channels (internal 8 Hz if no clock for 2 s)
//   Reset in          resets all channels
//   PAGE + T1         save to the SD card now (it also saves by itself, see Storage.h)
//   PAGE + T4         MIDI page: mode (OFF/NOTE/CC), MIDI channel, CC number, velocity
//                     (SHIFT + F4 there: the velocity's source, hold F4 + turn: its amount)
//   MIDI out          by default TURING channels play notes, LFOs send CC 1 (MIDI channel = channel)

#include "drivers/ShiftRegister.h"
#include "drivers/System.h"
#include "drivers/Console.h"
#include "drivers/HighResolutionTimer.h"

#include "../hwconfig/HardwareConfig.h"

#include "ModLabCore.h"
#include "ModLabStorage.h"

#include "drivers/SdCard.h"

#include "core/Debug.h"

#include <libopencm3/cm3/scb.h>
#include <libopencm3/stm32/dma.h>

using namespace modlab;

extern "C" {
__attribute__ ((section(".version")))
struct {
    uint32_t magic = 0xfadebabe;
    char name[24] = "ModLab";
    uint8_t major = 0;
    uint8_t minor = 1;
    uint16_t revision = 0;
} version_tag;
} // extern "C"

// the module has one of two DAC variants; the factory hwconfig says which
static Dac::Type getDacType() {
    switch (HardwareConfig::dacType()) {
    case DacType::DAC8568A: return Dac::Type::DAC8568A;
    default:                return Dac::Type::DAC8568C;
    }
}

static ShiftRegister shiftRegister;
static ButtonLedMatrix blm(shiftRegister, HardwareConfig::invertLeds());
static Encoder encoder(HardwareConfig::reverseEncoder());
static Lcd lcd;
static Adc adc;                 // CV1..CV4 IN
static Dac dac(getDacType());
static Dio dio;
static GateOutput gateOutput(shiftRegister);
static Midi midi;
static Settings settings;
static SdCard sdCard;
static fs::Volume volume(sdCard);

static SharedState state;
static EngineTask engine(state, adc, dac, gateOutput, midi, settings);
static UiTask ui(state, blm, encoder, lcd);
static StorageTask storage(state, volume);

static os::PeriodicTask<1024> driverTask("driver", 3, os::time::ms(1), [] () {
    shiftRegister.process();
    blm.process();
    encoder.process();
});

static os::PeriodicTask<2048> engineTask("engine", 2, os::time::ms(1), [] () {
    engine.update();
});

// 6 KB: the scope forecast of a 303 VEL channel copies two channels (~0.75 KB each)
static os::PeriodicTask<6144> uiTask("ui", 1, os::time::ms(UiIntervalMs), [] () {
    ui.update();
});

// lowest priority: an SD card write can take a while and must never delay the others
static os::PeriodicTask<4096> storageTask("storage", 0, os::time::ms(100), [] () {
    storage.update(os::ticks() / os::time::ms(1));
});

// ---------------------------------------------------------------------------
// Crashes: show what happened on the screen instead of freezing silently.
// A hard fault shows the task it happened in and the code address (PC; LR =
// the caller): `arm-none-eabi-addr2line -Cfpe modlab <PC> <LR>` in the build
// directory names the function and line. An assert or a task stack overflow
// (FreeRTOS checks at each task switch) shows its message.
// ---------------------------------------------------------------------------

extern "C" void dma1_stream4_isr(void);

[[noreturn]] static void crashed(const char *title, const char *line1, const char *line2) {
    // the LCD finishes a frame in an interrupt that can't run now: poll it
    while (DMA_SCR(DMA1, DMA_STREAM4) & DMA_SxCR_EN) dma1_stream4_isr();
    ui.showCrash(title, line1, line2);
    while (DMA_SCR(DMA1, DMA_STREAM4) & DMA_SxCR_EN) dma1_stream4_isr();
    while (true) {
        encoder.process();
        Encoder::Event event;
        if (encoder.nextEvent(event) && event == Encoder::Down) System::reset();
    }
}

static void assertHandler(const char *filename, int line, const char *msg) {
    char where[64];
    snprintf(where, sizeof(where), "%s:%d", filename ? filename : "-", line);
    crashed("ERROR", msg, where);
}

extern "C" {

// frame: what the CPU saved when the fault hit (r0-r3, r12, lr, pc, psr)
__attribute__((used)) void modlabHardFault(uint32_t *frame) {
    const char *task = xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED ? pcTaskGetName(nullptr) : "start-up";
    char what[64], where[64];
    snprintf(what, sizeof(what), "IN TASK %s, CFSR %08lx HFSR %08lx", task, (unsigned long)SCB_CFSR, (unsigned long)SCB_HFSR);
    snprintf(where, sizeof(where), "PC %08lx LR %08lx", (unsigned long)frame[6], (unsigned long)frame[5]);
    crashed("CRASH", what, where);
}

// the saved frame is on the task's stack (PSP) or, in an interrupt, the main stack (MSP)
__attribute__((naked)) void hard_fault_handler(void) {
    __asm volatile(
        "tst lr, #4\n"
        "ite eq\n"
        "mrseq r0, msp\n"
        "mrsne r0, psp\n"
        "b modlabHardFault\n");
}

} // extern "C"

int main(void) {
    System::init();
#if CONFIG_ENABLE_DEBUG
    dbg_set_assert_handler(&assertHandler);
#endif
    Console::init();
    HighResolutionTimer::init();

    shiftRegister.init();
    blm.init();
    encoder.init();
    lcd.init();
    adc.init();
    dac.init();
    dio.init();
    gateOutput.init();
    midi.init();
    sdCard.init();

    settings.readFromFlash();   // falls back to default calibration if none stored

    state.init(dio);

    os::startScheduler();
}
