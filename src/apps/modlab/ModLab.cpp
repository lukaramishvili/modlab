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
#include <libopencm3/stm32/gpio.h>
#include <libopencm3/stm32/spi.h>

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

// in the CPU's own 64 KB (CCM), which DMA can't reach: nothing in it is sent by DMA
static CCMRAM_BSS SharedState state;
static EngineTask engine(state, adc, dac, gateOutput, midi, settings);
static UiTask ui(state, blm, encoder, lcd);
static StorageTask storage(state, volume);

// finished updates, for the watchdog below
static volatile uint32_t engineRuns = 0;
static volatile uint32_t uiRuns = 0;
static void watchTasks();

// 3 KB: the watchdog draws the HANG screen from here
static os::PeriodicTask<3072> driverTask("driver", 3, os::time::ms(1), [] () {
    shiftRegister.process();
    blm.process();
    encoder.process();
    watchTasks();
});

static os::PeriodicTask<2048> engineTask("engine", 2, os::time::ms(1), [] () {
    engine.update();
    engineRuns = engineRuns + 1;
});

// 6 KB: the scope forecast copies the channel (~0.75 KB), and the one it links to if any
static os::PeriodicTask<6144> uiTask("ui", 1, os::time::ms(UiIntervalMs), [] () {
    ui.update();
    uiRuns = uiRuns + 1;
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

// The crash screen's own way to the LCD (SSD1322 on SPI2, as drivers/Lcd.cpp):
// SPI polled, no DMA, no interrupt. Lcd::draw waits for a DMA interrupt that
// may never come (in a fault, or when its frame was cut off), and the screen
// that says what went wrong must not depend on what went wrong.
static void lcdWait() {
    while (!(SPI_SR(SPI2) & SPI_SR_TXE)) {}
    while (SPI_SR(SPI2) & SPI_SR_BSY) {}
}
static void lcdSend(bool data, uint8_t byte) {
    lcdWait();
    if (data) gpio_set(GPIOB, GPIO15);      // D/C: data
    else gpio_clear(GPIOB, GPIO15);         // D/C: command
    spi_send(SPI2, byte);
}
static void lcdShowPolled(const uint8_t *pixels) {
    dma_disable_stream(DMA1, DMA_STREAM4);  // a frame on its way: cut it off
    while (DMA_SCR(DMA1, DMA_STREAM4) & DMA_SxCR_EN) {}
    spi_disable_tx_dma(SPI2);
    lcdWait();
    lcdSend(false, 0x15); lcdSend(true, 0x1c); lcdSend(true, 0x5b);    // columns
    lcdSend(false, 0x75); lcdSend(true, 0x00); lcdSend(true, 0x3f);    // rows
    lcdSend(false, 0x5c);                                               // write RAM
    for (int i = 0; i < 256 * 64; i += 2) {
        uint8_t a = pixels[i] < 15 ? pixels[i] : 15, b = pixels[i + 1] < 15 ? pixels[i + 1] : 15;
        lcdSend(true, uint8_t(a << 4 | b));
    }
    lcdWait();
}

[[noreturn]] static void crashed(const char *title, const char *line1, const char *line2) {
    __asm volatile("cpsid i");              // nothing else runs from here on
    lcdShowPolled(ui.drawCrash(title, line1, line2));
    Encoder::Event pending;
    while (encoder.nextEvent(pending)) {}  // only a press from now on restarts
    while (true) {
        encoder.process();
        Encoder::Event event;
        if (encoder.nextEvent(event) && event == Encoder::Down) System::reset();
    }
}

static void assertHandler(const char *filename, int line, const char *msg) {
    char where[64];
    stbsp_snprintf(where, sizeof(where), "%s:%d", filename ? filename : "-", line);
    crashed("ERROR", msg, where);
}

// A task that stopped finishing its updates (stuck in a loop, or starved by a
// task above it): show which, and where it is. The driver task runs above all
// others, every ms. A task that is not running keeps its registers on its own
// stack (FreeRTOS ARM_CM4F port): r4-r11 and EXC_RETURN at the top, then
// s16-s31 if it used the FPU, then what the CPU saved (r0-r3, r12, lr, pc, psr).
[[noreturn]] static void hung(os::TaskHandle task, const char *name, uint32_t rate) {
    const uint32_t *sp = *reinterpret_cast<uint32_t *const *>(task);   // pxTopOfStack, the TCB's first member
    const uint32_t *frame = sp + 9 + ((sp[8] & 0x10) ? 0 : 16);
    char what[64], where[64];
    stbsp_snprintf(what, sizeof(what), "TASK %s STOPPED. ENGINE %lu TICKS/S", name, (unsigned long)rate);
    stbsp_snprintf(where, sizeof(where), "PC %08lx LR %08lx", (unsigned long)frame[6], (unsigned long)frame[5]);
    crashed("HANG", what, where);
}

static void watchTasks() {
    static uint32_t lastEngine, lastUi, engineSeen, uiSeen, rateStart, rateRuns;
    uint32_t now = os::ticks();
    uint32_t e = engineRuns, u = uiRuns;
    if (e != lastEngine || engineSeen == 0) { lastEngine = e; engineSeen = now; }
    if (u != lastUi || uiSeen == 0) { lastUi = u; uiSeen = now; }
    // engine updates in the last second: 1000 when it keeps up
    if (now - rateStart >= os::time::ms(1000)) {
        state.engineRate = e - rateRuns;
        rateRuns = e;
        rateStart = now;
    }
    if (now - engineSeen > os::time::ms(500)) hung(engineTask.handle(), "ENGINE", state.engineRate);
    if (now - uiSeen > os::time::ms(3000)) hung(uiTask.handle(), "UI", state.engineRate);
}

extern "C" {

// frame: what the CPU saved when the fault hit (r0-r3, r12, lr, pc, psr)
__attribute__((used)) void modlabHardFault(uint32_t *frame) {
    const char *task = xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED ? pcTaskGetName(nullptr) : "start-up";
    char what[64], where[64];
    stbsp_snprintf(what, sizeof(what), "IN TASK %s, CFSR %08lx HFSR %08lx", task, (unsigned long)SCB_CFSR, (unsigned long)SCB_HFSR);
    stbsp_snprintf(where, sizeof(where), "PC %08lx LR %08lx", (unsigned long)frame[6], (unsigned long)frame[5]);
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
