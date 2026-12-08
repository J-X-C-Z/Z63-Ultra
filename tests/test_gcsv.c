#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/gyro_gcsv/gcsv.h"

typedef struct mock_w {
    char out[256];
    uint32_t len;
    int calls;
    int fail;
} mock_w_t;

static int mock_write_fn(void *ctx, const char *data, uint32_t len)
{
    mock_w_t *mw = (mock_w_t *)ctx;
    mw->calls++;
    if (mw->fail || mw->len + len > (uint32_t)sizeof(mw->out))
        return -1;
    memcpy(mw->out + mw->len, data, len);
    mw->len += len;
    return 0;
}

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
    uint32_t i;

    z63_gyro_ring_init(&ring);
    assert(z63_gyro_ring_push(&ring, &in) == 0);
    assert(z63_gyro_ring_pop(&ring, &out) == 1);
    assert(out.v[0] == -123 && out.v[5] == 30 && out.evr_mode == 3u);
    assert(z63_gyro_ring_pop(&ring, &out) == 0);

    /* ring full: cap-1 items fit, the next one is dropped and counted; order is kept */
    z63_gyro_ring_init(&ring);
    for (i = 0; i < Z63_GYRO_RING_CAP - 1u; i++) {
        in.ts_ticks = i;
        assert(z63_gyro_ring_push(&ring, &in) == 0);
    }
    assert(z63_gyro_ring_push(&ring, &in) == -1 && ring.dropped == 1u);
    for (i = 0; i < Z63_GYRO_RING_CAP - 1u; i++) {
        assert(z63_gyro_ring_pop(&ring, &out) == 1 && out.ts_ticks == i);
    }
    assert(z63_gyro_ring_pop(&ring, &out) == 0);
    in.ts_ticks = 180000ULL;
    assert(z63_gyro_ring_push(&ring, &in) == 0 && z63_gyro_ring_pop(&ring, &out) == 1);

    /* header: tscale = 1/tick_hz for the real counter frequency */
    int n1 = z63_gcsv_format_header(buf, sizeof(buf), 90000ULL);
    assert(n1 > 0 && strstr(buf, "tscale,0.000011111111111111\n") != NULL);
    assert(strstr(buf, "t,gx,gy,gz\n") != NULL);
    assert(strstr(buf, "ax") == NULL && strstr(buf, "ascale") == NULL);
    assert(z63_gcsv_format_header(buf, sizeof(buf), 24000000ULL) > 0);
    assert(strstr(buf, "tscale,0.000000041666666667\n") != NULL);
    assert(z63_gcsv_format_header(buf, sizeof(buf), 1000000000ULL) > 0);
    assert(strstr(buf, "tscale,0.000000001000000000\n") != NULL);
    assert(z63_gcsv_format_header(buf, sizeof(buf), 0ULL) == -1);
    assert(z63_gcsv_format_header(buf, 16u, 90000ULL) == -1);
    n1 = z63_gcsv_format_header(buf, sizeof(buf), 90000ULL);

    int n2 = z63_gcsv_format_sample(buf, sizeof(buf), &out);
    assert(n2 > 0 && strcmp(buf, "180000,-123,456,-789\n") == 0);

    int n3 = z63_ibis_format_header(buf, sizeof(buf));
    assert(n3 > 0 && strstr(buf, "evr_mode,flag0,flag1") != NULL);

    int n4 = z63_ibis_format_sample(buf, sizeof(buf), &out);
    assert(n4 > 0 && strcmp(buf, "180000,3,1,2,-123,456,-789,10,-20,30,4660,999999\n") == 0);

    /* Video path + stem extraction: temp names always match; final names require active rec_state */
    {
        char dir[48], stem[16];
        assert(z63_gyro_extract_video_path("A:\\DCIM\\100NCZ63\\DSC_0042.~OV", 10u, 0u, dir, stem) == 1 &&
               strcmp(dir, "A:\\DCIM\\100NCZ63\\") == 0 && strcmp(stem, "DSC_0042") == 0);
        assert(z63_gcsv_make_sidecar_path(dir, stem, buf, sizeof(buf)) == 30 &&
               strcmp(buf, "A:\\DCIM\\100NCZ63\\DSC_0042.GCSV") == 0);

        assert(z63_gyro_extract_video_stem("DSC_0042.~OV", 10u, 0u, stem) == 1 && strcmp(stem, "DSC_0042") == 0);
        assert(z63_gyro_extract_video_stem("A:\\DCIM\\100NCZ63\\DSC_0123.MOV", 5u, 2u, stem) == 1 &&
               strcmp(stem, "DSC_0123") == 0);
        assert(z63_gyro_extract_video_stem("DSC_0123.MOV", 5u, 0u, stem) == 0);
        assert(z63_gyro_extract_video_stem("DSC_0123.NEV", 6u, 1u, stem) == 1 && strcmp(stem, "DSC_0123") == 0);
        assert(z63_gyro_extract_video_stem("DSC_0123.JPG", 0u, 2u, stem) == 0);

        assert(z63_gcsv_make_filename("DSC_0123", buf, sizeof(buf), 1) == 18 &&
               strcmp(buf, "GYRO/DSC_0123.GCSV") == 0);
        assert(z63_gcsv_make_filename("DSC_0123", buf, sizeof(buf), 0) == 13 &&
               strcmp(buf, "DSC_0123.GCSV") == 0);
    }

    /* Buffered batch writer accumulates small writes and flushes on capacity & explicit flush */
    {
        mock_w_t mw;
        char wbuf[16];
        z63_gcsv_writer_t w;
        memset(&mw, 0, sizeof(mw));
        z63_gcsv_writer_init(&w, wbuf, (uint32_t)sizeof(wbuf), mock_write_fn, &mw);
        assert(z63_gcsv_writer_write(&w, "hello,", 6u) == 0);
        assert(mw.calls == 0);
        assert(z63_gcsv_writer_write(&w, "world!12345", 11u) == 0);
        assert(mw.calls == 1 && mw.len == 16u);
        assert(z63_gcsv_writer_flush(&w) == 0);
        assert(mw.calls == 2 && mw.len == 17u);
        assert(memcmp(mw.out, "hello,world!12345", 17u) == 0 && w.errors == 0u);

        mw.fail = 1;
        assert(z63_gcsv_writer_write(&w, "ab", 2u) == 0);
        assert(z63_gcsv_writer_flush(&w) == -1 && w.errors == 1u);
    }

    printf("test_gcsv passed (%d, %d, %d, %d bytes)\n", n1, n2, n3, n4);
    return 0;
}
