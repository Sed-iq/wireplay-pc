#include "core/scaler.h"

#include <algorithm>
#include <cstring>

namespace wp {

namespace {
// Interpolates two BGRX pixels, w = 0..256 (weight of b).
inline uint32_t lerpPixel(uint32_t a, uint32_t b, uint32_t w) {
  const uint32_t iw = 256 - w;
  const uint32_t rb =
      (((a & 0x00FF00FFu) * iw + (b & 0x00FF00FFu) * w + 0x00800080u) >> 8) & 0x00FF00FFu;
  const uint32_t g =
      (((a >> 8) & 0x00FF00FFu) * iw + ((b >> 8) & 0x00FF00FFu) * w + 0x00800080u) & 0xFF00FF00u;
  return rb | g;
}
}  // namespace

void fitInside(int srcW, int srcH, int maxW, int maxH, int& outW, int& outH) {
  if (srcW <= 0 || srcH <= 0) {
    outW = outH = 0;
    return;
  }
  if (maxW <= 0) maxW = srcW;
  if (maxH <= 0) maxH = srcH;
  if (srcW <= maxW && srcH <= maxH) {
    outW = srcW;
    outH = srcH;
    return;
  }
  // scale = min(maxW/srcW, maxH/srcH), computed in integers.
  int64_t w, h;
  if (static_cast<int64_t>(maxW) * srcH <= static_cast<int64_t>(maxH) * srcW) {
    w = maxW;
    h = (static_cast<int64_t>(srcH) * maxW + srcW / 2) / srcW;
  } else {
    h = maxH;
    w = (static_cast<int64_t>(srcW) * maxH + srcH / 2) / srcH;
  }
  w = std::max<int64_t>(1, std::min<int64_t>(w, maxW));
  h = std::max<int64_t>(1, std::min<int64_t>(h, maxH));
  if (w > 2 && (w & 1)) --w;
  if (h > 2 && (h & 1)) --h;
  outW = static_cast<int>(w);
  outH = static_cast<int>(h);
}

void boxDownscaleBGRX(const uint8_t* src, int srcW, int srcH, int srcStride, int k, uint8_t* dst,
                      int dstStride) {
  const int dw = srcW / k, dh = srcH / k;
  if (k == 2) {
    // Four pixels summed two channels at a time (10 bits per lane).
    for (int y = 0; y < dh; ++y) {
      const uint32_t* r0 = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(2 * y) * srcStride);
      const uint32_t* r1 = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(2 * y + 1) * srcStride);
      uint32_t* d = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * dstStride);
      for (int x = 0; x < dw; ++x) {
        const uint32_t a = r0[2 * x], b = r0[2 * x + 1], c = r1[2 * x], e = r1[2 * x + 1];
        const uint32_t rb = (((a & 0x00FF00FFu) + (b & 0x00FF00FFu) + (c & 0x00FF00FFu) +
                              (e & 0x00FF00FFu) + 0x00020002u) >> 2) & 0x00FF00FFu;
        const uint32_t g = ((((a >> 8) & 0xFFu) + ((b >> 8) & 0xFFu) + ((c >> 8) & 0xFFu) +
                             ((e >> 8) & 0xFFu) + 2u) >> 2) << 8;
        d[x] = rb | g | 0xFF000000u;
      }
    }
    return;
  }
  const uint32_t area = static_cast<uint32_t>(k * k);
  const uint32_t recip = (1u << 24) / area;  // fixed-point reciprocal
  std::vector<uint32_t> acc(static_cast<size_t>(dw) * 3);
  for (int y = 0; y < dh; ++y) {
    std::fill(acc.begin(), acc.end(), 0u);
    for (int yy = 0; yy < k; ++yy) {
      const uint8_t* r = src + static_cast<size_t>(y * k + yy) * srcStride;
      for (int x = 0; x < dw; ++x) {
        const uint8_t* p = r + static_cast<size_t>(x) * k * 4;
        uint32_t s0 = 0, s1 = 0, s2 = 0;
        for (int xx = 0; xx < k; ++xx, p += 4) {
          s0 += p[0];
          s1 += p[1];
          s2 += p[2];
        }
        acc[3 * x] += s0;
        acc[3 * x + 1] += s1;
        acc[3 * x + 2] += s2;
      }
    }
    uint8_t* d = dst + static_cast<size_t>(y) * dstStride;
    for (int x = 0; x < dw; ++x, d += 4) {
      d[0] = static_cast<uint8_t>(((acc[3 * x] * static_cast<uint64_t>(recip)) + (1u << 23)) >> 24);
      d[1] = static_cast<uint8_t>(((acc[3 * x + 1] * static_cast<uint64_t>(recip)) + (1u << 23)) >> 24);
      d[2] = static_cast<uint8_t>(((acc[3 * x + 2] * static_cast<uint64_t>(recip)) + (1u << 23)) >> 24);
      d[3] = 255;
    }
  }
}

void Scaler::scaleBGRX(const uint8_t* src, int srcW, int srcH, int srcStride, uint8_t* dst,
                       int dstW, int dstH, int dstStride) {
  if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) return;
  if (srcW == dstW && srcH == dstH) {
    for (int y = 0; y < dstH; ++y)
      std::memcpy(dst + static_cast<size_t>(y) * dstStride,
                  src + static_cast<size_t>(y) * srcStride, static_cast<size_t>(dstW) * 4);
    return;
  }
  // Integer pre-reduction keeps every source pixel contributing (area
  // average) so text and thin lines don't alias away.
  int k = std::min(srcW / dstW, srcH / dstH);
  if (k >= 2) {
    const int tw = srcW / k, th = srcH / k;
    if (tw == dstW && th == dstH) {
      boxDownscaleBGRX(src, srcW, srcH, srcStride, k, dst, dstStride);
      return;
    }
    tmp_.resize(static_cast<size_t>(tw) * th * 4);
    boxDownscaleBGRX(src, srcW, srcH, srcStride, k, tmp_.data(), tw * 4);
    src = tmp_.data();
    srcW = tw;
    srcH = th;
    srcStride = tw * 4;
  }

  // Bilinear, 8-bit weights, pixel-centre aligned. Separable: blend the two
  // source rows into a temporary row, then blend horizontally. Two channels
  // are interpolated per 32-bit multiply (B/R and G/X lanes).
  xOff_.resize(static_cast<size_t>(dstW));
  xW_.resize(static_cast<size_t>(dstW));
  const int64_t sx = (static_cast<int64_t>(srcW) << 16) / dstW;
  for (int x = 0; x < dstW; ++x) {
    int64_t fx = (x * sx) + sx / 2 - (1 << 15);
    if (fx < 0) fx = 0;
    int ix = static_cast<int>(fx >> 16);
    int w = static_cast<int>((fx >> 8) & 0xFF);
    if (ix >= srcW - 1) {
      ix = srcW - 1;
      w = 0;
    }
    xOff_[x] = ix;
    xW_[x] = static_cast<uint16_t>(w);
  }
  rowTmp_.resize(static_cast<size_t>(srcW) + 1);
  uint32_t* row = rowTmp_.data();
  const int64_t sy = (static_cast<int64_t>(srcH) << 16) / dstH;
  for (int y = 0; y < dstH; ++y) {
    int64_t fy = (y * sy) + sy / 2 - (1 << 15);
    if (fy < 0) fy = 0;
    int iy = static_cast<int>(fy >> 16);
    uint32_t wy = static_cast<uint32_t>((fy >> 8) & 0xFF);
    if (iy >= srcH - 1) {
      iy = srcH - 1;
      wy = 0;
    }
    const uint32_t* r0 = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(iy) * srcStride);
    if (wy == 0) {
      std::memcpy(row, r0, static_cast<size_t>(srcW) * 4);
    } else {
      const uint32_t* r1 = reinterpret_cast<const uint32_t*>(
          src + static_cast<size_t>(iy + 1) * srcStride);
      for (int x = 0; x < srcW; ++x) row[x] = lerpPixel(r0[x], r1[x], wy);
    }
    row[srcW] = row[srcW - 1];
    uint32_t* d = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * dstStride);
    for (int x = 0; x < dstW; ++x) {
      const int o = xOff_[x];
      const uint32_t wx = xW_[x];
      d[x] = (wx ? lerpPixel(row[o], row[o + 1], wx) : row[o]) | 0xFF000000u;
    }
  }
}

}  // namespace wp
