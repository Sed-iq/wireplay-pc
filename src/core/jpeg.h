// JPEG encoding of BGRX frames (libjpeg-turbo, or stb_image_write fallback),
// plus a small decoder used by tests and the fake phone.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace wp {

class JpegEncoder {
 public:
  JpegEncoder();
  ~JpegEncoder();
  JpegEncoder(const JpegEncoder&) = delete;
  JpegEncoder& operator=(const JpegEncoder&) = delete;

  // Encodes a BGRX image (4 bytes per pixel, X ignored). Returns false on
  // error. `out` is resized to the encoded size.
  bool encodeBGRX(const uint8_t* pixels, int width, int height, int stride, int quality,
                  std::vector<uint8_t>& out);
  // "libjpeg-turbo 2.1.5", "stb_image_write", ...
  static std::string backendName();
  // Whether the fast integer DCT is used (lower quality, faster).
  void setFastDct(bool fast) { fastDct_ = fast; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool fastDct_ = false;
};

struct DecodedImage {
  int width = 0, height = 0;
  std::vector<uint8_t> rgb;  // 3 bytes per pixel
};

// Decodes a JPEG (libjpeg backends only; returns false with stb).
bool decodeJpeg(const uint8_t* data, size_t size, DecodedImage& out, std::string* err = nullptr);
bool jpegDecodeSupported();

}  // namespace wp
