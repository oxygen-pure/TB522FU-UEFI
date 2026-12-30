/* mojito_sensors.c - user-mode SSC/QRTR client for TB522FU (mojito) on Windows.
 *
 * Talks to \\.\MojitoSsc (mojito_batt.sys) for raw QRTR packets over the ADSP
 * IPCRTR GLINK channel, discovers the SSC service, enables accelerometer,
 * gyroscope, ambient light and ADS610X0 proximity (ToF) sensors, and writes
 * the 0x20-byte records that qcom_sensors.sys polls from \\.\QcomSensorData.
 */
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef int int32_t;
typedef unsigned long DWORD;
typedef unsigned long ULONG;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef long LONG;
typedef void *HANDLE;
typedef void *LPVOID;
typedef const char *LPCSTR;
typedef char *LPSTR;
typedef unsigned long long ULONGLONG;

#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1UL
#define FILE_SHARE_WRITE 2UL
#define OPEN_EXISTING 3UL
#define OPEN_ALWAYS 4UL
#define FILE_ATTRIBUTE_NORMAL 0x80UL
#define FILE_APPEND_DATA 0x0004UL
#define FILE_WRITE_ATTRIBUTES 0x0100UL
#define FILE_BEGIN 0
#define FILE_END 2

#define CTL_CODE(DeviceType, Function, Method, Access) (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#define METHOD_BUFFERED 0
#define FILE_ANY_ACCESS 0

#define MJT_SSC_SEND        CTL_CODE(0x8300, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJT_SSC_RECV        CTL_CODE(0x8300, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJT_SSC_STATUS      CTL_CODE(0x8300, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJT_SSC_SET_RECORD  CTL_CODE(0x8300, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)

__declspec(dllimport) HANDLE CreateFileA(LPCSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL CloseHandle(HANDLE);
__declspec(dllimport) BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) DWORD SetFilePointer(HANDLE, LONG, LONG *, DWORD);
__declspec(dllimport) DWORD GetLastError(void);
__declspec(dllimport) DWORD GetCurrentProcessId(void);
__declspec(dllimport) void Sleep(DWORD);
__declspec(dllimport) ULONGLONG GetTickCount64(void);
__declspec(dllimport) void ExitProcess(DWORD);

void *memcpy(void *d, const void *s, unsigned long long n) {
    unsigned char *dd = (unsigned char *)d; const unsigned char *ss = (const unsigned char *)s;
    while (n--) *dd++ = *ss++;
    return d;
}
void *memset(void *d, int c, unsigned long long n) {
    unsigned char *dd = (unsigned char *)d; while (n--) *dd++ = (unsigned char)c; return d;
}
static int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
static unsigned long long strlen(const char *s) { unsigned long long n = 0; while (s[n]) n++; return n; }
static char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
static char *strncpy(char *d, const char *s, unsigned long long n) { unsigned long long i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }

/* ---------- logging ---------- */
static HANDLE g_log = INVALID_HANDLE_VALUE;
static void log_open(void) {
    g_log = CreateFileA("C:\\Windows\\Temp\\mojito_sensors.log", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
}
static void log_str(const char *s) {
    DWORD w = 0;
    if (g_log == INVALID_HANDLE_VALUE) return;
    WriteFile(g_log, s, (DWORD)strlen(s), &w, 0);
}
static void log_kv(const char *k, long long v) {
    char buf[128]; int i = 0, neg = 0; unsigned long long u;
    while (*k && i < 80) buf[i++] = *k++;
    buf[i++] = '=';
    if (v < 0) { neg = 1; u = (unsigned long long)(-v); } else u = (unsigned long long)v;
    { char tmp[32]; int j = 0; if (!u) tmp[j++] = '0'; while (u) { tmp[j++] = (char)('0' + (u % 10)); u /= 10; } if (neg) buf[i++] = '-'; while (j--) buf[i++] = tmp[j]; }
    buf[i++] = '\n'; buf[i] = 0;
    log_str(buf);
}

/* ---------- device I/O ---------- */
static HANDLE g_ssc = INVALID_HANDLE_VALUE;
static HANDLE g_qsd = INVALID_HANDLE_VALUE;

static HANDLE open_dev(const char *path) {
    return CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
}
static int dev_ioctl(HANDLE h, DWORD code, void *in, DWORD inlen, void *out, DWORD outlen, DWORD *ret) {
    DWORD r = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!DeviceIoControl(h, code, in, inlen, out, outlen, &r, 0)) return 0;
    if (ret) *ret = r;
    return 1;
}

/* ---------- QRTR ---------- */
#define QRTR_LOCAL_NODE 1u
static uint32_t g_local_port = 0x4000u;
static uint32_t g_port_base = 0x4000u;
#define QRTR_PORT_CTRL  0xfffffffeu
#define QRTR_NODE_BCAST 0xffffffffu
#define QRTR_TYPE_DATA  1u
#define QRTR_TYPE_HELLO 2u
#define QRTR_TYPE_NEW_SERVER 4u

typedef struct {
    uint32_t version, type, src_node, src_port, confirm_rx, size, dst_node, dst_port;
} QRTR_HDR;

static int qrtr_send(uint32_t node, uint32_t port, uint32_t type, const uint8_t *payload, uint32_t plen) {
    uint8_t pkt[8192];
    uint32_t total = 32 + ((plen + 3) & ~3u);
    if (total > sizeof(pkt)) return 0;
    memset(pkt, 0, total);
    *(uint32_t *)(pkt + 0) = 1;
    *(uint32_t *)(pkt + 4) = type;
    *(uint32_t *)(pkt + 8) = QRTR_LOCAL_NODE;
    *(uint32_t *)(pkt + 12) = g_local_port;
    *(uint32_t *)(pkt + 16) = 0;
    *(uint32_t *)(pkt + 20) = plen;
    *(uint32_t *)(pkt + 24) = node;
    *(uint32_t *)(pkt + 28) = port;
    if (plen) memcpy(pkt + 32, payload, plen);
    return dev_ioctl(g_ssc, MJT_SSC_SEND, pkt, total, 0, 0, 0);
}
/* QRTR flow control: when the sender sets confirm_rx, the receiver must
 * reply with QRTR_TYPE_RESUME_TX or the sender pauses after 10 packets. */
static void qrtr_maybe_resume(const uint8_t *raw, uint32_t len) {
    uint8_t pkt[52];
    uint32_t src_node, src_port, confirm, dst_node, dst_port;
    if (len < 32 || raw[0] != 1) return;
    src_node = *(const uint32_t *)(raw + 8);
    src_port = *(const uint32_t *)(raw + 12);
    confirm = *(const uint32_t *)(raw + 16);
    dst_node = *(const uint32_t *)(raw + 24);
    dst_port = *(const uint32_t *)(raw + 28);
    if (!confirm) return;
    memset(pkt, 0, sizeof(pkt));
    *(uint32_t *)(pkt + 0) = 1;
    *(uint32_t *)(pkt + 4) = 7;              /* QRTR_TYPE_RESUME_TX */
    *(uint32_t *)(pkt + 8) = dst_node;
    *(uint32_t *)(pkt + 12) = dst_port;
    *(uint32_t *)(pkt + 20) = 20;
    *(uint32_t *)(pkt + 24) = src_node;
    *(uint32_t *)(pkt + 28) = src_port;
    *(uint32_t *)(pkt + 32) = 7;             /* ctrl cmd */
    *(uint32_t *)(pkt + 36) = dst_node;      /* client.node = us */
    *(uint32_t *)(pkt + 40) = dst_port;      /* client.port = us */
    dev_ioctl(g_ssc, MJT_SSC_SEND, pkt, sizeof(pkt), 0, 0, 0);
}
static int qrtr_recv(uint8_t *buf, uint32_t cap, uint32_t timeout_ms) {
    uint8_t tmp[8192];
    DWORD ret = 0;
    if (cap > sizeof(tmp)) cap = sizeof(tmp);
    if (!dev_ioctl(g_ssc, MJT_SSC_RECV, &timeout_ms, 4, tmp, cap, &ret)) return -1;
    if (ret < 4) return -1;
    {
        uint32_t len = *(uint32_t *)tmp;
        if (len > ret - 4) len = ret - 4;
        memcpy(buf, tmp + 4, len);
        qrtr_maybe_resume(buf, len);
        return (int)len;
    }
}
static int qrtr_parse(const uint8_t *buf, uint32_t len, QRTR_HDR *h, const uint8_t **payload, uint32_t *plen) {
    if (len < 32) return 0;
    if (buf[0] == 1) {
        h->version = *(const uint32_t *)(buf + 0);
        h->type = *(const uint32_t *)(buf + 4);
        h->src_node = *(const uint32_t *)(buf + 8);
        h->src_port = *(const uint32_t *)(buf + 12);
        h->confirm_rx = *(const uint32_t *)(buf + 16);
        h->size = *(const uint32_t *)(buf + 20);
        h->dst_node = *(const uint32_t *)(buf + 24);
        h->dst_port = *(const uint32_t *)(buf + 28);
        if (32 + h->size > len) return 0;
        *payload = buf + 32; *plen = h->size; return 1;
    }
    if (buf[0] == 3) {
        uint8_t optlen = buf[3];
        if (16 + optlen > len) return 0;
        h->version = 3;
        h->type = buf[1];
        h->size = *(const uint32_t *)(buf + 4);
        h->src_node = *(const uint16_t *)(buf + 8);
        h->src_port = *(const uint16_t *)(buf + 10);
        h->dst_node = *(const uint16_t *)(buf + 12);
        h->dst_port = *(const uint16_t *)(buf + 14);
        if (16 + optlen + h->size > len) return 0;
        *payload = buf + 16 + optlen; *plen = h->size; return 1;
    }
    return 0;
}

/* ---------- protobuf ---------- */
typedef struct { uint8_t *p; uint32_t len, cap; int err; } PB;
static void pb_init(PB *b, uint8_t *p, uint32_t cap) { b->p = p; b->len = 0; b->cap = cap; b->err = 0; }
static void pb_byte(PB *b, uint8_t v) { if (b->len < b->cap) b->p[b->len++] = v; else b->err = 1; }
static void pb_varint(PB *b, uint64_t v) { while (v >= 0x80) { pb_byte(b, (uint8_t)(v | 0x80)); v >>= 7; } pb_byte(b, (uint8_t)v); }
static void pb_tag(PB *b, uint32_t field, uint32_t wt) { pb_varint(b, ((uint64_t)field << 3) | wt); }
static void pb_varint_field(PB *b, uint32_t field, uint64_t v) { pb_tag(b, field, 0); pb_varint(b, v); }
static void pb_bytes(PB *b, uint32_t field, const uint8_t *d, uint32_t n) { uint32_t i; pb_tag(b, field, 2); pb_varint(b, n); for (i = 0; i < n; i++) pb_byte(b, d[i]); }
static void pb_string(PB *b, uint32_t field, const char *s) { pb_bytes(b, field, (const uint8_t *)s, (uint32_t)strlen(s)); }
static void pb_fixed32(PB *b, uint32_t field, uint32_t v) { uint32_t i; pb_tag(b, field, 5); for (i = 0; i < 4; i++) pb_byte(b, (uint8_t)(v >> (8 * i))); }
static void pb_fixed64(PB *b, uint32_t field, uint64_t v) { uint32_t i; pb_tag(b, field, 1); for (i = 0; i < 8; i++) pb_byte(b, (uint8_t)(v >> (8 * i))); }
static void pb_float(PB *b, uint32_t field, float f) { union { float f; uint32_t u; } u; u.f = f; pb_fixed32(b, field, u.u); }

static int pb_get_varint(const uint8_t **pp, const uint8_t *end, uint64_t *v) {
    uint64_t r = 0; int shift = 0;
    while (*pp < end && shift < 64) {
        uint8_t b = *(*pp)++;
        r |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) { *v = r; return 1; }
        shift += 7;
    }
    return 0;
}
static int pb_skip(const uint8_t **pp, const uint8_t *end, uint32_t wt) {
    uint64_t v;
    switch (wt) {
    case 0: return pb_get_varint(pp, end, &v);
    case 1: if (*pp + 8 > end) return 0; *pp += 8; return 1;
    case 2: if (!pb_get_varint(pp, end, &v)) return 0; if (*pp + v > end) return 0; *pp += v; return 1;
    case 5: if (*pp + 4 > end) return 0; *pp += 4; return 1;
    default: return 0;
    }
}
static int parse_uid(const uint8_t *p, const uint8_t *end, uint64_t *low, uint64_t *high) {
    *low = *high = 0;
    while (p < end) {
        uint64_t key;
        if (!pb_get_varint(&p, end, &key)) return 0;
        uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
        if (field == 1 && wt == 1) { if (p + 8 > end) return 0; memcpy(low, p, 8); p += 8; }
        else if (field == 2 && wt == 1) { if (p + 8 > end) return 0; memcpy(high, p, 8); p += 8; }
        else if (!pb_skip(&p, end, wt)) return 0;
    }
    return 1;
}

static uint32_t build_client_request(uint8_t *out, uint32_t cap, uint64_t uid_low, uint64_t uid_high, uint32_t msg_id, const uint8_t *msg, uint32_t msg_len) {
    uint8_t uid[32], cfg[16], body[1024], req[1200];
    PB pu, pc, pb, pr;
    pb_init(&pu, uid, sizeof(uid)); pb_fixed64(&pu, 1, uid_low); pb_fixed64(&pu, 2, uid_high);
    pb_init(&pc, cfg, sizeof(cfg)); pb_varint_field(&pc, 1, 1); pb_varint_field(&pc, 2, 0);
    pb_init(&pb, body, sizeof(body)); if (msg && msg_len) pb_bytes(&pb, 2, msg, msg_len);
    pb_init(&pr, req, sizeof(req));
    pb_bytes(&pr, 1, uid, pu.len);
    pb_fixed32(&pr, 2, msg_id);
    pb_bytes(&pr, 3, cfg, pc.len);
    pb_bytes(&pr, 4, body, pb.len);
    if (pr.err || pr.len > cap) return 0;
    memcpy(out, req, pr.len);
    return pr.len;
}
static uint32_t build_suid_request(uint8_t *out, uint32_t cap, const char *data_type, int enable_updates, int only_default) {
    PB p; pb_init(&p, out, cap);
    pb_string(&p, 1, data_type);
    pb_varint_field(&p, 2, enable_updates ? 1 : 0);
    pb_varint_field(&p, 3, only_default ? 1 : 0);
    return p.err ? 0 : p.len;
}
static uint32_t build_attr_request(uint8_t *out, uint32_t cap) {
    PB p; pb_init(&p, out, cap); pb_varint_field(&p, 2, 0); return p.err ? 0 : p.len;
}
static uint32_t build_enable_request(uint8_t *out, uint32_t cap, float rate) {
    PB p; pb_init(&p, out, cap); pb_float(&p, 1, rate); return p.err ? 0 : p.len;
}

/* ---------- SSC state ---------- */
#define SUID_LOW  0xABABABABABABABABULL
#define SUID_HIGH 0xABABABABABABABABULL
#define MSG_REQ_SUID 512
#define MSG_RSP_SUID 768
#define MSG_REQ_ATTR 1
#define MSG_RSP_ATTR 128
#define MSG_REQ_ENABLE_CONT 513
#define MSG_REQ_ENABLE_ONCHANGE 514
#define MSG_RSP_ENABLE 768
#define MSG_REPORT_MEAS 1025
#define MSG_REPORT_PROX 769

typedef struct {
    const char *data_type;
    uint64_t uid_low, uid_high;
    int found, available, stream_type;
    float sample_rate;
    int record_id;
    float scale;
    int32_t max_val;
    int enabled;
} SENSOR;

static SENSOR g_sensors[] = {
    { "accel", 0, 0, 0, 0, 0, 0.0f, 3, 101.9716f, 16000, 0 },
    { "gyro", 0, 0, 0, 0, 0, 0.0f, 2, 57295.78f, 2000000, 0 },
    { "ambient_light", 0, 0, 0, 0, 0, 0.0f, 0, 1000.0f, 1000000000, 0 },
    { "proximity", 0, 0, 0, 0, 0, 0.0f, 4, 1.0f, 65535, 0 },
};
#define N_SENSORS ((int)(sizeof(g_sensors) / sizeof(g_sensors[0])))

static uint32_t g_ssc_node = 0, g_ssc_port = 0;
static uint16_t g_txn = 0;
static volatile int g_stop = 0;
static ULONGLONG g_endt = 0;

typedef struct {
    uint64_t uid_low, uid_high;
    uint32_t msg_id;
    uint32_t len;
    uint8_t data[1024];
} SSC_RESP;
static SSC_RESP g_resp_q[16];
static int g_resp_count = 0;

static int qmi_find_tlv(const uint8_t *qmi, uint32_t qmi_len, uint8_t type, const uint8_t **val, uint16_t *vlen) {
    uint32_t pos = 7;
    if (qmi_len < 7) return 0;
    while (pos + 3 <= qmi_len) {
        uint8_t t = qmi[pos];
        uint16_t l = (uint16_t)(qmi[pos + 1] | (qmi[pos + 2] << 8));
        if (pos + 3 + l > qmi_len) return 0;
        if (t == type) { *val = qmi + pos + 3; *vlen = l; return 1; }
        pos += 3 + l;
    }
    return 0;
}

static void write_record(int id, const uint8_t *rec) {
    uint8_t in[4 + 0x20];
    *(uint32_t *)in = (uint32_t)id;
    memcpy(in + 4, rec, 0x20);
    dev_ioctl(g_ssc, MJT_SSC_SET_RECORD, in, sizeof(in), 0, 0, 0);
}

static void handle_proximity(const SENSOR *s, const uint8_t *p, uint32_t len) {
    uint8_t rec[0x20];
    int32_t near = 0, distance = 0, accuracy = 0;
    int have_near = 0;
    const uint8_t *end = p + len;
    static int32_t last_near = -1, last_dist = -1, last_acc = -1;
    memset(rec, 0, sizeof(rec));
    while (p < end) {
        uint64_t key, v;
        if (!pb_get_varint(&p, end, &key)) break;
        uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
        if (wt == 0) {
            if (!pb_get_varint(&p, end, &v)) break;
            if (field == 1) { near = (int32_t)v; have_near = 1; }
            else if (field == 2) distance = (int32_t)v;
            else if (field == 3) accuracy = (int32_t)v;
        } else if (!pb_skip(&p, end, wt)) break;
    }
    if (!have_near) return;
    if (distance < 0) distance = 0;
    if (near != 1) near = 0;
    *(int32_t *)(rec + 0) = near;
    *(int32_t *)(rec + 4) = distance;
    *(int32_t *)(rec + 8) = accuracy;
    *(uint32_t *)(rec + 0x14) = 0;
    write_record(s->record_id, rec);
    if (near != last_near || distance != last_dist || accuracy != last_acc) {
        last_near = near; last_dist = distance; last_acc = accuracy;
        log_str("prox "); log_kv("near", near); log_kv("prox_distance_raw", distance); log_kv("accuracy", accuracy);
    }
}

static void handle_measurement(const SENSOR *s, const uint8_t *p, uint32_t len) {
    uint8_t rec[0x20];
    float f[4] = { 0, 0, 0, 0 };
    int nf = 0, acc = 0;
    const uint8_t *end = p + len;
    memset(rec, 0, sizeof(rec));
    if (s->record_id == 4) { handle_proximity(s, p, len); return; }
    while (p < end) {
        uint64_t key, v;
        if (!pb_get_varint(&p, end, &key)) break;
        uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
        if (field == 1 && wt == 5) {
            if (p + 4 > end) break;
            if (nf < 4) memcpy(&f[nf], p, 4);
            nf++; p += 4;
        } else if (field == 1 && wt == 2) {
            uint64_t l; const uint8_t *q; uint32_t k;
            if (!pb_get_varint(&p, end, &l) || p + l > end) break;
            q = p; p += l;
            for (k = 0; k + 4 <= l; k += 4) {
                if (nf < 4) memcpy(&f[nf], q + k, 4);
                nf++;
            }
        } else if (field == 2 && wt == 0) {
            if (!pb_get_varint(&p, end, &v)) break;
            acc = (int)v;
        } else if (!pb_skip(&p, end, wt)) break;
    }
    (void)acc;
    if (s->record_id == 0) {
        if (nf < 1) return;
        float lux = f[0];
        int32_t val = (int32_t)(lux * 1000.0f);
        if (val < 0) val = 0;
        if (val > s->max_val) val = s->max_val;
        *(int32_t *)(rec + 0) = val;
        *(uint32_t *)(rec + 4) = 650000;
    } else {
        int i;
        if (nf < 3) return;
        for (i = 0; i < 3; i++) {
            float x = f[i];
            int32_t val = (int32_t)(x * s->scale);
            if (val > s->max_val) val = s->max_val;
            if (val < -s->max_val) val = -s->max_val;
            *(int32_t *)(rec + 4 * i) = val;
        }
    }
    *(uint32_t *)(rec + 0x14) = 0;
    write_record(s->record_id, rec);
}

static void process_body(uint64_t uid_low, uint64_t uid_high, uint32_t msg_id, const uint8_t *data, uint32_t len) {
    int i;
    if (msg_id == 1025 || msg_id == 1022 || msg_id == 769) {
        if (msg_id != 1022) {
            for (i = 0; i < N_SENSORS; i++) {
                if (g_sensors[i].found && g_sensors[i].uid_low == uid_low && g_sensors[i].uid_high == uid_high) {
                    handle_measurement(&g_sensors[i], data, len);
                    return;
                }
            }
        }
        return;
    }
    if (g_resp_count < 64) {
        SSC_RESP *r = &g_resp_q[g_resp_count++];
        r->uid_low = uid_low; r->uid_high = uid_high; r->msg_id = msg_id;
        r->len = (len > sizeof(r->data)) ? (uint32_t)sizeof(r->data) : len;
        memcpy(r->data, data, r->len);
    }
}

static void handle_indication(const uint8_t *qmi, uint32_t qmi_len) {
    const uint8_t *val; uint16_t vlen;
    if (!qmi_find_tlv(qmi, qmi_len, 2, &val, &vlen) || vlen < 2) { log_kv("ind_notlv", qmi_len); return; }
    {
        uint32_t pb_len = (uint32_t)(val[0] | (val[1] << 8));
        const uint8_t *p = val + 2, *end = val + vlen;
        uint64_t uid_low = 0, uid_high = 0;
        if (pb_len > vlen - 2) pb_len = vlen - 2;
        end = p + pb_len;
        while (p < end) {
            uint64_t key;
            if (!pb_get_varint(&p, end, &key)) break;
            uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
            if (field == 1 && wt == 2) {
                uint64_t l; if (!pb_get_varint(&p, end, &l) || p + l > end) break;
                parse_uid(p, p + l, &uid_low, &uid_high); p += l;
            } else if (field == 2 && wt == 2) {
                uint64_t l; const uint8_t *bp, *bend;
                uint32_t bmsg = 0; const uint8_t *bdata = 0; uint32_t blen = 0;
                if (!pb_get_varint(&p, end, &l) || p + l > end) break;
                bp = p; bend = p + l; p += l;
                while (bp < bend) {
                    uint64_t k2; if (!pb_get_varint(&bp, bend, &k2)) break;
                    uint32_t f2 = (uint32_t)(k2 >> 3), w2 = (uint32_t)(k2 & 7);
                    if (f2 == 1 && w2 == 5) { if (bp + 4 > bend) break; memcpy(&bmsg, bp, 4); bp += 4; }
                    else if (f2 == 3 && w2 == 2) {
                        uint64_t l2; if (!pb_get_varint(&bp, bend, &l2) || bp + l2 > bend) break;
                        bdata = bp; blen = (uint32_t)l2; bp += l2;
                    } else if (!pb_skip(&bp, bend, w2)) break;
                }
                process_body(uid_low, uid_high, bmsg, bdata, blen);
            } else if (!pb_skip(&p, end, wt)) break;
        }
    }
}

static int qmi_send_wait(uint16_t msg_id, const uint8_t *tlvs, uint16_t tlvlen, uint8_t *resp, uint32_t resp_cap, uint32_t *resp_len, uint32_t timeout_ms) {
    uint8_t qmi[2048];
    uint16_t txn = ++g_txn;
    ULONGLONG deadline;
    if (7 + tlvlen > sizeof(qmi)) return -1;
    qmi[0] = 0;
    qmi[1] = (uint8_t)(txn & 0xff); qmi[2] = (uint8_t)(txn >> 8);
    qmi[3] = (uint8_t)(msg_id & 0xff); qmi[4] = (uint8_t)(msg_id >> 8);
    qmi[5] = (uint8_t)(tlvlen & 0xff); qmi[6] = (uint8_t)(tlvlen >> 8);
    memcpy(qmi + 7, tlvs, tlvlen);
    if (!qrtr_send(g_ssc_node, g_ssc_port, QRTR_TYPE_DATA, qmi, 7 + tlvlen)) return -2;
    deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        uint8_t pkt[8192];
        int n;
        QRTR_HDR h; const uint8_t *pl; uint32_t plen;
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) return -3;
        n = qrtr_recv(pkt, sizeof(pkt), (uint32_t)(deadline - now));
        if (n <= 0) continue;
        if (!qrtr_parse(pkt, (uint32_t)n, &h, &pl, &plen)) continue;
        if (h.type == QRTR_TYPE_DATA && h.dst_port == g_local_port && plen >= 7) {
            uint8_t qtype = pl[0];
            uint16_t qtxn = (uint16_t)(pl[1] | (pl[2] << 8));
            uint16_t qmsg = (uint16_t)(pl[3] | (pl[4] << 8));
            uint16_t qlen = (uint16_t)(pl[5] | (pl[6] << 8));
            if (7 + qlen > plen) continue;
            if (qtype == 2 && qtxn == txn && qmsg == msg_id) {
                if (resp && resp_cap >= 7 + qlen) memcpy(resp, pl, 7 + qlen);
                if (resp_len) *resp_len = 7 + qlen;
                return 0;
            }
            if (qtype == 4) handle_indication(pl, 7 + qlen);
        }
    }
}

static int wait_ssc_response(uint64_t uid_low, uint64_t uid_high, uint32_t msg_id, uint8_t *out, uint32_t cap, uint32_t *out_len, uint32_t timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        int i;
        for (i = 0; i < g_resp_count; i++) {
            if (g_resp_q[i].uid_low == uid_low && g_resp_q[i].uid_high == uid_high && g_resp_q[i].msg_id == msg_id) {
                uint32_t l = g_resp_q[i].len;
                if (l > cap) l = cap;
                memcpy(out, g_resp_q[i].data, l);
                if (out_len) *out_len = l;
                for (; i + 1 < g_resp_count; i++) g_resp_q[i] = g_resp_q[i + 1];
                g_resp_count--;
                return 0;
            }
        }
        {
            uint8_t pkt[8192]; int n; QRTR_HDR h; const uint8_t *pl; uint32_t plen;
            ULONGLONG now = GetTickCount64();
            if (now >= deadline) return -1;
            n = qrtr_recv(pkt, sizeof(pkt), (uint32_t)(deadline - now));
            if (n <= 0) continue;
            if (!qrtr_parse(pkt, (uint32_t)n, &h, &pl, &plen)) continue;
            if (h.type == QRTR_TYPE_DATA && h.dst_port == g_local_port && plen >= 7) {
                uint8_t qtype = pl[0];
                uint16_t qlen = (uint16_t)(pl[5] | (pl[6] << 8));
                if (7 + qlen > plen) continue;
                if (qtype == 4) handle_indication(pl, 7 + qlen);
            }
        }
    }
}

static int ssc_request(uint64_t uid_low, uint64_t uid_high, uint32_t msg_id, const uint8_t *pb, uint32_t pb_len) {
    uint8_t req[1200], tlvs[1300], resp[256];
    uint32_t req_len = build_client_request(req, sizeof(req), uid_low, uid_high, msg_id, pb, pb_len);
    uint32_t tlv_len = 0, rlen = 0;
    const uint8_t *val; uint16_t vlen;
    if (!req_len) return -1;
    tlvs[tlv_len++] = 0x10; tlvs[tlv_len++] = 1; tlvs[tlv_len++] = 0; tlvs[tlv_len++] = 1; /* report type LARGE */
    tlvs[tlv_len++] = 0x01;
    tlvs[tlv_len++] = (uint8_t)((2 + req_len) & 0xff);
    tlvs[tlv_len++] = (uint8_t)((2 + req_len) >> 8);
    tlvs[tlv_len++] = (uint8_t)(req_len & 0xff);
    tlvs[tlv_len++] = (uint8_t)(req_len >> 8);
    memcpy(tlvs + tlv_len, req, req_len); tlv_len += req_len;
    if (qmi_send_wait(0x20, tlvs, (uint16_t)tlv_len, resp, sizeof(resp), &rlen, 3000) != 0) return -2;
    if (!qmi_find_tlv(resp, rlen, 2, &val, &vlen) || vlen < 2) return -3;
    if ((uint16_t)(val[0] | (val[1] << 8)) != 0) return -4;
    return 0;
}

static int ssc_discover(const char *data_type, uint64_t *low, uint64_t *high) {
    uint8_t req[256], resp[1024];
    uint32_t rlen = 0;
    uint32_t req_len = build_suid_request(req, sizeof(req), data_type, 0, 1);
    if (!req_len) return -1;
    if (ssc_request(SUID_LOW, SUID_HIGH, MSG_REQ_SUID, req, req_len) != 0) return -2;
    if (wait_ssc_response(SUID_LOW, SUID_HIGH, MSG_RSP_SUID, resp, sizeof(resp), &rlen, 3000) != 0) return -3;
    {
        const uint8_t *p = resp, *end = resp + rlen;
        char dtype[64]; int have_dtype = 0, n_uid = 0;
        uint64_t first_low = 0, first_high = 0;
        while (p < end) {
            uint64_t key;
            if (!pb_get_varint(&p, end, &key)) break;
            uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
            if (field == 1 && wt == 2) {
                uint64_t l; if (!pb_get_varint(&p, end, &l) || p + l > end) break;
                if (l >= sizeof(dtype)) l = sizeof(dtype) - 1;
                memcpy(dtype, p, l); dtype[l] = 0; have_dtype = 1; p += l;
            } else if (field == 2 && wt == 2) {
                uint64_t l; if (!pb_get_varint(&p, end, &l) || p + l > end) break;
                if (n_uid == 0) parse_uid(p, p + l, &first_low, &first_high);
                n_uid++; p += l;
            } else if (!pb_skip(&p, end, wt)) break;
        }
        if (have_dtype && strcmp(dtype, data_type) != 0) return -4;
        if (n_uid == 0) return -5;
        *low = first_low; *high = first_high;
        return 0;
    }
}

typedef struct {
    char name[64], vendor[64];
    int available, has_available;
    float sample_rate;
    int stream_type, has_stream;
    float mount[9]; int n_mount;
} SENSOR_ATTR;

static void collect_attrval(const uint8_t *p, const uint8_t *end, SENSOR_ATTR *a, char *strbuf, uint32_t strcap) {
    while (p < end) {
        uint64_t key, v;
        if (!pb_get_varint(&p, end, &key)) break;
        uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
        if (field == 1 && wt == 2) {
            uint64_t l; if (!pb_get_varint(&p, end, &l) || p + l > end) break;
            collect_attrval(p, p + l, a, strbuf, strcap); p += l;
        } else if (field == 2 && wt == 2) {
            uint64_t l; if (!pb_get_varint(&p, end, &l) || p + l > end) break;
            if (strbuf && strcap) {
                if (l >= strcap) l = strcap - 1;
                memcpy(strbuf, p, l); strbuf[l] = 0;
            }
            p += l;
        } else if (field == 3 && wt == 5) {
            if (p + 4 > end) break;
            if (a->sample_rate == 0.0f) memcpy(&a->sample_rate, p, 4);
            p += 4;
        } else if (field == 4 && wt == 1) {
            if (p + 8 > end) break;
            memcpy(&v, p, 8); a->stream_type = (int)v; a->has_stream = 1; p += 8;
        } else if (field == 5 && wt == 0) {
            if (!pb_get_varint(&p, end, &v)) break;
            a->available = (int)v; a->has_available = 1;
        } else if (!pb_skip(&p, end, wt)) break;
    }
}

static void collect_mount(const uint8_t *p, const uint8_t *end, SENSOR_ATTR *a) {
    while (p < end) {
        uint64_t key;
        if (!pb_get_varint(&p, end, &key)) break;
        uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
        if (field == 1 && wt == 2) {
            uint64_t l; if (!pb_get_varint(&p, end, &l) || p + l > end) break;
            collect_mount(p, p + l, a); p += l;
        } else if (field == 3 && wt == 5) {
            if (p + 4 > end) break;
            if (a->n_mount < 9) memcpy(&a->mount[a->n_mount++], p, 4);
            p += 4;
        } else if (!pb_skip(&p, end, wt)) break;
    }
}

static int ssc_get_attrs(uint64_t uid_low, uint64_t uid_high, SENSOR_ATTR *a) {
    uint8_t req[16], resp[2048];
    uint32_t rlen = 0;
    uint32_t req_len = build_attr_request(req, sizeof(req));
    memset(a, 0, sizeof(*a));
    if (!req_len) return -1;
    if (ssc_request(uid_low, uid_high, MSG_REQ_ATTR, req, req_len) != 0) return -2;
    if (wait_ssc_response(uid_low, uid_high, MSG_RSP_ATTR, resp, sizeof(resp), &rlen, 3000) != 0) return -3;
    {
        const uint8_t *p = resp, *end = resp + rlen;
        while (p < end) {
            uint64_t key;
            if (!pb_get_varint(&p, end, &key)) break;
            uint32_t field = (uint32_t)(key >> 3), wt = (uint32_t)(key & 7);
            if (field == 1 && wt == 2) {
                uint64_t l; const uint8_t *ap, *aend; int id = -1;
                if (!pb_get_varint(&p, end, &l) || p + l > end) break;
                ap = p; aend = p + l; p += l;
                while (ap < aend) {
                    uint64_t k2; if (!pb_get_varint(&ap, aend, &k2)) break;
                    uint32_t f2 = (uint32_t)(k2 >> 3), w2 = (uint32_t)(k2 & 7);
                    if (f2 == 1 && w2 == 0) { uint64_t v; if (!pb_get_varint(&ap, aend, &v)) break; id = (int)v; }
                    else if (f2 == 2 && w2 == 2) {
                        uint64_t l2; if (!pb_get_varint(&ap, aend, &l2) || ap + l2 > aend) break;
                        if (id == 0) collect_attrval(ap, ap + l2, a, a->name, sizeof(a->name));
                        else if (id == 1) collect_attrval(ap, ap + l2, a, a->vendor, sizeof(a->vendor));
                        else if (id == 3 || id == 6 || id == 16) collect_attrval(ap, ap + l2, a, 0, 0);
                        else if (id == 20) collect_mount(ap, ap + l2, a);
                        ap += l2;
                    } else if (!pb_skip(&ap, aend, w2)) break;
                }
            } else if (!pb_skip(&p, end, wt)) break;
        }
    }
    return 0;
}

static int ssc_enable(SENSOR *s) {
    uint8_t req[32];
    uint32_t req_len = 0, rlen = 0;
    uint8_t resp[256];
    uint32_t msg_id;
    if (s->stream_type == 0) {
        float rate = s->sample_rate > 0.0f ? s->sample_rate : 5.0f;
        if (rate > 50.0f) rate = 50.0f;
        req_len = build_enable_request(req, sizeof(req), rate);
        msg_id = MSG_REQ_ENABLE_CONT;
    } else {
        msg_id = MSG_REQ_ENABLE_ONCHANGE;
    }
    if (ssc_request(s->uid_low, s->uid_high, msg_id, req_len ? req : 0, req_len) != 0) return -1;
    if (wait_ssc_response(s->uid_low, s->uid_high, MSG_RSP_ENABLE, resp, sizeof(resp), &rlen, 2000) != 0) {
        /* some sensors do not emit a config response; measurements will confirm */
        return 0;
    }
    return 0;
}

static int wait_for_ssc_service(void) {
    uint8_t hello[20];
    int tries;
    memset(hello, 0, sizeof(hello));
    *(uint32_t *)hello = QRTR_TYPE_HELLO;
    for (tries = 0; tries < 60; tries++) {
        int n;
        ULONGLONG deadline;
        if (!qrtr_send(QRTR_NODE_BCAST, QRTR_PORT_CTRL, QRTR_TYPE_HELLO, hello, sizeof(hello))) {
            Sleep(200); continue;
        }
        deadline = GetTickCount64() + 1000;
        while (GetTickCount64() < deadline) {
            uint8_t pkt[8192]; QRTR_HDR h; const uint8_t *pl; uint32_t plen;
            n = qrtr_recv(pkt, sizeof(pkt), 200);
            if (n <= 0) continue;
            if (!qrtr_parse(pkt, (uint32_t)n, &h, &pl, &plen)) continue;
            if (h.type == QRTR_TYPE_NEW_SERVER && plen >= 20) {
                uint32_t service = *(const uint32_t *)(pl + 4);
                uint32_t node = *(const uint32_t *)(pl + 12);
                uint32_t port = *(const uint32_t *)(pl + 16);
                if (service == 0x190) {
                    g_ssc_node = node; g_ssc_port = port;
                    log_kv("ssc_node", node); log_kv("ssc_port", port);
                    return 0;
                }
            }
        }
    }
    return -1;
}

static int run_sensors(void) {
    int i, tries;
    log_open();
    log_str("mojito_sensors start\n");
    for (tries = 0; tries < 100; tries++) {
        g_ssc = open_dev("\\\\.\\MojitoSsc");
        g_qsd = open_dev("\\\\.\\QcomSensorData");
        if (g_ssc != INVALID_HANDLE_VALUE && g_qsd != INVALID_HANDLE_VALUE) break;
        if (g_ssc != INVALID_HANDLE_VALUE) { CloseHandle(g_ssc); g_ssc = INVALID_HANDLE_VALUE; }
        if (g_qsd != INVALID_HANDLE_VALUE) { CloseHandle(g_qsd); g_qsd = INVALID_HANDLE_VALUE; }
        Sleep(200);
    }
    if (g_ssc == INVALID_HANDLE_VALUE || g_qsd == INVALID_HANDLE_VALUE) {
        log_str("device open failed\n");
        return -1;
    }
    log_str("devices open\n");
    if (wait_for_ssc_service() != 0) {
        log_str("ssc service not found\n");
        return -2;
    }
    log_str("ssc service found\n");
    log_kv("local_port", g_local_port);
    for (i = 0; i < N_SENSORS; i++) {
        SENSOR *s = &g_sensors[i];
        SENSOR_ATTR a;
        int dret = -1, dtries;
        g_local_port = g_port_base + (uint32_t)i;
        for (dtries = 0; dtries < 30 && dret != 0; dtries++) {
            dret = ssc_discover(s->data_type, &s->uid_low, &s->uid_high);
            if (dret != 0) Sleep(1000);
        }
        if (dret != 0) { log_str("discover failed: "); log_str(s->data_type); log_kv(" ret", dret); continue; }
        s->found = 1;
        log_str("found "); log_str(s->data_type); log_kv(" uid_low", (long long)s->uid_low); log_kv(" uid_high", (long long)s->uid_high);
        if (ssc_get_attrs(s->uid_low, s->uid_high, &a) == 0) {
            s->available = a.has_available ? a.available : 1;
            s->stream_type = a.has_stream ? a.stream_type : 0;
            s->sample_rate = a.sample_rate;
            log_kv(" available", s->available);
            log_kv(" stream_type", s->stream_type);
            log_kv(" sample_rate_x1000", (long long)(a.sample_rate * 1000.0f));
        } else {
            s->available = 1; s->stream_type = 0; s->sample_rate = 5.0f;
            log_str(" attrs failed, using defaults\n");
        }
    }
    for (i = 0; i < N_SENSORS; i++) {
        SENSOR *s = &g_sensors[i];
        if (!s->found || !s->available) continue;
        g_local_port = g_port_base + (uint32_t)i;
        if (ssc_enable(s) == 0) { s->enabled = 1; log_str("enabled "); log_str(s->data_type); log_str("\n"); }
        else { log_str("enable failed: "); log_str(s->data_type); log_str("\n"); }
    }
    log_str("running\n");
    for (;;) {
        uint8_t pkt[8192]; int n;
        QRTR_HDR h; const uint8_t *pl; uint32_t plen;
        n = qrtr_recv(pkt, sizeof(pkt), 500);
        if (n <= 0) continue;
        if (!qrtr_parse(pkt, (uint32_t)n, &h, &pl, &plen)) continue;
        if (h.type == QRTR_TYPE_DATA && h.dst_port >= g_port_base && h.dst_port < g_port_base + (uint32_t)N_SENSORS && plen >= 7) {
            uint8_t qtype = pl[0];
            uint16_t qlen = (uint16_t)(pl[5] | (pl[6] << 8));
            if (7 + qlen <= plen && qtype == 4) handle_indication(pl, 7 + qlen);
        }
    }
    return 0;
}

void mainCRTStartup(void) {
    g_port_base = 0x4800u + ((GetCurrentProcessId() * 4u) & 0x7f0u);
    g_local_port = g_port_base;
    (void)run_sensors();
    Sleep(500);
    ExitProcess(0);
}
