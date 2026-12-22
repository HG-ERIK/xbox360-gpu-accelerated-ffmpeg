/* x360hw: H.264 decoding with FFmpeg on the Xbox 360, picture reconstruction on the Xenos GPU.
 *
 * FFmpeg parses the bitstream on the CPU (CABAC, motion vectors, coefficients); the GPU does the inverse
 * transforms, motion compensation, intra prediction, deblocking and writes the Y, U and V planes. The output is
 * bit-exact with FFmpeg's software decoder. One GPU decoder can be open at a time.
 *
 * It plugs into FFmpeg's own decoding calls:
 *   x360hw_init(device);                       once, on the thread that created the device
 *   c = avcodec_alloc_context3(&ff_h264_decoder);
 *   c->get_format = x360hw_get_format;         picks AV_PIX_FMT_X360 when the GPU decoder can open
 *   c->thread_type, c->thread_count = 4;       see Modes below
 *   avcodec_open2(c, ...);
 *   for each access unit:
 *       r = avcodec_decode_video2(c, frame, &got, &pkt);
 *       AVERROR_PATCHWELCOME: a feature the GPU path does not build yet; close, go on with plain FFmpeg
 *       if (got && frame->format == AV_PIX_FMT_X360)
 *           draw ((X360HwPicture *)frame->data[3])->tex[0..2] (L8 textures)
 *       else if (got): a plain FFmpeg picture (the GPU decoder could not open)
 *   x360hw_close(&c);
 *
 * While a GPU decoder is open the library draws from its own threads: use the device only between
 * x360hw_lock() and x360hw_unlock(). */
#ifndef X360HW_H
#define X360HW_H
#include <xtl.h>
#include <stdint.h>
#include <libavutil/pixfmt.h>

struct AVCodecContext;
struct AVFrame;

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

/* AVCodecContext.get_format for FFmpeg's H.264 decoder: AV_PIX_FMT_X360 when the GPU decoder opens for the
 * stream's size (up to 2560x1440), else FFmpeg's default choice. */
enum AVPixelFormat x360hw_get_format(struct AVCodecContext *c, const enum AVPixelFormat *fmt);
/* Modes, through FFmpeg's own options (set before avcodec_open2):
 *   thread_type FF_THREAD_FRAME    parses thread_count pictures at once (up to 6): for files, which mostly have one
 *                                  slice per picture; pictures come out thread_count - 1 calls later, interlaced
 *                                  streams decode in software
 *   thread_type FF_THREAD_SLICE    parses the slices of one picture at once: lowest delay, for streams with several
 *                                  slices per picture
 *   flags |= CODEC_FLAG_LOW_DELAY  each picture comes out of the call that decodes it (no reordering delay)
 *   skip_loop_filter               AVDISCARD_ALL, _NONKEY, _BIDIR or _NONREF: no deblocking for those pictures,
 *                                  as in FFmpeg's software decoder (faster, lower quality)
 * Default: FFmpeg's reordering, every picture deblocked; x360hw_frame_hold lets a player queue pictures. */

/* Interlaced streams (MBAFF) on the GPU too: off by default, they decode in software (the GPU path is bit-exact
 * but slower than FFmpeg's software decoder there so far). Slice threads only. Call before the decoder opens. */
void x360hw_allow_interlaced(int on);
/* Waits until the GPU has finished the queued pictures and drops stale CPU cache lines of frame f's planes (an
 * AV_PIX_FMT_X360 frame), so the CPU can read them. Drawing with the textures needs no wait. */
void x360hw_wait(const struct AVFrame *f);
/* A decoded frame's picture stays valid only until the next decode call. x360hw_frame_hold keeps it (its planes are
 * not reused) until x360hw_frame_release, up to 4 at a time, 8 with FF_THREAD_FRAME (NULL beyond that). Call both on the thread that decodes, before the next decode call;
 * a player can then decode ahead and show the pictures at its own pace. Closing the decoder drops all holds. */
X360HwPicture *x360hw_frame_hold(const struct AVFrame *f);
void x360hw_frame_release(X360HwPicture *p);
/* Closes the decoder (avcodec_close, av_free) and gives the GPU decoder back. */
void x360hw_close(struct AVCodecContext **c);

#ifdef __cplusplus
}
#endif
#endif
