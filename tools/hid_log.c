/* Every input report of a keyboard as macOS gets it, with the kernel's time stamp (mach time in ms = Python's
 * time.monotonic() * 1000). For tools/air_test.py, which builds it itself:
 *   clang -O2 -o hid_log tools/hid_log.c -framework IOKit -framework CoreFoundation
 *   hid_log PID SECONDS      -> "<ms> <page>/<usage> <report id> <bytes>"
 *   hid_log PID caps 0|1     the Caps Lock light of that keyboard alone (the computer's Caps Lock stays as it is)
 * macOS asks for Input Monitoring (System Settings, Privacy) for the program that starts it. */
#include <IOKit/hid/IOHIDLib.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
static mach_timebase_info_data_t tb;
static double ms(uint64_t t) { return (double)t * tb.numer / tb.denom / 1e6; }
struct dev { int page, usage; uint8_t buf[256]; };
static void on(void *ctx, IOReturn r, void *sender, IOHIDReportType type, uint32_t id, uint8_t *p, CFIndex n, uint64_t ts) {
    (void)r; (void)sender; (void)type;
    struct dev *d = ctx;
    printf("%.3f %X/%X %u", ms(ts), d->page, d->usage, id);
    for (CFIndex i = 0; i < n; i++) printf(" %02X", p[i]);
    putchar('\n');
}
static int num(IOHIDDeviceRef d, CFStringRef k) { int v = 0; CFTypeRef x = IOHIDDeviceGetProperty(d, k); if (x) CFNumberGetValue(x, kCFNumberIntType, &v); return v; }
int main(int c, char **v) {
    if (c < 3) return 2;
    mach_timebase_info(&tb);
    int pid = (int)strtol(v[1], 0, 0), vid = 0x3151; double secs = atof(v[2]);
    IOHIDManagerRef m = IOHIDManagerCreate(0, 0);
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(q, CFSTR(kIOHIDVendorIDKey), CFNumberCreate(0, kCFNumberIntType, &vid));
    CFDictionarySetValue(q, CFSTR(kIOHIDProductIDKey), CFNumberCreate(0, kCFNumberIntType, &pid));
    IOHIDManagerSetDeviceMatching(m, q);
    CFSetRef set = IOHIDManagerCopyDevices(m);
    if (!set) { fprintf(stderr, "no device\n"); return 1; }
    CFIndex n = CFSetGetCount(set); IOHIDDeviceRef d[16]; CFSetGetValues(set, (const void **)d);
    for (CFIndex i = 0; i < n; i++) {
        struct dev *x = calloc(1, sizeof *x);
        x->page = num(d[i], CFSTR(kIOHIDPrimaryUsagePageKey)); x->usage = num(d[i], CFSTR(kIOHIDPrimaryUsageKey));
        IOReturn r = IOHIDDeviceOpen(d[i], 0);
        if (r) { fprintf(stderr, "open %X/%X: %08X\n", x->page, x->usage, r); continue; }
        IOHIDDeviceRegisterInputReportWithTimeStampCallback(d[i], x->buf, sizeof x->buf, on, x);
        IOHIDDeviceScheduleWithRunLoop(d[i], CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    }
    if (c > 3) {
        int page = kHIDPage_LEDs, usage = kHIDUsage_LED_CapsLock, set_n = 0;
        CFMutableDictionaryRef e = CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(e, CFSTR(kIOHIDElementUsagePageKey), CFNumberCreate(0, kCFNumberIntType, &page));
        CFDictionarySetValue(e, CFSTR(kIOHIDElementUsageKey), CFNumberCreate(0, kCFNumberIntType, &usage));
        for (CFIndex i = 0; i < n; i++) {
            CFArrayRef a = IOHIDDeviceCopyMatchingElements(d[i], e, 0);
            for (CFIndex k = 0; a && k < CFArrayGetCount(a); k++) {
                IOHIDElementRef x = (IOHIDElementRef)CFArrayGetValueAtIndex(a, k);
                if (IOHIDElementGetType(x) == kIOHIDElementTypeOutput)
                    set_n += !IOHIDDeviceSetValue(d[i], x, IOHIDValueCreateWithIntegerValue(0, x, 0, atoi(v[3])));
            }
        }
        printf("set %d\n", set_n);
        return !set_n;
    }
    printf("start %.3f\n", ms(mach_absolute_time())); fflush(stdout);
    setvbuf(stdout, 0, _IOLBF, 1 << 16);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, secs, 0);
    return 0;
}
