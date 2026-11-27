/* x360hw: H.264 decoding with FFmpeg on the Xbox 360, picture reconstruction on the Xenos GPU.
 *
 * FFmpeg parses the bitstream on the CPU (CABAC, motion vectors, coefficients); the GPU does the inverse
 * transforms, motion compensation, intra prediction, deblocking and writes the Y, U and V planes. The output is
 * bit-exact with FFmpeg's software decoder. One GPU decoder can be open at a time.
 *
 * Typical use:
 *   x360hw_init(device);                       once, on the thread that created the device
 *   c = x360hw_open(width, height);            NULL: use plain FFmpeg
 *   for each access unit:
 *       r = x360hw_decode(c, &pkt, &got);      X360HW_UNSUPPORTED: close, continue with plain FFmpeg
 *       if (got) x360hw_picture(&pic);         draw pic.tex[0..2] (L8 textures)
 *   x360hw_close(&c);
 *
 * While a GPU decoder is open the library draws from its own threads: use the device only between
 * x360hw_lock() and x360hw_unlock(). */
#ifndef X360HW_H
#define X360HW_H
#include <xtl.h>
#include <stdint.h>

struct AVCodecContext;
struct AVPacket;

#define X360HW_OK            0
#define X360HW_UNSUPPORTED   1   /* stream feature the GPU path cannot build yet (see README) */
#define X360HW_ERROR        -1   /* decode error (as avcodec_decode_video2 < 0) */

typedef struct X360HwPicture {
    D3DTexture *tex[3];          /* Y, U, V as LIN_L8 textures over the planes below */
    uint8_t *data[3];            /* the planes in GPU memory (call x360hw_wait before the CPU reads them) */
    int pitch[3];
    int width, height;
} X360HwPicture;

#ifdef __cplusplus
extern "C" {
#endif

/* Gives the library the device and sets up FFmpeg's threads. Call once, before opening any FFmpeg decoder (also a
 * software one), on the thread that owns the device; that thread's ownership is released. */
void x360hw_init(D3DDevice *device);
D3DDevice *x360hw_lock(void);
void x360hw_unlock(void);

/* Opens FFmpeg's H.264 decoder in GPU mode for pictures of this size (up to 1920x1088), 4 slice threads. */
struct AVCodecContext *x360hw_open(int width, int height);
/* Parses one access unit and queues its GPU passes. *got: a new picture is ready for x360hw_picture. */
int x360hw_decode(struct AVCodecContext *c, struct AVPacket *pkt, int *got);
/* The newest decoded picture (the GPU may still be writing it; draws issued after this call see it finished). */
int x360hw_picture(X360HwPicture *out);
/* Waits until the GPU has finished the newest picture and drops stale CPU cache lines of its planes. */
void x360hw_wait(void);
void x360hw_close(struct AVCodecContext **c);

#ifdef __cplusplus
}
#endif
#endif
