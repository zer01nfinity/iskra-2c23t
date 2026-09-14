// Host stubs for the hardware calls display.c makes.
#include <stdint.h>

volatile uint32_t hw_dummy32;
volatile uint16_t hw_dummy16;

void delay_ms(uint32_t ms) { (void)ms; }
void gpio_config_mask(uint32_t base, uint16_t mask, uint8_t cfg) { (void)base; (void)mask; (void)cfg; }
