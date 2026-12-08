#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/gyro_gcsv/gcsv.h"

int main(void)
{
    char buf[256];
    z63_evr_gyro_raw_t s = {{ -123, 456, -789, 10, 20, 30 }};
    int n1 = z63_gcsv_format_header(buf, sizeof(buf), 1.0 / 90000.0, 0.001, 0.001);
    assert(n1 > 0);
    assert(strstr(buf, "GYROFLOW IMU LOG") != NULL);
    assert(strstr(buf, "t,gx,gy,gz") != NULL);

    int n2 = z63_gcsv_format_sample(buf, sizeof(buf), 180000ULL, &s);
    assert(n2 > 0);
    assert(strcmp(buf, "180000,-123,456,-789\n") == 0);

    printf("test_gcsv passed (%d, %d bytes)\n", n1, n2);
    return 0;
}
