// Checks the register sequence of the bootloader hand-over (src/boot_entry.c)
// against a small model of the AT32 flash controller and clock unit.
#define BOOT_ENTRY_HOST_TEST 1
#define APP_BASE_ADDR 0x08007000u
#include "../src/boot_entry.c"

#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t addr;
    uint32_t value;
} write_t;

static write_t log_[256];
static unsigned log_len;
static uint32_t flash_ctrl = FLASH_CTRL_OPLK;   // locked after reset
static uint32_t crm_ctrl = CRM_CTRL_HICKEN | CRM_CTRL_HICKSTBL | CRM_CTRL_PLLEN | CRM_CTRL_PLLSTBL;
static uint32_t crm_cfg = 0x001D0002u;           // PLL as system clock
static uint32_t misc1 = CRM_MISC1_USB_HICK;
static uint32_t misc3 = CRM_MISC3_USB_BITS | 1u;
static uint32_t erased_page;
static uint8_t irq_off;
static uint32_t jump_sp, jump_pc;
static jmp_buf done;

uint32_t boot_rd(uint32_t addr) {
    switch (addr) {
    case FLASH_CTRL: return flash_ctrl;
    case FLASH_STS: return 0;                     // never busy
    case CRM_CTRL: return crm_ctrl;
    case CRM_CFG: return crm_cfg;
    case CRM_MISC1: return misc1;
    case CRM_MISC3: return misc3;
    case ACC_CTRL1: return 3u;
    case BOOT_ROM_BASE: return 0x20001000u;      // bootloader stack
    case BOOT_ROM_BASE + 4u: return 0x08000131u; // bootloader reset vector
    default: return 0;
    }
}

void boot_wr(uint32_t addr, uint32_t value) {
    assert(irq_off);                              // nothing may run before interrupts are off
    assert(log_len < sizeof(log_) / sizeof(log_[0]));
    log_[log_len++] = (write_t){addr, value};
    switch (addr) {
    case FLASH_KEYR:
        if (value == 0xCDEF89ABu) flash_ctrl &= ~FLASH_CTRL_OPLK;
        break;
    case FLASH_CTRL:
        assert(!(flash_ctrl & FLASH_CTRL_OPLK) || (value & FLASH_CTRL_OPLK));   // unlocked before use
        if ((value & FLASH_CTRL_ERSTR) && (value & FLASH_CTRL_SECERS)) erased_page = log_[log_len - 2].value;
        flash_ctrl = value & ~FLASH_CTRL_ERSTR;
        break;
    case CRM_CTRL:
        if (!(value & CRM_CTRL_PLLEN)) {
            assert((crm_cfg & CRM_CFG_SCLKSEL) == 0);   // never stop the PLL while it clocks the core
            value &= ~CRM_CTRL_PLLSTBL;
        }
        crm_ctrl = value;
        break;
    case CRM_CFG: crm_cfg = value; break;
    case CRM_MISC1: misc1 = value; break;
    case CRM_MISC3: misc3 = value; break;
    default: break;
    }
}

void boot_irq_off(void) { irq_off = 1; }

void boot_jump(uint32_t sp, uint32_t pc) {
    jump_sp = sp;
    jump_pc = pc;
    longjmp(done, 1);
}

static int index_of(uint32_t addr, uint32_t value, int from) {
    for (unsigned i = (unsigned)from; i < log_len; ++i) {
        if (log_[i].addr == addr && log_[i].value == value) return (int)i;
    }
    return -1;
}

int main(void) {
    if (!setjmp(done)) {
        fw_enter_bootloader();
        assert(!"boot_jump must not return");
    }

    // Vectors point at the bootloader before our page is erased.
    int vtor = index_of(SCB_VTOR, BOOT_ROM_BASE, 0);
    int addr = index_of(FLASH_ADDR, APP_BASE_ADDR, 0);
    assert(vtor == 0 && addr > vtor);
    assert(erased_page == APP_BASE_ADDR);
    assert(flash_ctrl & FLASH_CTRL_OPLK);                    // locked again
    assert(!(flash_ctrl & FLASH_CTRL_SECERS));

    // Peripheral reset keeps GPIOB (PB2 = power latch) and releases everything.
    int apb2 = index_of(CRM_APB2RST, ~(uint32_t)CRM_APB2_GPIOB, 0);
    assert(apb2 > addr && index_of(CRM_APB2RST, 0, apb2) > apb2);
    int apb1 = index_of(CRM_APB1RST, 0xFFFFFFFFu, 0);
    assert(apb1 > addr && index_of(CRM_APB1RST, 0, apb1) > apb1);
    for (unsigned i = 0; i < log_len; ++i) {
        if (log_[i].addr == CRM_APB2RST) assert(!(log_[i].value & CRM_APB2_GPIOB));
    }

    // Peripheral clocks gated before the resets (USB off, GPIOB kept).
    int apb1en = index_of(CRM_APB1EN, 0, 0);
    assert(apb1en > addr && apb1en < apb1);
    assert(index_of(CRM_APB2EN, CRM_APB2_GPIOB, 0) > addr);
    assert(index_of(CRM_AHBEN, CRM_AHBEN_RESET, 0) > addr);
    // Clock unit back in its power-on state.
    assert(!(crm_ctrl & CRM_CTRL_PLLEN) && (crm_ctrl & CRM_CTRL_HICKEN));
    assert(crm_cfg == 0);
    assert(!(misc1 & CRM_MISC1_USB_HICK) && misc3 == 1u);

    // NVIC fully cleared, SysTick off.
    for (uint32_t i = 0; i < 8; ++i) {
        assert(index_of(NVIC_ICER + 4u * i, 0xFFFFFFFFu, 0) >= 0);
        assert(index_of(NVIC_ICPR + 4u * i, 0xFFFFFFFFu, 0) >= 0);
    }
    assert(index_of(SYST_CSR, 0, 0) >= 0);

    // Entered like a reset: bootloader stack and reset vector.
    assert(jump_sp == 0x20001000u && jump_pc == 0x08000131u);
    puts("boot entry: vectors, erase, clock gates, peripheral reset (GPIOB kept), clocks and jump passed");
    return 0;
}
