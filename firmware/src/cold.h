/* COLD: a function of a hot (-O2) file that runs once or on a command: built for size, kept out of the hot code's
 * way (.text.unlikely) and, in the scan files, without the 32-byte loop alignment. The attribute is a promise about
 * speed not mattering, so never on anything the scan loop, the sensor interrupt or a report goes through. */
#pragma once
#define COLD __attribute__((cold))

/* An interrupt that comes several times in every scan, in RAM (copied there with the variables). From flash it pushed
 * the scan out of the flash's fetch buffers, and how much depended on where the two happened to lie. */
#define FROM_RAM __attribute__((noinline, section(".data.code,\"awx\",%progbits@")))
