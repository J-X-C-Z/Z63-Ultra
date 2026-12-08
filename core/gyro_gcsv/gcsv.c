#include "gcsv.h"

static int append_str(char *out, size_t cap, size_t *pos, const char *s)
{
    while (*s) {
        if (*pos + 1 >= cap) return -1;
        out[(*pos)++] = *s++;
    }
    return 0;
}

static int append_u64(char *out, size_t cap, size_t *pos, uint64_t v)
{
    char tmp[24];
    int n = 0;
    if (v == 0) {
        if (*pos + 1 >= cap) return -1;
        out[(*pos)++] = '0';
        return 0;
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    while (n > 0) {
        if (*pos + 1 >= cap) return -1;
        out[(*pos)++] = tmp[--n];
    }
    return 0;
}

static int append_i32(char *out, size_t cap, size_t *pos, int32_t v)
{
    uint64_t uv;
    if (v < 0) {
        if (*pos + 1 >= cap) return -1;
        out[(*pos)++] = '-';
        uv = (uint64_t)(-(int64_t)v);
    } else {
        uv = (uint64_t)v;
    }
    return append_u64(out, cap, pos, uv);
}

int z63_gcsv_format_header(char *out, size_t cap, double tscale_s, double gscale, double ascale)
{
    (void)tscale_s;
    (void)gscale;
    (void)ascale;
    size_t pos = 0;
    const char *hdr =
        "GYROFLOW IMU LOG\n"
        "version,1.3\n"
        "id,Nikon_Z6III_Z63Ultra\n"
        "orientation,XYZ\n"
        "tscale,0.000011111111\n"
        "gscale,0.001\n"
        "ascale,0.001\n"
        "t,gx,gy,gz\n";
    if (!out || cap == 0) return -1;
    if (append_str(out, cap, &pos, hdr) < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}

int z63_gcsv_format_sample(char *out, size_t cap, uint64_t ts_ticks, const z63_evr_gyro_raw_t *raw)
{
    size_t pos = 0;
    if (!out || cap == 0 || !raw) return -1;
    if (append_u64(out, cap, &pos, ts_ticks) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0) return -1;
    if (append_i32(out, cap, &pos, raw->v[0]) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0) return -1;
    if (append_i32(out, cap, &pos, raw->v[1]) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0) return -1;
    if (append_i32(out, cap, &pos, raw->v[2]) < 0) return -1;
    if (append_str(out, cap, &pos, "\n") < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}
