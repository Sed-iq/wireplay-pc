// Fast BGRX (32-bit) image downscaler: integer box pre-filter + bilinear.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace wp {

// Size that fits inside maxW x maxH keeping the aspect ratio, never larger
// than the source. Both results are at least 1. Rounded to even numbers when
// that stays within bounds (friendlier to chroma subsampling).
void fitInside(int srcW, int srcH, int maxW, int maxH, int& outW, int& outH);

class Scaler {
 public:
  // Scales a BGRX image. `dst` must hold dstStride * dstH bytes.
  // Picks an integer box filter (area average) for the bulk of the reduction
  // and bilinear interpolation for the remainder.
  void scaleBGRX(const uint8_t* src, int srcW, int srcH, int srcStride, uint8_t* dst, int dstW,
                 int dstH, int dstStride);

 private:
  std::vector<uint8_t> tmp_;
  std::vector<uint32_t> rowTmp_;
  std::vector<int> xOff_;
  std::vector<uint16_t> xW_;
};

// Box-filter downscale by an integer factor (exposed for tests).
void boxDownscaleBGRX(const uint8_t* src, int srcW, int srcH, int srcStride, int factor,
                      uint8_t* dst, int dstStride);

}  // namespace wp
