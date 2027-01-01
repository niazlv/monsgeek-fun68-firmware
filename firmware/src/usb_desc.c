/* USB descriptors and HID callbacks shared by all USB examples.
 *
 * Identity: 3151:5030 and dev_id 2811, like the stock FUN68, so that the official MonsGeek driver
 * still recognizes the keyboard and can flash stock firmware back (its update path sends the same
 * 7F 55 AA 55 AA command we handle). Interfaces 0..2 keep the stock numbers; the driver looks for the
 * vendor collection (usage page 0xFFFF, usage 2) on interface 2 (iot_driver device table).
 * Interfaces 3..4 add a CDC serial port for the demos, 5 a gamepad and 6..7 MIDI for the analog keys
 * (docs/07-analog.md): added after the stock ones so 0..2 keep their numbers. */
#include <string.h>
#include "fw.h"
#include "tusb.h"
#include "vendor_cmd.h"
#include "usb_desc.h"

#define USB_VID 0x3151
#define USB_PID 0x5030

enum { ITF_KBD = 0, ITF_CONSUMER, ITF_VENDOR, ITF_CDC, ITF_CDC_DATA, ITF_GAMEPAD, ITF_MIDI, ITF_MIDI_STREAMING, ITF_TOTAL };
enum { HID_INST_KBD = 0, HID_INST_CONSUMER = 1, HID_INST_VENDOR = 2, HID_INST_GAMEPAD = 3 }; /* order of HID itfs */

#define EP_KBD       0x81
#define EP_CONSUMER  0x82
#define EP_VENDOR    0x83
#define EP_CDC_NOTIF 0x84
#define EP_CDC_OUT   0x05
#define EP_CDC_IN    0x85
#define EP_GAMEPAD   0x86
#define EP_MIDI_OUT  0x07
#define EP_MIDI_IN   0x87

static const tusb_desc_device_t desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC, /* IAD, needed for CDC in a composite device */
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = FW_VERSION,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&desc_device;
}

static const uint8_t desc_hid_keyboard[] = {TUD_HID_REPORT_DESC_KEYBOARD()};
/* interface 1 is built from parts (usb_parts): consumer control (report 1) and the mouse (report 2) only when
 * something can send them; the MonsGeek driver's events (usage page 0xFFFF, usage 1, report 5, 31 bytes: key depth
 * 05 1B, flash write 05 0F, profile 05 01) always, last as in the stock's interface 1 */
static const uint8_t rd_consumer[] = {TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(1))};
static const uint8_t rd_mouse[] = {TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(2))};
static const uint8_t rd_events[] = {0x06, 0xFF, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x05, 0x09, 0x01, 0x15, 0x00,
                                    0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x1F, 0x81, 0x02, 0xC0};
static uint8_t desc_hid_consumer[sizeof rd_consumer + sizeof rd_mouse + sizeof rd_events];
static uint16_t desc_hid_consumer_len;
static const uint8_t desc_hid_gamepad[] = {TUD_HID_REPORT_DESC_GAMEPAD()};
/* Byte-for-byte the stock vendor collection (read from macOS ioreg on the stock firmware):
 * usage page 0xFFFF, usage 2, one 64-byte feature report, no report ID. */
static const uint8_t desc_hid_vendor[] = {
    0x06, 0xFF, 0xFF, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x02, 0x15, 0x80,
    0x25, 0x7F, 0x95, 0x40, 0x75, 0x08, 0xB1, 0x02, 0xC0,
};

/* What the keyboard shows to the computer: interfaces 0..2 always (the stock's numbers, the MonsGeek driver needs
 * the vendor one at 2), the rest only when something can reach it (main.c: usb_parts_wanted) - a gamepad nobody can
 * move is not shown (31.12, the user: "why are they in the system?"). Changing it means connecting again. */
uint8_t usb_parts = USB_PART_SERIAL | USB_PART_MOUSE;

#define CONFIG_MAX (TUD_CONFIG_DESC_LEN + 4 * TUD_HID_DESC_LEN + TUD_CDC_DESC_LEN + TUD_MIDI_DESC_LEN)
static uint8_t desc_config[CONFIG_MAX], desc_other_speed[CONFIG_MAX];

/* Copies a ready piece of the configuration and puts in what depends on the moment: the interface numbers (a piece is
 * written as if it began at 0) and the 512-byte bulk packets of high speed. Byte by byte in the code it took 820 more. */
static uint8_t *put_part(uint8_t *o, const uint8_t *t, int n, uint8_t itf, bool hs)
{
    uint8_t *end = o + n;
    memcpy(o, t, (size_t)n);
    for (; o < end; o += o[0]) {
        if (o[1] == TUSB_DESC_INTERFACE || o[1] == TUSB_DESC_INTERFACE_ASSOCIATION) {
            o[2] = (uint8_t)(o[2] + itf);
        } else if (o[1] == TUSB_DESC_CS_INTERFACE) {
            if (o[0] == 9 && o[2] == AUDIO10_CS_AC_INTERFACE_HEADER) {
                o[8] = (uint8_t)(o[8] + itf); /* the audio header names its MIDI interface */
            } else if (o[0] == 5 && (o[2] == CDC_FUNC_DESC_UNION || o[2] == CDC_FUNC_DESC_CALL_MANAGEMENT)) {
                o[4] = (uint8_t)(o[4] + itf);
                if (o[2] == CDC_FUNC_DESC_UNION)
                    o[3] = (uint8_t)(o[3] + itf);
            }
        } else if (hs && o[1] == TUSB_DESC_ENDPOINT && (o[3] & 3) == TUSB_XFER_BULK) {
            o[4] = 0;
            o[5] = 2; /* 0x0200 = 512 */
        }
    }
    return end;
}

static void build_config(uint8_t *out, bool hs, uint8_t type)
{
    static const uint8_t head[] = {TUD_CONFIG_DESCRIPTOR(1, 0, 0, 0, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500)};
    static const uint8_t base[] = {
        TUD_HID_DESCRIPTOR(ITF_KBD, 4, HID_ITF_PROTOCOL_KEYBOARD, sizeof(desc_hid_keyboard), EP_KBD, 8, 1),
        TUD_HID_DESCRIPTOR(ITF_CONSUMER, 5, HID_ITF_PROTOCOL_NONE, 0, EP_CONSUMER, 32, 1),
        TUD_HID_DESCRIPTOR(ITF_VENDOR, 6, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_vendor), EP_VENDOR, 64, 1)};
    static const uint8_t cdc[] = {TUD_CDC_DESCRIPTOR(0, 7, EP_CDC_NOTIF, 8, EP_CDC_OUT, EP_CDC_IN, 64)};
    static const uint8_t pad[] = {TUD_HID_DESCRIPTOR(0, 8, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_gamepad), EP_GAMEPAD, 16, 1)};
    static const uint8_t midi[] = {TUD_MIDI_DESCRIPTOR(0, 9, EP_MIDI_OUT, EP_MIDI_IN, 64)};
    uint8_t *p = desc_hid_consumer, itf = 3;
    if (usb_parts & USB_PART_MEDIA) {
        memcpy(p, rd_consumer, sizeof rd_consumer);
        p += sizeof rd_consumer;
    }
    if (usb_parts & USB_PART_MOUSE) {
        memcpy(p, rd_mouse, sizeof rd_mouse);
        p += sizeof rd_mouse;
    }
    memcpy(p, rd_events, sizeof rd_events);
    desc_hid_consumer_len = (uint16_t)(p + sizeof rd_events - desc_hid_consumer);

    uint8_t *o = put_part(out, head, sizeof head, 0, hs);
    uint8_t *consumer = o + TUD_HID_DESC_LEN, *vendor = consumer + TUD_HID_DESC_LEN; /* 9 interface, 9 HID, 7 endpoint */
    o = put_part(o, base, sizeof base, 0, hs);
    consumer[9 + 7] = (uint8_t)desc_hid_consumer_len;
    consumer[9 + 8] = (uint8_t)(desc_hid_consumer_len >> 8);
    if (hs)
        consumer[9 + 9 + 6] = vendor[9 + 9 + 6] = 4; /* the interval, in 125 us frames; at full speed 1, in ms */
    if (usb_parts & USB_PART_SERIAL) {
        o = put_part(o, cdc, sizeof cdc, itf, hs);
        itf += 2;
    }
    if (usb_parts & USB_PART_GAMEPAD)
        o = put_part(o, pad, sizeof pad, itf++, hs);
    if (usb_parts & USB_PART_MIDI) {
        o = put_part(o, midi, sizeof midi, itf, hs);
        itf += 2;
    }
    out[1] = type;
    out[2] = (uint8_t)(o - out);
    out[3] = (uint8_t)((o - out) >> 8);
    out[4] = itf;
}

static const tusb_desc_device_qualifier_t desc_qualifier = {
    .bLength = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations = 1,
    .bReserved = 0,
};

const uint8_t *tud_descriptor_device_qualifier_cb(void)
{
    return (const uint8_t *)&desc_qualifier;
}

const uint8_t *tud_descriptor_other_speed_configuration_cb(uint8_t index)
{
    (void)index;
    build_config(desc_other_speed, tud_speed_get() != TUSB_SPEED_HIGH, TUSB_DESC_OTHER_SPEED_CONFIG);
    return desc_other_speed;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    build_config(desc_config, tud_speed_get() == TUSB_SPEED_HIGH, TUSB_DESC_CONFIGURATION);
    return desc_config;
}

static const char *const strings[] = {
    NULL,                       /* 0: language, handled below */
    "fun68-firmware",           /* 1 manufacturer */
    FW_NAME,                    /* 2 product */
    "F68-0001",                 /* 3 serial */
    "Keyboard",                 /* 4 */
    "FUN68 events",             /* 5: the driver's events; mouse and media join when reachable */
    "FUN68 vendor protocol",    /* 6 */
    "FUN68 serial console",     /* 7 */
    "FUN68 analog gamepad",     /* 8 */
    "FUN68 MIDI keys",          /* 9 */
};

static uint16_t desc_str[33];

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    uint8_t n;
    if (index == 0) {
        desc_str[1] = 0x0409;
        n = 1;
    } else {
        if (index >= sizeof(strings) / sizeof(strings[0]))
            return NULL;
        const char *s = strings[index];
        for (n = 0; s[n] && n < 32; n++)
            desc_str[1 + n] = (uint8_t)s[n];
    }
    desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2u * n + 2u));
    return desc_str;
}

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance)
{
    switch (instance) {
    case HID_INST_KBD: return desc_hid_keyboard;
    case HID_INST_CONSUMER: return desc_hid_consumer;
    case HID_INST_GAMEPAD: return desc_hid_gamepad;
    default: return desc_hid_vendor;
    }
}

uint8_t usb_kbd_leds; /* the computer's lock lights for the keyboard (Caps Lock), cable mode */
uint8_t usb_req_log[16][4]; /* the last HID class requests: set/get, instance, type, report id (`vlog`) */
uint32_t usb_req_n;

static void req_log(uint8_t dir, uint8_t instance, uint8_t type, uint8_t id)
{
    uint8_t *e = usb_req_log[usb_req_n++ % 16u];
    e[0] = dir;
    e[1] = instance;
    e[2] = type;
    e[3] = id;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen)
{
    req_log('G', instance, (uint8_t)report_type, report_id);
    /* vendor commands on any HID interface: the MonsGeek helper (iot_driver) sends them to interface 0, the
     * keyboard (seen in this log 31.12), and the stock answers there too */
    if (report_type == HID_REPORT_TYPE_FEATURE && (instance == HID_INST_VENDOR || report_id == 0))
        return vendor_get_report(buffer, reqlen);
    /* anything else: zeros of the asked length, as a plain HID device answers (a stall made some hosts give up) */
    memset(buffer, 0, reqlen);
    return reqlen;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           const uint8_t *buffer, uint16_t bufsize)
{
    req_log('S', instance, (uint8_t)report_type, report_id);
    if (instance == HID_INST_KBD && report_type == HID_REPORT_TYPE_OUTPUT && bufsize)
        usb_kbd_leds = buffer[bufsize - 1]; /* Num 1, Caps 2, Scroll 4 from the computer (wired mode) */
    if (report_type == HID_REPORT_TYPE_FEATURE && (instance == HID_INST_VENDOR || report_id == 0))
        vendor_set_report(buffer, bufsize);
}
