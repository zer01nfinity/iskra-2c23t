// Enter the stock FNIRSI bootloader without buttons (remote BOOTLOADER CONFIRM).
//
// The bootloader (0x08000000..APP_BASE) starts the application only when the
// application's initial stack pointer looks valid and MENU is not held
// (decision at 0x08002EF8 in the HW4.0 bootloader). Erasing the first
// application page invalidates that word, so the bootloader stays in its USB
// upgrade mode until a new image is written. The bootloader itself is never
// touched.
//
// A SYSRESETREQ would also reset GPIOB and drop the power latch (PB2), which
// turns the meter off. Instead the routine puts the core and clocks back into
// their power-on state by hand, resets every peripheral except GPIOB, and jumps
// to the bootloader's reset vector, so the meter stays on.
//
// The page holds our vector table and the start of .text, so everything after
// the erase runs from RAM with interrupts off. Register access goes through
// boot_rd/boot_wr so tests/boot_entry.c can check the exact sequence.
#include "fw_update.h"

#include "app_config.h"

#include <stdint.h>

enum {
    BOOT_ROM_BASE = 0x08000000u,

    FLASH_KEYR = 0x40022004u,
    FLASH_STS = 0x4002200Cu,
    FLASH_CTRL = 0x40022010u,
    FLASH_ADDR = 0x40022014u,
    FLASH_STS_BSY = 1u << 0,
    FLASH_STS_CLEAR = (1u << 2) | (1u << 4) | (1u << 5),   // PRGMERR, WRPRTERR, ODF
    FLASH_CTRL_SECERS = 1u << 1,
    FLASH_CTRL_ERSTR = 1u << 6,
    FLASH_CTRL_OPLK = 1u << 7,

    CRM_CTRL = 0x40021000u,
    CRM_CFG = 0x40021004u,
    CRM_CLKINT = 0x40021008u,
    CRM_APB2RST = 0x4002100Cu,
    CRM_APB1RST = 0x40021010u,
    CRM_AHBEN = 0x40021014u,
    CRM_APB2EN = 0x40021018u,
    CRM_APB1EN = 0x4002101Cu,
    CRM_AHBEN_RESET = 0x14u,                // SRAM and flash interface clocks, as after reset
    CRM_MISC1 = 0x40021030u,
    CRM_MISC3 = 0x40021054u,
    CRM_CTRL_HICKEN = 1u << 0,
    CRM_CTRL_HICKSTBL = 1u << 1,
    CRM_CTRL_PLLEN = 1u << 24,
    CRM_CTRL_PLLSTBL = 1u << 25,
    CRM_CFG_SCLKSEL = 3u << 0,
    CRM_CFG_SCLKSTS = 3u << 2,
    CRM_APB2_GPIOB = 1u << 3,
    CRM_MISC1_USB_HICK = 1u << 25,          // set by usb_msc_init
    CRM_MISC3_USB_BITS = (1u << 8) | (1u << 9),
    ACC_CTRL1 = 0x40015804u,                // HICK auto-calibration from USB SOF

    SCB_ICSR = 0xE000ED04u,
    SCB_VTOR = 0xE000ED08u,
    SYST_CSR = 0xE000E010u,
    NVIC_ICER = 0xE000E180u,
    NVIC_ICPR = 0xE000E280u,
};

#ifdef BOOT_ENTRY_HOST_TEST
uint32_t boot_rd(uint32_t addr);
void boot_wr(uint32_t addr, uint32_t value);
void boot_irq_off(void);
void boot_jump(uint32_t sp, uint32_t pc);
#define BOOT_RAMFUNC
#else
#define BOOT_RAMFUNC __attribute__((section(".data.ramfunc"), noinline, used))

__attribute__((always_inline)) static inline uint32_t boot_rd(uint32_t addr) {
    return *(volatile uint32_t *)addr;
}
__attribute__((always_inline)) static inline void boot_wr(uint32_t addr, uint32_t value) {
    *(volatile uint32_t *)addr = value;
}
__attribute__((always_inline)) static inline void boot_irq_off(void) {
    __asm__ volatile("cpsid i" ::: "memory");
}
// Same entry state as after reset: MSP from the vector table, interrupts on.
__attribute__((always_inline, noreturn)) static inline void boot_jump(uint32_t sp, uint32_t pc) {
    __asm__ volatile(
        "dsb\n"
        "isb\n"
        "msr msp, %0\n"
        "cpsie i\n"
        "bx %1\n"
        :
        : "r"(sp), "r"(pc)
        : "memory");
    __builtin_unreachable();
}
#endif

__attribute__((always_inline)) static inline void boot_wait(uint32_t addr, uint32_t mask, uint32_t want) {
    uint32_t timeout = 0x000FFFFFu;
    while ((boot_rd(addr) & mask) != want && --timeout) {
    }
}

BOOT_RAMFUNC static void boot_erase_app_and_enter(uint32_t page) {
    boot_irq_off();

    // Exceptions from here on must find valid vectors: ours are about to go.
    boot_wr(SCB_VTOR, BOOT_ROM_BASE);

    // Erase the first application page.
    if (boot_rd(FLASH_CTRL) & FLASH_CTRL_OPLK) {
        boot_wr(FLASH_KEYR, 0x45670123u);
        boot_wr(FLASH_KEYR, 0xCDEF89ABu);
    }
    boot_wait(FLASH_STS, FLASH_STS_BSY, 0);
    boot_wr(FLASH_STS, FLASH_STS_CLEAR);
    boot_wr(FLASH_CTRL, boot_rd(FLASH_CTRL) | FLASH_CTRL_SECERS);
    boot_wr(FLASH_ADDR, page);
    boot_wr(FLASH_CTRL, boot_rd(FLASH_CTRL) | FLASH_CTRL_ERSTR);
    boot_wait(FLASH_STS, FLASH_STS_BSY, 0);
    boot_wr(FLASH_CTRL, (boot_rd(FLASH_CTRL) & ~FLASH_CTRL_SECERS) | FLASH_CTRL_OPLK);

    // Core: SysTick off, every NVIC line disabled and cleared.
    boot_wr(SYST_CSR, 0);
    for (uint32_t i = 0; i < 8u; ++i) {
        boot_wr(NVIC_ICER + 4u * i, 0xFFFFFFFFu);
        boot_wr(NVIC_ICPR + 4u * i, 0xFFFFFFFFu);
    }
    boot_wr(SCB_ICSR, (1u << 25) | (1u << 27));   // clear pending SysTick / PendSV

    // Peripheral clocks gated as after power-on, except GPIOB (PB2 power latch).
    // A still-clocked USB block comes out of its reset with the D+ pull-up on,
    // so the host would see a device that does not answer before the
    // bootloader has set USB up, and may not enumerate it once it does.
    boot_wr(CRM_APB1EN, 0);
    boot_wr(CRM_APB2EN, CRM_APB2_GPIOB);
    boot_wr(CRM_AHBEN, CRM_AHBEN_RESET);

    // Peripherals: pulse the resets, keeping GPIOB so PB2 holds the power on.
    boot_wr(CRM_APB2RST, ~(uint32_t)CRM_APB2_GPIOB);
    boot_wr(CRM_APB2RST, 0);
    boot_wr(CRM_APB1RST, 0xFFFFFFFFu);       // includes USB
    boot_wr(CRM_APB1RST, 0);
    boot_wr(ACC_CTRL1, boot_rd(ACC_CTRL1) & ~3u);

    // Clocks: HICK as system clock, PLL off, USB clock bits as after power-on.
    boot_wr(CRM_CTRL, boot_rd(CRM_CTRL) | CRM_CTRL_HICKEN);
    boot_wait(CRM_CTRL, CRM_CTRL_HICKSTBL, CRM_CTRL_HICKSTBL);
    boot_wr(CRM_CFG, boot_rd(CRM_CFG) & ~(uint32_t)CRM_CFG_SCLKSEL);
    boot_wait(CRM_CFG, CRM_CFG_SCLKSTS, 0);
    boot_wr(CRM_CTRL, boot_rd(CRM_CTRL) & ~(uint32_t)CRM_CTRL_PLLEN);
    boot_wait(CRM_CTRL, CRM_CTRL_PLLSTBL, 0);
    boot_wr(CRM_CFG, 0);
    boot_wr(CRM_MISC1, boot_rd(CRM_MISC1) & ~(uint32_t)CRM_MISC1_USB_HICK);
    boot_wr(CRM_MISC3, boot_rd(CRM_MISC3) & ~(uint32_t)CRM_MISC3_USB_BITS);
    boot_wr(CRM_CLKINT, 0x009F0000u);        // clear clock interrupt flags

    boot_jump(boot_rd(BOOT_ROM_BASE), boot_rd(BOOT_ROM_BASE + 4u));
}

void fw_enter_bootloader(void) {
    boot_erase_app_and_enter(APP_BASE_ADDR);
}
