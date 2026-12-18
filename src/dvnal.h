// Small HEVC bitstream helpers shared by the VLC 3 and VLC 4 modules. No VLC dependency.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dvnal {

inline bool StartsWithStartCode(const uint8_t *p, size_t n)
{
    return (n >= 3 && p[0] == 0 && p[1] == 0 && p[2] == 1) || (n >= 4 && p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 1);
}

inline void AppendNal(std::vector<uint8_t> &out, const uint8_t *p, size_t n)
{
    static const uint8_t sc[4] = {0, 0, 0, 1};
    out.insert(out.end(), sc, sc + 4); out.insert(out.end(), p, p + n);
}

// Reads the container's codec configuration. For hvcC it returns the parameter sets as Annex B and the
// size of the NAL length prefix; Annex B extradata is passed through and nalLen stays 0.
inline void ParseHvcC(const uint8_t *p, size_t n, std::vector<uint8_t> &xps, unsigned &nalLen)
{
    if (!p || n < 4) return;
    if (StartsWithStartCode(p, n)) { xps.assign(p, p + n); return; }
    if (n < 23 || p[0] != 1) return;                      // not hvcC
    nalLen = (p[21] & 3) + 1;
    unsigned arrays = p[22]; size_t pos = 23;
    for (unsigned a = 0; a < arrays && pos + 3 <= n; a++) {
        pos++;                                             // array_completeness + NAL type
        unsigned count = (p[pos] << 8) | p[pos + 1]; pos += 2;
        for (unsigned k = 0; k < count && pos + 2 <= n; k++) {
            unsigned len = (p[pos] << 8) | p[pos + 1]; pos += 2;
            if (pos + len > n) return;
            AppendNal(xps, p + pos, len); pos += len;
        }
    }
}

// True when the buffer is a clean sequence of length-prefixed NAL units.
inline bool IsLengthPrefixed(const uint8_t *p, size_t n, unsigned nalLen)
{
    if (!nalLen) return false;
    size_t pos = 0;
    while (pos + nalLen <= n) {
        size_t len = 0; for (unsigned i = 0; i < nalLen; i++) len = (len << 8) | p[pos + i];
        pos += nalLen; if (len == 0 || pos + len > n) return false;
        pos += len;
    }
    return pos == n;
}

// Appends one access unit to out as Annex B, converting from length-prefixed form when needed.
inline void AppendAnnexB(std::vector<uint8_t> &out, const uint8_t *p, size_t n, unsigned nalLen)
{
    if (IsLengthPrefixed(p, n, nalLen)) {
        size_t pos = 0;
        while (pos + nalLen <= n) {
            size_t len = 0; for (unsigned i = 0; i < nalLen; i++) len = (len << 8) | p[pos + i];
            pos += nalLen; AppendNal(out, p + pos, len); pos += len;
        }
    } else out.insert(out.end(), p, p + n);
}

} // namespace dvnal
