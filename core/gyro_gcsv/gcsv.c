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

/*
 * Single-producer (e-VR task) / single-consumer (NLoader foreground) ring across two cores:
 * the producer publishes `head` with release after writing the item; the consumer reads
 * `head` with acquire before the item and publishes `tail` with release after copying it.
 */
int z63_gyro_ring_push(z63_gyro_ring_t *r, const z63_evr_sample_t *s)
{
    uint32_t head, next, tail;
    if (!r || !s) return -1;
    head = __atomic_load_n(&r->head, __ATOMIC_RELAXED);
    next = (head + 1u) % Z63_GYRO_RING_CAP;
    tail = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    if (next == tail) {
        (void)__atomic_fetch_add(&r->dropped, 1u, __ATOMIC_RELAXED);
        return -1;
    }
    r->items[head] = *s;
    __atomic_store_n(&r->head, next, __ATOMIC_RELEASE);
    return 0;
}

int z63_gyro_ring_pop(z63_gyro_ring_t *r, z63_evr_sample_t *out)
{
    uint32_t head, tail;
    if (!r || !out) return 0;
    head = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    tail = __atomic_load_n(&r->tail, __ATOMIC_RELAXED);
    if (tail == head) return 0;
    *out = r->items[tail];
    __atomic_store_n(&r->tail, (tail + 1u) % Z63_GYRO_RING_CAP, __ATOMIC_RELEASE);
    return 1;
}

uint32_t z63_gyro_ring_dropped(const z63_gyro_ring_t *r)
{
    if (!r) return 0u;
    return __atomic_load_n(&r->dropped, __ATOMIC_RELAXED);
}

/* Append 1/tick_hz as a decimal with 18 fractional digits (integer arithmetic only). */
static int append_tscale(char *out, size_t cap, size_t *pos, uint64_t tick_hz)
{
    const uint64_t one = 1000000000000000000ULL;
    uint64_t scaled = (one + tick_hz / 2ULL) / tick_hz;
    uint64_t ip = scaled / one;
    uint64_t fp = scaled % one;
    uint64_t div;
    if (append_u64(out, cap, pos, ip) < 0 || append_str(out, cap, pos, ".") < 0) return -1;
    for (div = one / 10ULL; div > 0ULL; div /= 10ULL) {
        char d[2];
        d[0] = (char)('0' + (fp / div) % 10ULL);
        d[1] = '\0';
        if (append_str(out, cap, pos, d) < 0) return -1;
    }
    return 0;
}

int z63_gcsv_format_header(char *out, size_t cap, uint64_t tick_hz)
{
    size_t pos = 0;
    if (!out || cap == 0 || tick_hz == 0ULL) return -1;
    if (append_str(out, cap, &pos,
            "GYROFLOW IMU LOG\n"
            "version,1.3\n"
            "id,Nikon_Z6III_Z63Ultra\n"
            "orientation,XYZ\n"
            "tscale,") < 0) return -1;
    if (append_tscale(out, cap, &pos, tick_hz) < 0) return -1;
    if (append_str(out, cap, &pos,
            "\n"
            "gscale,0.001\n"
            "t,gx,gy,gz\n") < 0) return -1;
    out[pos] = '\0';
    return (int)pos;
}

int z63_gcsv_format_sample(char *out, size_t cap, const z63_evr_sample_t *s)
{
    size_t pos = 0;
    int i;
    if (!out || cap == 0 || !s) return -1;
    if (append_u64(out, cap, &pos, s->ts_ticks) < 0) return -1;
    for (i = 0; i < 3; i++) {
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

static int is_stem_char(char c)
{
    return ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') ? 1 : 0;
}

int z63_gyro_extract_video_path(const char *dcf_path, uint32_t type_idx,
                                uint32_t rec_state, char out_dir[48], char out_stem[16])
{
    const char *base, *p;
    uint32_t len = 0u, dir_len = 0u;
    int is_temp, is_final;

    if (out_dir)
        out_dir[0] = '\0';
    if (!dcf_path || !out_stem)
        return 0;
    out_stem[0] = '\0';

    is_temp  = (type_idx == 9u || type_idx == 10u || type_idx == 11u) ? 1 : 0; /* ~EV, ~OV, ~P4 */
    is_final = (type_idx == 5u || type_idx == 6u || type_idx == 7u) ? 1 : 0;   /* MOV, NEV/R3D, MP4 */
    if (!is_temp && !(is_final && rec_state != 0u))
        return 0;

    base = dcf_path;
    for (p = dcf_path; *p; p++) {
        if (*p == '/' || *p == '\\')
            base = p + 1;
    }

    while (base[len] && base[len] != '.') {
        if (!is_stem_char(base[len]) || len >= 15u)
            return 0;
        out_stem[len] = base[len];
        len++;
    }
    if (len == 0u || base[len] != '.')
        return 0;
    out_stem[len] = '\0';

    if (out_dir && base > dcf_path) {
        dir_len = (uint32_t)(base - dcf_path);
        /* Only propagate directory prefix when it includes a drive root (e.g. "A:\DCIM\..."). */
        if (dir_len >= 4u && dir_len < 48u && dcf_path[1] == ':' &&
            (dcf_path[2] == '\\' || dcf_path[2] == '/')) {
            uint32_t i;
            for (i = 0u; i < dir_len; i++)
                out_dir[i] = dcf_path[i];
            out_dir[dir_len] = '\0';
        }
    }
    return 1;
}

int z63_gyro_extract_video_stem(const char *dcf_name, uint32_t type_idx,
                                uint32_t rec_state, char out_stem[16])
{
    return z63_gyro_extract_video_path(dcf_name, type_idx, rec_state, NULL, out_stem);
}

int z63_gcsv_make_filename(const char *stem, char *out, size_t cap, int with_dir)
{
    size_t pos = 0u;
    if (!stem || !stem[0] || !out || cap == 0u)
        return -1;
    if (with_dir && append_str(out, cap, &pos, "GYRO/") < 0)
        return -1;
    if (append_str(out, cap, &pos, stem) < 0)
        return -1;
    if (append_str(out, cap, &pos, ".GCSV") < 0)
        return -1;
    out[pos] = '\0';
    return (int)pos;
}

int z63_gcsv_make_sidecar_path(const char *dir, const char *stem, char *out, size_t cap)
{
    size_t pos = 0u;
    if (!dir || !dir[0] || !stem || !stem[0] || !out || cap == 0u)
        return -1;
    if (append_str(out, cap, &pos, dir) < 0)
        return -1;
    if (append_str(out, cap, &pos, stem) < 0)
        return -1;
    if (append_str(out, cap, &pos, ".GCSV") < 0)
        return -1;
    out[pos] = '\0';
    return (int)pos;
}

void z63_gcsv_writer_init(z63_gcsv_writer_t *w, char *buf, uint32_t cap,
                          z63_gcsv_write_fn write_fn, void *ctx)
{
    if (!w) return;
    w->buf      = buf;
    w->cap      = buf ? cap : 0u;
    w->pos      = 0u;
    w->write_fn = write_fn;
    w->ctx      = ctx;
    w->errors   = 0u;
}

int z63_gcsv_writer_flush(z63_gcsv_writer_t *w)
{
    int rc;
    if (!w) return -1;
    if (w->pos == 0u) return 0;
    if (!w->write_fn || !w->buf) {
        w->pos = 0u;
        w->errors++;
        return -1;
    }
    rc = w->write_fn(w->ctx, w->buf, w->pos);
    w->pos = 0u;
    if (rc != 0) {
        w->errors++;
        return -1;
    }
    return 0;
}

int z63_gcsv_writer_write(z63_gcsv_writer_t *w, const char *data, uint32_t len)
{
    uint32_t off = 0u;
    if (!w || (!data && len > 0u)) return -1;
    if (len == 0u) return 0;

    if (!w->buf || w->cap == 0u) {
        if (!w->write_fn || w->write_fn(w->ctx, data, len) != 0) {
            w->errors++;
            return -1;
        }
        return 0;
    }

    while (off < len) {
        uint32_t avail = w->cap - w->pos;
        uint32_t take = len - off;
        uint32_t i;
        if (avail == 0u) {
            if (z63_gcsv_writer_flush(w) != 0)
                return -1;
            avail = w->cap;
        }
        if (take > avail)
            take = avail;
        for (i = 0u; i < take; i++)
            w->buf[w->pos + i] = data[off + i];
        w->pos += take;
        off += take;
        if (w->pos == w->cap && z63_gcsv_writer_flush(w) != 0)
            return -1;
    }
    return 0;
}
