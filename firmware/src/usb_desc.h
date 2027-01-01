/* What the keyboard shows to the computer over USB (usb_desc.c): interfaces 0..2 always, the rest when reachable. */
#pragma once
#include <stdint.h>

enum {
    USB_PART_SERIAL = 0x01,  /* the console (CDC): keytrace on the cable, the tools; `usb serial off` hides it */
    USB_PART_GAMEPAD = 0x02, /* a key has the gamepad role in some profile */
    USB_PART_MIDI = 0x04,    /* a key plays MIDI in some profile */
    USB_PART_MOUSE = 0x08,   /* a mouse key, or a bound macro with mouse events */
    USB_PART_MEDIA = 0x10,   /* consumer control: nothing sends it yet */
};
extern uint8_t usb_parts; /* this enumeration's; set before connecting */
