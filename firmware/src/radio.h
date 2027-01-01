/* PAN1080 radio link (Bluetooth / 2.4 GHz dongle) over SPI3, the stock protocol (docs/05-radio.md).
 * The BLE and 2.4 GHz stacks run inside the PAN1080 with its own firmware and pairings; we only send it frames
 * [type, len, data..., sum] and read its replies when it pulls PD2 low. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RADIO_MODE_BT1  0
#define RADIO_MODE_BT2  1
#define RADIO_MODE_BT3  2
#define RADIO_MODE_24G  5
#define RADIO_MODE_USB  6

/* status byte 2 (link state). Seen on the hardware: 1 = looking for its host, 3 = connected, 4 = pairing.
 * The stock maps it to its indicator (FUN_080171A0): 0/1 -> 3 "reconnecting", 2/4 -> 2 "pairing", 3 -> 1 "connected". */
#define RADIO_STATE_CONNECTED 3
#define RADIO_STATE_PAIRING   4

struct radio_status {
    uint32_t replies;    /* good replies parsed */
    uint32_t bad;        /* replies with a wrong checksum */
    bool valid;          /* a status (0x10) reply has been seen */
    uint8_t flags;       /* bits 0..2: Num / Caps / Scroll Lock from the host */
    uint8_t state;       /* link state as the PAN1080 reports it */
    uint8_t mode;        /* channel the PAN1080 is on */
};

void radio_init(void);
void radio_task(void);                                   /* call often: reads replies, keeps the mode in sync */
void radio_set_mode(uint8_t mode);                       /* RADIO_MODE_*; sends 0x93 */
void radio_pair(void);                                   /* pairing on the current mode (BT name / dongle) */
bool radio_send_keyboard(uint8_t mod, const uint8_t keys[6]); /* false = paced or busy, try again */
bool radio_send_mouse(uint8_t btn, int16_t dx, int16_t dy, int8_t wheel, uint32_t gap_us); /* our pacing */
bool radio_send_consumer(uint16_t usage);                 /* media key: 0x81 [3, lo, hi]; false = paced, try again */
uint8_t radio_mode(void);
void radio_set_battery(uint8_t percent);                 /* 1..100, sent as 0x90 when it changes */
bool radio_connected(void);                              /* radio mode and the host link is up */
const struct radio_status *radio_get_status(void);
extern uint32_t radio_host_frames;                       /* host reports seen over the air */
extern uint8_t radio_host_last[8];                       /* the first bytes of the last one */
extern uint8_t radio_other[8][8];                        /* last replies of unknown types: type, len, 6 bytes */
extern uint32_t radio_other_n;
void radio_host_send(const uint8_t d[64], bool feature_too);
extern uint32_t radio_odd;
extern uint8_t radio_odd_raw[12];
extern bool radio_log;                                   /* frames and replies to the serial console */
