/* The console over HID (src/aircon.c) on this computer with a clock we set: what is printed in the same millisecond as a
 * poll must arrive (31.12: on an even one it was dropped, every 20th answer).
 *   cc -Ifirmware/src -o /tmp/aircon_host tools/aircon_host.c firmware/src/aircon.c && /tmp/aircon_host */
#include <stdio.h>
#include <string.h>
#include "aircon.h"
static uint32_t ms; uint32_t fw_millis(void){return ms;}
int main(void){
    uint8_t q[64]={0xF1}, a[64]; uint8_t seq=0; int bad=0;
    for (uint32_t start=1000; start<1004; start++) for (int late=0; late<2; late++) {
        ms=start; q[1]=++seq; q[2]=0; aircon_request(q,a);            /* a poll in this millisecond */
        ms+=late; for(const char*s="answer";*s;s++) aircon_put(*s);    /* printed in the same one, or the next */
        ms=start+2; q[1]=++seq; aircon_request(q,a);
        int ok=a[2]==6&&!memcmp(a+3,"answer",6); bad+=!ok;
        printf("poll at %u (%s), printed %s: %s\n",start,start&1?"odd":"even",late?"1 ms later":"in the same ms",ok?"arrived":"LOST");
    }
    printf("%d lost\n",bad); return bad!=0;
}
