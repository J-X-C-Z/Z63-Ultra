#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/gyro_gcsv/gcsv.h"

int main(void)
{
    char buf[256];
    z63_gyro_ring_t ring;
    z63_evr_sample_t in = {
        .ts_ticks = 180000ULL,
        .v = { -123, 456, -789, 10, -20, 30 },
        .evr_mode = 3u,
        .msg7_flags = { 1u, 2u },
        .param32 = 0x1234u,
        .param64 = 999999ULL
    };
    z63_evr_sample_t out;

    z63_gyro_ring_init(&ring);
    assert(z63_gyro_ring_push(&ring, &in) == 0);
    assert(z63_gyro_ring_pop(&ring, &out) == 1);
    assert(out.v[0] == -123 && out.v[5] == 30 && out.evr_mode == 3u);

    int n1 = z63_gcsv_format_header(buf, sizeof(buf));
    assert(n1 > 0 && strstr(buf, "t,gx,gy,gz,ax,ay,az") != NULL);

    int n2 = z63_gcsv_format_sample(buf, sizeof(buf), &out);
    assert(n2 > 0 && strcmp(buf, "180000,-123,456,-789,10,-20,30\n") == 0);

    int n3 = z63_ibis_format_header(buf, sizeof(buf));
    assert(n3 > 0 && strstr(buf, "evr_mode,flag0,flag1") != NULL);

    int n4 = z63_ibis_format_sample(buf, sizeof(buf), &out);
    assert(n4 > 0 && strcmp(buf, "180000,3,1,2,-123,456,-789,10,-20,30,4660,999999\n") == 0);

    printf("test_gcsv passed (%d, %d, %d, %d bytes)\n", n1, n2, n3, n4);
    return 0;
}
