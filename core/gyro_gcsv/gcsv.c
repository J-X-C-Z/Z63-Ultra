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

void z63_gyro_ring_init(z63_gyro_ring_t *r)
{
    if (!r) return;
    r->head = 0;
    r->tail = 0;
    r->dropped = 0;
}

int z63_gyro_ring_push(z63_gyro_ring_t *r, const z63_evr_sample_t *s)
{
    uint32_t next;
    if (!r || !s) return -1;
    next = (r->head + 1u) % Z63_GYRO_RING_CAP;
    if (next == r->tail) {
        r->dropped++;
        return -1;
    }
    r->items[r->head] = *s;
    r->head = next;
    return 0;
}

int z63_gyro_ring_pop(z63_gyro_ring_t *r, z63_evr_sample_t *out)
{
    if (!r || !out || r->tail == r->head) return 0;
    *out = r->items[r->tail];
    r->tail = (r->tail + 1u) % Z63_GYRO_RING_CAP;
    return 1;
}

int z63_gcsv_format_header(char *out, size_t cap)
{
    size_t pos = 0;
    const char *hdr =
        "GYROFLOW IMU LOG\n"
        "version,1.3\n"
        "id,Nikon_Z6III_Z63Ultra\n"
        "orientation,XYZ\n"
        "tscale,0.000011111111\n"
        "gscale,0.001\n"
        "ascale,0.001\n"
        "t,gx,gy,gz,ax,ay,az\n";
    if (!out || cap == 0) return -1;
    if (append_str(out, cap, &pos, hdr) < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}

int z63_gcsv_format_sample(char *out, size_t cap, const z63_evr_sample_t *s)
{
    size_t pos = 0;
    int i;
    if (!out || cap == 0 || !s) return -1;
    if (append_u64(out, cap, &pos, s->ts_ticks) < 0) return -1;
    for (i = 0; i < 6; i++) {
        if (append_str(out, cap, &pos, ",") < 0) return -1;
        if (append_i32(out, cap, &pos, s->v[i]) < 0) return -1;
    }
    if (append_str(out, cap, &pos, "\n") < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}

int z63_ibis_format_header(char *out, size_t cap)
{
    size_t pos = 0;
    const char *hdr = "ts_ticks,evr_mode,flag0,flag1,v0,v1,v2,v3,v4,v5,param32,param64\n";
    if (!out || cap == 0) return -1;
    if (append_str(out, cap, &pos, hdr) < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}

int z63_ibis_format_sample(char *out, size_t cap, const z63_evr_sample_t *s)
{
    size_t pos = 0;
    int i;
    if (!out || cap == 0 || !s) return -1;
    if (append_u64(out, cap, &pos, s->ts_ticks) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0 || append_u64(out, cap, &pos, s->evr_mode) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0 || append_u64(out, cap, &pos, s->msg7_flags[0]) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0 || append_u64(out, cap, &pos, s->msg7_flags[1]) < 0) return -1;
    for (i = 0; i < 6; i++) {
        if (append_str(out, cap, &pos, ",") < 0) return -1;
        if (append_i32(out, cap, &pos, s->v[i]) < 0) return -1;
    }
    if (append_str(out, cap, &pos, ",") < 0 || append_u64(out, cap, &pos, s->param32) < 0) return -1;
    if (append_str(out, cap, &pos, ",") < 0 || append_u64(out, cap, &pos, s->param64) < 0) return -1;
    if (append_str(out, cap, &pos, "\n") < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}
