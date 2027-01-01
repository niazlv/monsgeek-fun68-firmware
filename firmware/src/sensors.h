/* Hall sensor scan: 5 groups (one-hot select lines) x 15 ADC channels = 75 positions, 68 keys.
 * Same hardware path as the stock firmware (re/FINDINGS.md, docs/03-sensors.md):
 *   group line high -> TMR3 one-pulse 5 us -> TRGOUT starts the ADC1 15-channel sequence
 *   -> DMA1 channel 6 (DMAMUX request 5) stores 15 half-words. */
#pragma once
#include <stdint.h>

#define SENSOR_GROUPS   5
#define SENSOR_CHANNELS 15

/* ADC channel order inside a group, as the stock firmware programs the sequence. Pins:
 * ch0-7 = PA0-PA7, ch8 = PB0, ch10-15 = PC0-PC5. */
extern const uint8_t sensor_adc_channel[SENSOR_CHANNELS];

int sensors_init(void);                                   /* 0 ok, <0 ADC calibration timeout */
int sensors_scan(uint16_t out[SENSOR_GROUPS][SENSOR_CHANNELS]); /* 0 ok, <0 DMA timeout (group number) */
uint32_t sensors_last_scan_cycles(void);                  /* CPU cycles of the last full scan (216 MHz) */
void sensors_set_timer_mhz(uint32_t mhz); /* TMR3 input clock changed (sleep 8 MHz): keep the 5 us settle */
void sensors_idle(void);
/* performance mode: scan in the background (DMA interrupt chain), take the newest complete frame */
#include <stdbool.h>
void sensors_background(bool on);
bool sensors_background_on(void);
int sensors_take(uint16_t out[SENSOR_GROUPS][SENSOR_CHANNELS]); /* 1 = a new frame copied, 0 = none yet */
uint32_t sensors_frames(void);                                   /* background frames completed */
uint32_t sensors_sample_time(int group);                         /* DWT when that group of the last frame was read */
/* background only: oscilloscope (every div-th frame: one sensor, slot = group * 15 + pos, or -1 = the sum of all
 * keys) and the mains hum (Goertzel at two frequencies on every sensor over `frames` frames) */
void sensors_scope_start(int slot, uint32_t div);
void sensors_scope_stop(void);
int sensors_scope_read(uint32_t *out, int max);
uint32_t sensors_frame_cycles(void);                             /* cycles per background frame, last one */
void sensors_hum_start(uint32_t frames, int32_t c50_q30, int32_t c100_q30);
bool sensors_hum_busy(void);
void sensors_hum_state(int q, int key, int32_t *s1, int32_t *s2); /* all group lines low between scans (economy: no group stays selected) */
