// SPDX-License-Identifier: GPL-3.0-or-later
//
// Profile 7 -> 8.1 on the feed path, following PlxNative's packet_to_annexb (Copyright the PlxNative
// authors, GPL-3.0-or-later). The RPU rewrite is libdovi's (quietvoid, MIT): parse_unspec62_nalu,
// convert_rpu_with_mode(2) and write_unspec62_nalu, as `dovi_tool -m 2`.
#include "wnk/media/dovi.hpp"

#if WNK_HAVE_DOVI
#include "wnk_dovi.h"
#endif

namespace wnk::media {
namespace {

constexpr int kHevcUnspec62 = 62;  // Dolby Vision RPU
constexpr int kHevcUnspec63 = 63;  // Dolby Vision enhancement layer (single-track dual layer)

// Start of the next Annex-B start code (00 00 01) at or after `from`, or `size`.
size_t next_start_code(const uint8_t *d, size_t size, size_t from) {
    for (size_t i = from; i + 3 <= size; ++i) {
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) return i;
    }
    return size;
}

void append_nal(std::vector<uint8_t> *out, const uint8_t *nal, size_t size) {
    static constexpr uint8_t kStart[4] = {0, 0, 0, 1};
    out->insert(out->end(), kStart, kStart + 4);
    out->insert(out->end(), nal, nal + size);
}

// Reads the RPU data header (ETSI TS 103 572) as far as the profile: 5 and 8 are told apart by
// vdr_rpu_profile (0 and 1), as libdovi's get_dovi_profile does.
int rpu_profile(const uint8_t *nal, size_t size) {
    // 2 bytes of NAL header, rpu_nal_prefix 0x19, then rpu_type (6 bits), rpu_format (11), vdr_rpu_profile (4).
    if (size < 6 || nal[2] != 0x19) return 0;
    const uint32_t bits = static_cast<uint32_t>(nal[3]) << 16 | static_cast<uint32_t>(nal[4]) << 8 | nal[5];
    if (bits >> 18 != 2) return 0;
    const uint32_t profile = (bits >> 3) & 15;
    return profile == 0 ? 5 : profile == 1 ? 8 : 0;
}

}  // namespace

int hevc_dovi_profile(const uint8_t *data, size_t size, int length_size) {
    auto is_rpu = [](const uint8_t *nal, size_t n) { return n > 2 && ((nal[0] >> 1) & 0x3F) == kHevcUnspec62; };
    if (length_size > 0) {
        const size_t head = static_cast<size_t>(length_size);
        for (size_t at = 0; size - at > head;) {
            size_t n = 0;
            for (size_t i = 0; i < head; ++i) n = n << 8 | data[at + i];
            at += head;
            if (n > size - at) break;
            if (is_rpu(data + at, n)) return rpu_profile(data + at, n);
            at += n;
        }
        return -1;
    }
    for (size_t sc = next_start_code(data, size, 0); sc < size;) {
        const size_t nal = sc + 3;
        sc = next_start_code(data, size, nal);
        if (is_rpu(data + nal, sc - nal)) return rpu_profile(data + nal, sc - nal);
    }
    return -1;
}

bool dovi_converts_to_p81(int profile, bool el_present, int bl_compatibility_id) {
    return profile == 7 && el_present && bl_compatibility_id == 6;
}

bool dovi_available() { return WNK_HAVE_DOVI != 0; }

bool dovi_rpu_to_p81(const uint8_t *nal, size_t size, std::vector<uint8_t> *out, std::string *error) {
#if WNK_HAVE_DOVI
    DoviRpuOpaque *rpu = dovi_parse_unspec62_nalu(nal, size);
    if (rpu == nullptr) {
        *error = "dovi_parse_unspec62_nalu returned nothing";
        return false;
    }
    bool ok = false;
    if (const char *e = dovi_rpu_get_error(rpu)) {
        *error = std::string("parse: ") + e;
    } else if (dovi_convert_rpu_with_mode(rpu, 2) != 0) {
        const char *e2 = dovi_rpu_get_error(rpu);
        *error = std::string("convert: ") + (e2 != nullptr ? e2 : "failed");
    } else if (const DoviData *data = dovi_write_unspec62_nalu(rpu)) {
        if (const char *e3 = dovi_rpu_get_error(rpu)) {
            *error = std::string("write: ") + e3;
        } else {
            out->assign(data->data, data->data + data->len);
            ok = true;
        }
        dovi_data_free(data);
    } else {
        *error = "dovi_write_unspec62_nalu returned nothing";
    }
    dovi_rpu_free(rpu);
    return ok;
#else
    (void)nal;
    (void)size;
    (void)out;
    *error = "built without libdovi";
    return false;
#endif
}

bool hevc_dovi_p7_to_p81(std::vector<uint8_t> *au, const RpuRewrite &rewrite, DoviStats *stats) {
    const uint8_t *d = au->data();
    const size_t size = au->size();
    std::vector<uint8_t> out;
    out.reserve(size);
    bool changed = false;
    size_t sc = next_start_code(d, size, 0);
    while (sc < size) {
        const size_t nal = sc + 3;
        const size_t next = next_start_code(d, size, nal);
        size_t nal_end = next;
        // A four-byte start code's leading zero belongs to the next NAL unit's start code.
        while (nal_end > nal && d[nal_end - 1] == 0 && next < size) --nal_end;
        if (nal + 2 > nal_end) {
            sc = next;
            continue;
        }
        const int type = (d[nal] >> 1) & 0x3F;
        const int layer = ((d[nal] & 1) << 5) | (d[nal + 1] >> 3);
        if (type == kHevcUnspec63 || layer > 0) {
            ++stats->el_dropped;
            changed = true;
        } else if (type == kHevcUnspec62) {
            std::vector<uint8_t> rpu;
            std::string err;
            if (rewrite && rewrite(d + nal, nal_end - nal, &rpu, &err)) {
                append_nal(&out, rpu.data(), rpu.size());
                ++stats->rpu_converted;
            } else {
                ++stats->rpu_dropped;
                stats->last_error = rewrite ? err : "no rewrite";
            }
            changed = true;
        } else {
            append_nal(&out, d + nal, nal_end - nal);
        }
        sc = next;
    }
    if (!changed) return false;
    *au = std::move(out);
    return true;
}

}  // namespace wnk::media
