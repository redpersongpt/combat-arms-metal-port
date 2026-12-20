// sys/mac/image_mac.h - image files through ImageIO (window_mac.mm), plain C interface.
#ifndef LTMAC_IMAGE_MAC_H
#define LTMAC_IMAGE_MAC_H
#ifdef __cplusplus
extern "C" {
#endif
// Writes a 32-bit BGRA (D3DFMT_A8R8G8B8 / X8R8G8B8 memory layout) image as PNG. Returns 1 on success.
int ltmac_WritePNG(const char *path, const void *bgra, int width, int height, int pitch, int keepAlpha);
// Reads an image file (PNG, JPEG, ...) as tightly packed 32-bit BGRA in sRGB (the layout ltmac_WritePNG
// takes: a PNG it wrote reads back unchanged). *bgra is malloc'ed (free() it). Returns 1 on success.
int ltmac_ReadImageBGRA(const char *path, unsigned char **bgra, int *width, int *height);
#ifdef __cplusplus
}
#endif
#endif
