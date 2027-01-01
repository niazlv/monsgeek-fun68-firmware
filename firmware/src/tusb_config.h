#pragma once

/* TinyUSB configuration for the FUN68: device only, OTGHS (rhport 1) at High Speed.
 * CFG_TUSB_MCU and AT32F405RCT7 come from the Makefile (-D), AT32F405RCT7 makes tusb_mcu.h mark
 * rhport 1 as high speed (TUP_RHPORT_HIGHSPEED). */

#define CFG_TUSB_OS           OPT_OS_NONE
#define CFG_TUSB_DEBUG        0

#define BOARD_TUD_RHPORT      1
#define CFG_TUD_ENABLED       1
#define CFG_TUD_MAX_SPEED     OPT_MODE_HIGH_SPEED
#define CFG_TUSB_RHPORT1_MODE (OPT_MODE_DEVICE | OPT_MODE_HIGH_SPEED)

#define CFG_TUD_DWC2_SLAVE_ENABLE 1
#define CFG_TUD_DWC2_DMA_ENABLE   0

#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN    __attribute__((aligned(4)))

#define CFG_TUD_ENDPOINT0_SIZE 64

/* Interfaces: 0 keyboard, 1 consumer, 2 vendor (same numbers as the stock firmware), 3+4 CDC serial,
 * 5 gamepad (analog keys), 6+7 MIDI (keys with velocity) */
#define CFG_TUD_HID           4
#define CFG_TUD_CDC           1
#define CFG_TUD_MSC           0
#define CFG_TUD_MIDI          1
#define CFG_TUD_MIDI_RX_BUFSIZE 512 /* HS bulk packet */
#define CFG_TUD_MIDI_TX_BUFSIZE 512
#define CFG_TUD_VENDOR        0

#define CFG_TUD_HID_EP_BUFSIZE 64
#define CFG_TUD_CDC_RX_BUFSIZE 512
#define CFG_TUD_CDC_TX_BUFSIZE 1024
#define CFG_TUD_CDC_EP_BUFSIZE 512
