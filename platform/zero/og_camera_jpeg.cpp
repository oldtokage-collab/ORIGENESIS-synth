// og_camera's JPEG writer: stb_image_write (third-party, public domain / MIT),
// compiled on its own without the project warnings (as app/image_encode.cpp).
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

bool ogWriteJpeg(const char* path, int w, int h, const unsigned char* rgb, int quality) {
  return stbi_write_jpg(path, w, h, 3, rgb, quality) != 0;
}
