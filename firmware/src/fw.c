#include "fw.h"
#include "cold.h"
#include "clock.h"
#include "gpio.h"
#include "guard.h"
#include "regs.h"
#include "tusb.h"

static volatile uint32_t ms_ticks;
uint32_t fw_cpu_mhz = 216;

void fw_set_cpu_mhz(uint32_t mhz)
{
    fw_cpu_mhz = mhz;
    SYST_RVR = mhz * 1000u - 1u;
    SYST_CVR = 0;
}
static uint32_t mounted_at;
static bool healthy;
static uint32_t iap_at;
static uint32_t iap_reason;
static uint32_t cable_at; /* ms when USB power appeared (0 = at power-up) */
static bool cable_was;

/* PC13, pull-up: 0 = USB power present (stock FUN_08016670). Without it the mount timeout below fired on battery:
 * no host -> reset every 15 s -> after the third, the vendor bootloader, a dead keyboard until the cable. */
bool fw_cable(void)
{
    return !(gpio_read(GPIOC) & (1u << 13));
}

void SysTick_Handler(void)
{
    ms_ticks++;
}

void OTGHS_IRQHandler(void)
{
    tusb_int_handler(BOARD_TUD_RHPORT, true);
}

uint32_t fw_millis(void)
{
    return ms_ticks;
}

uint32_t tusb_time_millis_api(void)
{
    return ms_ticks;
}

bool fw_healthy(void)
{
    return healthy;
}

COLD void fw_init(void)
{
    guard_boot();          /* 3rd failed start in a row -> bootloader */
    guard_wdt_start();     /* before clocks: a hang anywhere below is caught */

    if (clock_init_216mhz() != 0)
        guard_reset();     /* counts as a failed start */

    /* LED supply off (PB13 low) until an example drives the LED data line: with PB13 high and PA10
     * floating the WS2812 chain lights up in random colours from noise. */
    REG32(0x40023830) |= 1u << 1; /* GPIOB clock */
    gpio_config(GPIOB, 1u << 13, GPIO_OUT, GPIO_PULL_NONE, GPIO_DRIVE_MODERATE);
    gpio_low(GPIOB, 1u << 13);

    REG32(0x40023830) |= 1u << 2; /* GPIOC clock: PC13 cable sense, input with pull-up as the stock */
    gpio_config(GPIOC, 1u << 13, GPIO_IN, GPIO_PULL_UP, GPIO_DRIVE_MODERATE);
    cable_was = true; /* if the cable is in at power-up, cable_at = 0 */

    SYST_RVR = 216000u - 1u; /* 1 ms at 216 MHz */
    SYST_CVR = 0;
    SYST_CSR = 7u;           /* processor clock, interrupt, enable */

    if (usb_hw_init() != 0)
        guard_reset();

    const tusb_rhport_init_t dev_init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_HIGH};
    tusb_init(BOARD_TUD_RHPORT, &dev_init);
    __asm volatile("cpsie i");
}

__attribute__((weak)) void fw_before_iap(void) {}

COLD void fw_request_iap(uint32_t reason)
{
    iap_reason = reason;
    iap_at = ms_ticks + 50u;
    if (!iap_at)
        iap_at = 1;
}

void fw_poll(void)
{
    tud_task();
    guard_feed();

    uint32_t now = ms_ticks;
    if (!healthy) {
        if (tud_mounted()) {
            if (!mounted_at)
                mounted_at = now ? now : 1u;
            else if (now - mounted_at >= FW_HEALTHY_AFTER_MS) {
                guard_healthy();
                healthy = true;
            }
        } else {
            mounted_at = 0;
            bool cable = fw_cable();
            if (cable && !cable_was)
                cable_at = now;
            cable_was = cable;
            if (!cable) {
                /* on battery nobody can configure us: running this long without a hang is all we can judge */
                if (now >= FW_HEALTHY_AFTER_MS) {
                    guard_healthy();
                    healthy = true;
                }
            } else if (now - cable_at >= FW_MOUNT_TIMEOUT_MS) {
                guard_reset(); /* cable in, no host for 15 s: broken USB counts as a failed start */
            }
        }
    }
    if (iap_at && (int32_t)(now - iap_at) >= 0) {
        fw_before_iap(); /* the application saves what must outlive the bootloader (typing statistics) */
        guard_enter_iap_reason(iap_reason);
    }
}

__attribute__((weak)) void fw_settings_changed(void) {}
