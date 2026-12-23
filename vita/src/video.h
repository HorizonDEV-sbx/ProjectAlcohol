#ifndef DGR_VIDEO_H
#define DGR_VIDEO_H
#include <stddef.h>
#include <stdint.h>
#include <vita2d.h>
#define DGR_W 960
#define DGR_H 544
/* Adds a line to the log, saved to ux0:data/DGRS00001/log.txt by a slow thread of its own. */
void dgr_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
int video_init(void);
/* Decodes one Annex B access unit into the texture. Returns 1 if a picture came out, 0 if not yet, <0 on error. */
int video_decode(const uint8_t *data, size_t len, vita2d_texture *target);
/* A 960x544 texture the decoder writes YUV420 into, drawn with BT.709 colour conversion. */
vita2d_texture *video_create_texture(void);
void video_fini(void);
#endif
