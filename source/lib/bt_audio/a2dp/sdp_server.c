/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "sdp_server.h"

#include <string.h>

#include "hfp.h"

#define SDP_ERROR_RSP    0x01
#define SDP_SS_REQ       0x02
#define SDP_SS_RSP       0x03
#define SDP_SA_REQ       0x04
#define SDP_SA_RSP       0x05
#define SDP_SSA_REQ      0x06
#define SDP_SSA_RSP      0x07

#define SDP_ERR_INVALID_HANDLE 0x0002
#define SDP_ERR_SYNTAX         0x0003
#define SDP_ERR_PDU_SIZE       0x0004
#define SDP_ERR_CONTINUATION   0x0005
#define SDP_ERR_RESOURCES      0x0006

#define U16(x)  0x09, (unsigned char)((x) >> 8), (unsigned char)(x)
#define UUID16(x) 0x19, (unsigned char)((x) >> 8), (unsigned char)(x)
#define U32(x)  0x0A, (unsigned char)((x) >> 24), (unsigned char)((x) >> 16), \
                (unsigned char)((x) >> 8), (unsigned char)(x)

typedef struct {
    unsigned id;
    const unsigned char *value;
    int len;
} sdp_attr;

typedef struct {
    unsigned handle;
    const sdp_attr *attrs;
    int nattrs;
    const unsigned *uuids;
    int nuuids;
} sdp_record;

typedef struct {
    unsigned lo;
    unsigned hi;
} range;

static const unsigned char browse_group[] = { 0x35, 3, UUID16(0x1002) };

static const unsigned char src_handle[] = { U32(0x00010001) };
static const unsigned char src_class_list[] = { 0x35, 3, UUID16(0x110A) };
static const unsigned char src_proto_desc[] = {
    0x35, 16, 0x35, 6, UUID16(0x0100), U16(0x0019),
    0x35, 6, UUID16(0x0019), U16(0x0103)
};
static const unsigned char src_profile[] = {
    0x35, 8, 0x35, 6, UUID16(0x110D), U16(0x0103)
};
static const unsigned char src_features[] = { U16(0x0001) };
static const unsigned char src_name[] = {
    0x25, 10, 'H', 'e', 'a', 'r', 'B', 'r', 'i', 'd', 'g', 'e'
};
static const sdp_attr src_attrs[] = {
    { 0x0000, src_handle, sizeof src_handle },
    { 0x0001, src_class_list, sizeof src_class_list },
    { 0x0004, src_proto_desc, sizeof src_proto_desc },
    { 0x0005, browse_group, sizeof browse_group },
    { 0x0009, src_profile, sizeof src_profile },
    { 0x0100, src_name, sizeof src_name },
    { 0x0311, src_features, sizeof src_features },
};
static const unsigned src_uuids[] = { 0x110A, 0x0100, 0x0019, 0x110D, 0x1002 };

static const unsigned char tg_handle[] = { U32(0x00010002) };
static const unsigned char tg_class_list[] = { 0x35, 3, UUID16(0x110C) };
static const unsigned char av_proto_desc[] = {
    0x35, 16, 0x35, 6, UUID16(0x0100), U16(0x0017),
    0x35, 6, UUID16(0x0017), U16(0x0104)
};
static const unsigned char av_profile[] = {
    0x35, 8, 0x35, 6, UUID16(0x110E), U16(0x0105)
};
static const unsigned char tg_features[] = { U16(0x0001) };
static const sdp_attr tg_attrs[] = {
    { 0x0000, tg_handle, sizeof tg_handle },
    { 0x0001, tg_class_list, sizeof tg_class_list },
    { 0x0004, av_proto_desc, sizeof av_proto_desc },
    { 0x0005, browse_group, sizeof browse_group },
    { 0x0009, av_profile, sizeof av_profile },
    { 0x0311, tg_features, sizeof tg_features },
};
static const unsigned tg_uuids[] = { 0x110C, 0x0100, 0x0017, 0x110E, 0x1002 };

static const unsigned char ct_handle[] = { U32(0x00010003) };
static const unsigned char ct_class_list[] = {
    0x35, 6, UUID16(0x110E), UUID16(0x110F)
};
static const unsigned char ct_features[] = { U16(0x0002) };
static const sdp_attr ct_attrs[] = {
    { 0x0000, ct_handle, sizeof ct_handle },
    { 0x0001, ct_class_list, sizeof ct_class_list },
    { 0x0004, av_proto_desc, sizeof av_proto_desc },
    { 0x0005, browse_group, sizeof browse_group },
    { 0x0009, av_profile, sizeof av_profile },
    { 0x0311, ct_features, sizeof ct_features },
};
static const unsigned ct_uuids[] = { 0x110E, 0x110F, 0x0100, 0x0017, 0x1002 };

static const unsigned char di_handle[] = { U32(0x00010004) };
static const unsigned char di_class_list[] = { 0x35, 3, UUID16(0x1200) };
static const unsigned char di_profile[] = {
    0x35, 8, 0x35, 6, UUID16(0x1200), U16(0x0103)
};
static const unsigned char di_spec[] = { U16(0x0103) };
static const unsigned char di_vid[] = { U16(0x1D6B) };
static const unsigned char di_pid[] = { U16(0x0001) };
static const unsigned char di_ver[] = { U16(0x0100) };
static const unsigned char di_primary[] = { 0x28, 0x01 };
static const unsigned char di_source[] = { U16(0x0002) };
static const sdp_attr di_attrs[] = {
    { 0x0000, di_handle, sizeof di_handle },
    { 0x0001, di_class_list, sizeof di_class_list },
    { 0x0005, browse_group, sizeof browse_group },
    { 0x0009, di_profile, sizeof di_profile },
    { 0x0200, di_spec, sizeof di_spec },
    { 0x0201, di_vid, sizeof di_vid },
    { 0x0202, di_pid, sizeof di_pid },
    { 0x0203, di_ver, sizeof di_ver },
    { 0x0204, di_primary, sizeof di_primary },
    { 0x0205, di_source, sizeof di_source },
};
static const unsigned di_uuids[] = { 0x1200, 0x1002 };

static const unsigned char ag_handle[] = { U32(0x00010005) };
static const unsigned char ag_class_list[] = {
    0x35, 6, UUID16(0x111F), UUID16(0x1203)
};
static const unsigned char ag_proto_desc[] = {
    0x35, 12, 0x35, 3, UUID16(0x0100),
    0x35, 5, UUID16(0x0003), 0x08, HFP_RFCOMM_CHANNEL
};
static const unsigned char ag_profile[] = {
    0x35, 8, 0x35, 6, UUID16(0x111E), U16(0x0108)
};
static const unsigned char ag_name[] = {
    0x25, 13, 'V', 'o', 'i', 'c', 'e', ' ', 'G', 'a', 't', 'e', 'w', 'a', 'y'
};
static const unsigned char ag_network[] = { 0x08, 0x00 };
static const unsigned char ag_features[] = { U16(0x0000) };
static const sdp_attr ag_attrs[] = {
    { 0x0000, ag_handle, sizeof ag_handle },
    { 0x0001, ag_class_list, sizeof ag_class_list },
    { 0x0004, ag_proto_desc, sizeof ag_proto_desc },
    { 0x0005, browse_group, sizeof browse_group },
    { 0x0009, ag_profile, sizeof ag_profile },
    { 0x0100, ag_name, sizeof ag_name },
    { 0x0301, ag_network, sizeof ag_network },
    { 0x0311, ag_features, sizeof ag_features },
};
static const unsigned ag_uuids[] = {
    0x111F, 0x1203, 0x0100, 0x0003, 0x111E, 0x1002
};

static const sdp_record records[] = {
    { 0x00010001, src_attrs, 7, src_uuids, 5 },
    { 0x00010002, tg_attrs, 6, tg_uuids, 5 },
    { 0x00010003, ct_attrs, 6, ct_uuids, 5 },
    { 0x00010004, di_attrs, 10, di_uuids, 2 },
    { 0x00010005, ag_attrs, 8, ag_uuids, 6 },
};
#define NREC ((int)(sizeof records / sizeof records[0]))

static const unsigned char base_uuid_tail[12] = {
    0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB
};

static unsigned be16(const unsigned char *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static unsigned be32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 |
           (unsigned)p[2] << 8 | p[3];
}

static int parse_de_header(const unsigned char *p, int avail, int *type, int *len)
{
    int size;
    int hdr_len;
    unsigned data_len;

    if (avail < 1) return -1;
    *type = p[0] >> 3;
    size = p[0] & 7;
    if (*type == 0) {
        *len = 0;
        return 1;
    }
    if (size <= 4) {
        static const int fixed[5] = { 1, 2, 4, 8, 16 };
        data_len = (unsigned)fixed[size];
        hdr_len = 1;
    } else if (size == 5) {
        if (avail < 2) return -1;
        data_len = p[1];
        hdr_len = 2;
    } else if (size == 6) {
        if (avail < 3) return -1;
        data_len = be16(p + 1);
        hdr_len = 3;
    } else {
        if (avail < 5) return -1;
        data_len = be32(p + 1);
        hdr_len = 5;
    }
    if (data_len > (unsigned)(avail - hdr_len)) return -1;
    *len = (int)data_len;
    return hdr_len;
}

static int parse_uuid_list(const unsigned char *p, int avail, unsigned *out,
                           int max, int *used)
{
    int type;
    int len;
    int hdr = parse_de_header(p, avail, &type, &len);
    int off;
    int n = 0;

    if (hdr < 0 || type != 6) return -1;
    *used = hdr + len;
    for (off = hdr; off < hdr + len;) {
        int elem_type;
        int elem_len;
        int elem_hdr = parse_de_header(p + off, hdr + len - off,
                                       &elem_type, &elem_len);
        if (elem_hdr < 0 || elem_type != 3) return -1;
        if (n >= max) return -1;
        {
            const unsigned char *u = p + off + elem_hdr;
            if (elem_len == 2) out[n++] = be16(u);
            else if (elem_len == 4) out[n++] = be32(u);
            else if (elem_len == 16) {
                out[n++] = memcmp(u + 4, base_uuid_tail, 12) ?
                           0xFFFFFFFFu : be32(u);
            } else return -1;
        }
        off += elem_hdr + elem_len;
    }
    return n > 0 ? n : -1;
}

static int parse_attr_list(const unsigned char *p, int avail, range *out,
                           int max, int *used)
{
    int type;
    int len;
    int hdr = parse_de_header(p, avail, &type, &len);
    int off;
    int n = 0;

    if (hdr < 0 || type != 6) return -1;
    *used = hdr + len;
    for (off = hdr; off < hdr + len;) {
        int elem_type;
        int elem_len;
        int elem_hdr = parse_de_header(p + off, hdr + len - off,
                                       &elem_type, &elem_len);
        if (elem_hdr < 0 || elem_type != 1) return -1;
        if (n >= max) return -2;
        {
            const unsigned char *v = p + off + elem_hdr;
            if (elem_len == 2) {
                out[n].lo = out[n].hi = be16(v);
                n++;
            } else if (elem_len == 4) {
                out[n].lo = be16(v);
                out[n].hi = be16(v + 2);
                n++;
            } else return -1;
        }
        off += elem_hdr + elem_len;
    }
    return n;
}

static int record_matches(const sdp_record *r, const unsigned *pat, int np)
{
    int i;
    int j;

    for (i = 0; i < np; i++) {
        int found = 0;
        for (j = 0; j < r->nuuids; j++) {
            if (r->uuids[j] == pat[i]) {
                found = 1;
                break;
            }
        }
        if (!found) return 0;
    }
    return np > 0;
}

static int encode_record_attrs(const sdp_record *r, const range *rg, int nr,
                               unsigned char *out, int max)
{
    int i;
    int n = 3;

    if (max < 3) return -1;
    for (i = 0; i < r->nattrs; i++) {
        int wanted = 0;
        int j;
        for (j = 0; j < nr; j++) {
            if (r->attrs[i].id >= rg[j].lo &&
                r->attrs[i].id <= rg[j].hi) {
                wanted = 1;
                break;
            }
        }
        if (!wanted) continue;
        if (n + 3 + r->attrs[i].len > max) return -1;
        out[n++] = 0x09;
        out[n++] = (unsigned char)(r->attrs[i].id >> 8);
        out[n++] = (unsigned char)r->attrs[i].id;
        memcpy(out + n, r->attrs[i].value, (size_t)r->attrs[i].len);
        n += r->attrs[i].len;
    }
    out[0] = 0x36;
    out[1] = (unsigned char)((n - 3) >> 8);
    out[2] = (unsigned char)(n - 3);
    return n;
}

static int build_error_rsp(unsigned tid, unsigned code, unsigned char *rsp)
{
    rsp[0] = SDP_ERROR_RSP;
    rsp[1] = (unsigned char)(tid >> 8);
    rsp[2] = (unsigned char)tid;
    rsp[3] = 0;
    rsp[4] = 2;
    rsp[5] = (unsigned char)(code >> 8);
    rsp[6] = (unsigned char)code;
    return 7;
}

static int build_attr_rsp(unsigned char pdu, unsigned tid,
                          const unsigned char *all, int total,
                          unsigned max_bytes, const unsigned char *cont,
                          int cont_len, unsigned char *rsp, int rsp_max)
{
    int offset = 0;
    int chunk;
    int n;

    if (cont_len == 2) {
        offset = (int)be16(cont);
        if (offset >= total) {
            return build_error_rsp(tid, SDP_ERR_CONTINUATION, rsp);
        }
    } else if (cont_len != 0) {
        return build_error_rsp(tid, SDP_ERR_CONTINUATION, rsp);
    }
    chunk = total - offset;
    if (chunk > (int)max_bytes) chunk = (int)max_bytes;
    if (chunk > rsp_max - 10) chunk = rsp_max - 10;
    rsp[0] = pdu;
    rsp[1] = (unsigned char)(tid >> 8);
    rsp[2] = (unsigned char)tid;
    rsp[5] = (unsigned char)(chunk >> 8);
    rsp[6] = (unsigned char)chunk;
    memcpy(rsp + 7, all + offset, (size_t)chunk);
    n = 7 + chunk;
    if (offset + chunk < total) {
        rsp[n++] = 2;
        rsp[n++] = (unsigned char)((offset + chunk) >> 8);
        rsp[n++] = (unsigned char)(offset + chunk);
    } else {
        rsp[n++] = 0;
    }
    rsp[3] = (unsigned char)((n - 5) >> 8);
    rsp[4] = (unsigned char)(n - 5);
    return n;
}

int sdp_server_handle(const unsigned char *req, int len,
                      unsigned char *rsp, int rsp_max)
{
    unsigned tid;
    unsigned plen;
    unsigned char pdu;
    const unsigned char *params;
    int avail;
    int used;
    int i;
    unsigned pat[12];
    range rg[16];
    unsigned char all[512];

    if (len < 5 || rsp_max < 48) return 0;
    pdu = req[0];
    tid = be16(req + 1);
    plen = be16(req + 3);
    params = req + 5;
    avail = len - 5;
    if ((int)plen != avail) return build_error_rsp(tid, SDP_ERR_PDU_SIZE, rsp);
    avail = (int)plen;

    switch (pdu) {
    case SDP_SS_REQ: {
        int np = parse_uuid_list(params, avail, pat, 12, &used);
        int count = 0;
        int max_records;
        if (np < 0 || used + 3 > avail) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        max_records = (int)be16(params + used);
        if (max_records < 1) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        if (params[used + 2] != 0) {
            return build_error_rsp(tid, SDP_ERR_CONTINUATION, rsp);
        }
        rsp[0] = SDP_SS_RSP;
        rsp[1] = (unsigned char)(tid >> 8);
        rsp[2] = (unsigned char)tid;
        for (i = 0; i < NREC && count < max_records; i++) {
            unsigned handle;
            if (!record_matches(&records[i], pat, np)) continue;
            handle = records[i].handle;
            rsp[9 + 4 * count] = (unsigned char)(handle >> 24);
            rsp[10 + 4 * count] = (unsigned char)(handle >> 16);
            rsp[11 + 4 * count] = (unsigned char)(handle >> 8);
            rsp[12 + 4 * count] = (unsigned char)handle;
            count++;
        }
        rsp[5] = 0;
        rsp[6] = (unsigned char)count;
        rsp[7] = 0;
        rsp[8] = (unsigned char)count;
        rsp[9 + 4 * count] = 0;
        rsp[3] = 0;
        rsp[4] = (unsigned char)(5 + 4 * count);
        return 10 + 4 * count;
    }
    case SDP_SA_REQ: {
        unsigned handle;
        unsigned max_bytes;
        int nr;
        int total;
        int cont_index;
        const sdp_record *record = NULL;
        if (avail < 7) return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        handle = be32(params);
        max_bytes = be16(params + 4);
        if (max_bytes < 7) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        nr = parse_attr_list(params + 6, avail - 6, rg, 16, &used);
        if (nr == -2) return build_error_rsp(tid, SDP_ERR_RESOURCES, rsp);
        if (nr < 0 || 6 + used + 1 > avail) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        for (i = 0; i < NREC; i++) {
            if (records[i].handle == handle) record = &records[i];
        }
        if (!record) {
            return build_error_rsp(tid, SDP_ERR_INVALID_HANDLE, rsp);
        }
        cont_index = 6 + used;
        if (params[cont_index] == 2 && cont_index + 3 > avail) {
            return build_error_rsp(tid, SDP_ERR_CONTINUATION, rsp);
        }
        total = encode_record_attrs(record, rg, nr, all, (int)sizeof all);
        if (total < 0) return build_error_rsp(tid, SDP_ERR_RESOURCES, rsp);
        return build_attr_rsp(SDP_SA_RSP, tid, all, total, max_bytes,
                              params + cont_index + 1, params[cont_index],
                              rsp, rsp_max);
    }
    case SDP_SSA_REQ: {
        int np = parse_uuid_list(params, avail, pat, 12, &used);
        int nr;
        int used2;
        int total = 3;
        int cont_index;
        unsigned max_bytes;
        if (np < 0 || used + 2 > avail) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        max_bytes = be16(params + used);
        if (max_bytes < 7) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        nr = parse_attr_list(params + used + 2, avail - used - 2,
                             rg, 16, &used2);
        if (nr == -2) return build_error_rsp(tid, SDP_ERR_RESOURCES, rsp);
        if (nr < 0 || used + 2 + used2 + 1 > avail) {
            return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
        }
        cont_index = used + 2 + used2;
        if (params[cont_index] == 2 && cont_index + 3 > avail) {
            return build_error_rsp(tid, SDP_ERR_CONTINUATION, rsp);
        }
        for (i = 0; i < NREC; i++) {
            int encoded;
            if (!record_matches(&records[i], pat, np)) continue;
            encoded = encode_record_attrs(&records[i], rg, nr, all + total,
                                          (int)sizeof all - total);
            if (encoded < 0) {
                return build_error_rsp(tid, SDP_ERR_RESOURCES, rsp);
            }
            total += encoded;
        }
        all[0] = 0x36;
        all[1] = (unsigned char)((total - 3) >> 8);
        all[2] = (unsigned char)(total - 3);
        return build_attr_rsp(SDP_SSA_RSP, tid, all, total, max_bytes,
                              params + cont_index + 1, params[cont_index],
                              rsp, rsp_max);
    }
    default:
        return build_error_rsp(tid, SDP_ERR_SYNTAX, rsp);
    }
}
