#include "core/jpeg.h"

#include <cstdio>
#include <cstring>

#if defined(WIREPLAY_JPEG_LIBJPEG)
#include <csetjmp>
extern "C" {
#include <jpeglib.h>
}
#elif defined(WIREPLAY_JPEG_STB)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <stb_image_write.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#else
#error "No JPEG backend selected (WIREPLAY_JPEG_LIBJPEG or WIREPLAY_JPEG_STB)"
#endif

namespace wp {

#if defined(WIREPLAY_JPEG_LIBJPEG)

namespace {

struct ErrorMgr {
  jpeg_error_mgr pub;
  std::jmp_buf jump;
  char message[JMSG_LENGTH_MAX];
};

void onError(j_common_ptr cinfo) {
  auto* err = reinterpret_cast<ErrorMgr*>(cinfo->err);
  (*cinfo->err->format_message)(cinfo, err->message);
  std::longjmp(err->jump, 1);
}

void onOutputMessage(j_common_ptr) {}

// Destination manager that appends into a std::vector.
struct VectorDest {
  jpeg_destination_mgr pub;
  std::vector<uint8_t>* out;
};

void destInit(j_compress_ptr cinfo) {
  auto* d = reinterpret_cast<VectorDest*>(cinfo->dest);
  if (d->out->size() < 65536) d->out->resize(65536);
  d->pub.next_output_byte = d->out->data();
  d->pub.free_in_buffer = d->out->size();
}

boolean destEmpty(j_compress_ptr cinfo) {
  auto* d = reinterpret_cast<VectorDest*>(cinfo->dest);
  const size_t used = d->out->size();  // whole buffer is full when this is called
  d->out->resize(used * 2);
  d->pub.next_output_byte = d->out->data() + used;
  d->pub.free_in_buffer = d->out->size() - used;
  return TRUE;
}

void destTerm(j_compress_ptr cinfo) {
  auto* d = reinterpret_cast<VectorDest*>(cinfo->dest);
  d->out->resize(d->out->size() - d->pub.free_in_buffer);
}

}  // namespace

struct JpegEncoder::Impl {
  jpeg_compress_struct cinfo{};
  ErrorMgr err{};
  VectorDest dest{};
  std::vector<JSAMPROW> rows;
  std::vector<uint8_t> rgb;  // used only without JCS_EXTENSIONS
  bool created = false;

  Impl() {
    cinfo.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = onError;
    err.pub.output_message = onOutputMessage;
    jpeg_create_compress(&cinfo);
    created = true;
    dest.pub.init_destination = destInit;
    dest.pub.empty_output_buffer = destEmpty;
    dest.pub.term_destination = destTerm;
    cinfo.dest = &dest.pub;
  }
  ~Impl() {
    if (created) {
      cinfo.dest = nullptr;  // not heap-allocated by libjpeg
      jpeg_destroy_compress(&cinfo);
    }
  }
};

JpegEncoder::JpegEncoder() : impl_(new Impl) {}
JpegEncoder::~JpegEncoder() = default;

std::string JpegEncoder::backendName() {
#if defined(LIBJPEG_TURBO_VERSION_NUMBER)
  const int v = LIBJPEG_TURBO_VERSION_NUMBER;
  return "libjpeg-turbo " + std::to_string(v / 1000000) + "." + std::to_string((v / 1000) % 1000) +
         "." + std::to_string(v % 1000);
#else
  return "libjpeg " + std::to_string(JPEG_LIB_VERSION);
#endif
}

bool JpegEncoder::encodeBGRX(const uint8_t* pixels, int width, int height, int stride,
                             int quality, std::vector<uint8_t>& out) {
  if (!pixels || width <= 0 || height <= 0) return false;
  Impl& im = *impl_;
  if (quality < 1) quality = 1;
  if (quality > 100) quality = 100;
  im.dest.out = &out;
  im.rows.resize(static_cast<size_t>(height));
#if defined(JCS_EXTENSIONS)
  for (int y = 0; y < height; ++y)
    im.rows[static_cast<size_t>(y)] =
        const_cast<JSAMPROW>(pixels + static_cast<size_t>(y) * static_cast<size_t>(stride));
#else
  im.rgb.resize(static_cast<size_t>(width) * height * 3);
  for (int y = 0; y < height; ++y) {
    const uint8_t* s = pixels + static_cast<size_t>(y) * stride;
    uint8_t* d = im.rgb.data() + static_cast<size_t>(y) * width * 3;
    for (int x = 0; x < width; ++x, s += 4, d += 3) {
      d[0] = s[2];
      d[1] = s[1];
      d[2] = s[0];
    }
    im.rows[static_cast<size_t>(y)] = d - static_cast<size_t>(width) * 3;
  }
#endif
  if (setjmp(im.err.jump)) {
    jpeg_abort_compress(&im.cinfo);
    out.clear();
    return false;
  }
  im.cinfo.image_width = static_cast<JDIMENSION>(width);
  im.cinfo.image_height = static_cast<JDIMENSION>(height);
#if defined(JCS_EXTENSIONS)
  im.cinfo.input_components = 4;
  im.cinfo.in_color_space = JCS_EXT_BGRX;
#else
  im.cinfo.input_components = 3;
  im.cinfo.in_color_space = JCS_RGB;
#endif
  jpeg_set_defaults(&im.cinfo);
  jpeg_set_quality(&im.cinfo, quality, TRUE);
  im.cinfo.dct_method = fastDct_ ? JDCT_IFAST : JDCT_ISLOW;
  im.cinfo.optimize_coding = FALSE;
  jpeg_start_compress(&im.cinfo, TRUE);
  while (im.cinfo.next_scanline < im.cinfo.image_height) {
    jpeg_write_scanlines(&im.cinfo, im.rows.data() + im.cinfo.next_scanline,
                         im.cinfo.image_height - im.cinfo.next_scanline);
  }
  jpeg_finish_compress(&im.cinfo);
  return true;
}

bool jpegDecodeSupported() { return true; }

bool decodeJpeg(const uint8_t* data, size_t size, DecodedImage& out, std::string* errOut) {
  jpeg_decompress_struct cinfo{};
  ErrorMgr err{};
  cinfo.err = jpeg_std_error(&err.pub);
  err.pub.error_exit = onError;
  err.pub.output_message = onOutputMessage;
  if (setjmp(err.jump)) {
    if (errOut) *errOut = err.message;
    jpeg_destroy_decompress(&cinfo);
    return false;
  }
  jpeg_create_decompress(&cinfo);
  jpeg_mem_src(&cinfo, const_cast<unsigned char*>(data), static_cast<unsigned long>(size));
  if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
    if (errOut) *errOut = "no JPEG header";
    jpeg_destroy_decompress(&cinfo);
    return false;
  }
  cinfo.out_color_space = JCS_RGB;
  jpeg_start_decompress(&cinfo);
  out.width = static_cast<int>(cinfo.output_width);
  out.height = static_cast<int>(cinfo.output_height);
  out.rgb.resize(static_cast<size_t>(out.width) * out.height * 3);
  while (cinfo.output_scanline < cinfo.output_height) {
    JSAMPROW row = out.rgb.data() + static_cast<size_t>(cinfo.output_scanline) * out.width * 3;
    jpeg_read_scanlines(&cinfo, &row, 1);
  }
  jpeg_finish_decompress(&cinfo);
  jpeg_destroy_decompress(&cinfo);
  return true;
}

#else  // WIREPLAY_JPEG_STB

struct JpegEncoder::Impl {
  std::vector<uint8_t> rgb;
};

JpegEncoder::JpegEncoder() : impl_(new Impl) {}
JpegEncoder::~JpegEncoder() = default;

std::string JpegEncoder::backendName() { return "stb_image_write"; }

namespace {
void appendCb(void* ctx, void* data, int size) {
  auto* v = static_cast<std::vector<uint8_t>*>(ctx);
  const auto* p = static_cast<const uint8_t*>(data);
  v->insert(v->end(), p, p + size);
}
}  // namespace

bool JpegEncoder::encodeBGRX(const uint8_t* pixels, int width, int height, int stride,
                             int quality, std::vector<uint8_t>& out) {
  if (!pixels || width <= 0 || height <= 0) return false;
  auto& rgb = impl_->rgb;
  rgb.resize(static_cast<size_t>(width) * height * 3);
  for (int y = 0; y < height; ++y) {
    const uint8_t* s = pixels + static_cast<size_t>(y) * stride;
    uint8_t* d = rgb.data() + static_cast<size_t>(y) * width * 3;
    for (int x = 0; x < width; ++x, s += 4, d += 3) {
      d[0] = s[2];
      d[1] = s[1];
      d[2] = s[0];
    }
  }
  out.clear();
  return stbi_write_jpg_to_func(appendCb, &out, width, height, 3, rgb.data(), quality) != 0;
}

bool jpegDecodeSupported() { return false; }

bool decodeJpeg(const uint8_t*, size_t, DecodedImage&, std::string* err) {
  if (err) *err = "JPEG decoding not available with the stb backend";
  return false;
}

#endif

}  // namespace wp
