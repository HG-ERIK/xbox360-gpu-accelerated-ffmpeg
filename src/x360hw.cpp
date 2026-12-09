/* Public API (x360hw.h) over the GPU passes (gpu_idct.cpp, gpu_deblock.cpp) and FFmpeg's parse-only mode. */
#include "x360hw_internal.h"
#include "x360hw.h"
#include "gpu_deblock.h"
#include "gpu_idct.h"

extern "C" {
#include <libavcodec/avcodec.h>
extern int ff_h264_gpujob_mode;
extern int ff_h264_gpujob_interlaced;
extern int ff_h264_slice_contexts;
extern volatile long ff_h264_gpujob_bad;
extern int ff_h264_gpujob_out_set;
void ff_h264_gpujob_reset(void);
extern void (*ff_h264_gpujob_begin)(void);
extern int (*ff_h264_gpujob_end)(int ret, int *got_frame);
extern void *ff_h264_gpujob_frames[20];
extern enum AVDiscard ff_h264_gpujob_skip_loop_filter;
/* XBMC-360's pthreads (FFmpeg's slice threads) */
int ptw32_processInitialize(void);
extern LONG (WINAPI *ptw32_interlocked_compare_exchange)(LONG *, LONG, LONG);
}

#define GJ_UNSUPPORTED  255     /* h264.h */
#define GJ_REF_NOT_PREV 256

static D3DDevice *g_dev;
static CRITICAL_SECTION g_lock;
static X360HwPicture g_pics[20];    /* per plane set: what AVFrame.data[3] points to */
static bool g_open;

D3DDevice *gfx_begin(void)
{
    EnterCriticalSection(&g_lock);
    g_dev->AcquireThreadOwnership();
    return g_dev;
}

void gfx_end(void)
{
    g_dev->ReleaseThreadOwnership();
    LeaveCriticalSection(&g_lock);
}

static LONG WINAPI compare_exchange(LONG *target, LONG value, LONG comparand)
{
    return InterlockedCompareExchange(target, value, comparand);
}

void x360hw_init(D3DDevice *device)
{
    /* pthreads' own fallback for this is x86 code: install the Xenon atomic before any thread starts */
    ptw32_interlocked_compare_exchange = compare_exchange;
    ptw32_processInitialize();
    g_dev = device;
    InitializeCriticalSection(&g_lock);
    device->ReleaseThreadOwnership();
}

D3DDevice *x360hw_lock(void) { return gfx_begin(); }
void x360hw_unlock(void) { gfx_end(); }

static AVCodecContext *g_ctx;           /* the decoder that has the GPU */

/* Before FFmpeg parses an access unit: switch the GPU inputs to the free set. */
static void begin_picture(void)
{
    gpu_deblock_sync();
    gpu_idct_begin();
    gpu_deblock_begin_picture();
    ff_h264_gpujob_bad = 0;
}

/* After the parse: queue the GPU passes. AVERROR_PATCHWELCOME when the GPU path cannot build the picture. */
static int end_picture(int ret, int *got)
{
    struct gpu_deblock_times t;
    if (ret >= 0)
        gpu_deblock_masks();                /* on the slice threads, while the feeder sends the last slices */
    gpu_deblock_sync();
    if (!gpu_idct_run() && ret >= 0)
        ret = -1;
    if (ret < 0) {
        gpu_deblock_discard();
        *got = 0;
        return ret;
    }
    bool built = gpu_deblock_frame(&t);
    if ((ff_h264_gpujob_bad & (GJ_UNSUPPORTED | GJ_REF_NOT_PREV)) || (built && t.in_bad)) {
        if (built)
            gpu_deblock_drop_last();
        *got = 0;
        return AVERROR_PATCHWELCOME;
    }
    if (*got)                               /* keeps the shown picture's set out of reuse for a while */
        gpu_deblock_show(ff_h264_gpujob_out_set);
    return ret;
}

/* FFmpeg's parse still uses its own picture buffers (reference lists, error concealment): plain 4:2:0 ones. */
static int get_buffer(AVCodecContext *c, AVFrame *f)
{
    c->pix_fmt = AV_PIX_FMT_YUV420P;
    int r = avcodec_default_get_buffer(c, f);
    c->pix_fmt = AV_PIX_FMT_X360;
    f->format = AV_PIX_FMT_X360;
    for (int k = 0; k < 20; k++) {          /* the visible size is known from here on */
        g_pics[k].width = c->width;
        g_pics[k].height = c->height;
    }
    return r;
}

static void close_gpu(void)
{
    if (!g_open)
        return;
    gpu_deblock_sync();
    ff_h264_gpujob_begin = NULL;
    ff_h264_gpujob_end = NULL;
    ff_h264_gpujob_mode = 0;
    ff_h264_slice_contexts = 0;
    memset(ff_h264_gpujob_frames, 0, sizeof(ff_h264_gpujob_frames));
    gpu_deblock_set_early(false);
    gpu_idct_close();
    gpu_deblock_close();
    if (g_ctx)
        g_ctx->skip_loop_filter = ff_h264_gpujob_skip_loop_filter;
    ff_h264_gpujob_skip_loop_filter = AVDISCARD_DEFAULT;
    g_open = false;
    g_ctx = NULL;
}

static bool open_gpu(AVCodecContext *c)
{
    if (!g_dev || c->coded_width <= 0 || c->coded_height <= 0 || (g_open && g_ctx != c))
        return false;
    close_gpu();                            /* a new size on the same decoder */
    unsigned rb = 0;
    const void *res = NULL;
    if (!gpu_deblock_open(c->coded_width, c->coded_height, true) || !gpu_idct_open(c->coded_width, c->coded_height) ||
        !(res = gpu_idct_residual(&rb))) {
        gpu_idct_close();
        gpu_deblock_close();
        return false;
    }
    for (int k = 0; k < 20; k++) {
        void *tex[3];
        ff_h264_gpujob_frames[k] = NULL;
        if (!gpu_deblock_planes(k, g_pics[k].data, g_pics[k].pitch, tex))
            continue;
        for (int i = 0; i < 3; i++)
            g_pics[k].tex[i] = (D3DTexture *)tex[i];
        ff_h264_gpujob_frames[k] = &g_pics[k];
    }
    ff_h264_slice_contexts = 16;            /* all slices of a picture in one dispatch (parse only) */
    ff_h264_gpujob_skip_loop_filter = c->skip_loop_filter;  /* the app's, for the GPU edges */
    c->skip_loop_filter = AVDISCARD_ALL;    /* the GPU computes the edges from the parsed macroblocks */
    c->get_buffer = get_buffer;
    gpu_deblock_set_residual(res, rb);
    gpu_deblock_set_full(true);
    gpu_deblock_set_early(true);            /* each slice's IDCT and MC start when the slice is parsed */
    ff_h264_gpujob_mode = 2 | 8;            /* parse only, fill the GPU job records */
    ff_h264_gpujob_reset();
    ff_h264_gpujob_begin = begin_picture;
    ff_h264_gpujob_end = end_picture;
    g_open = true;
    g_ctx = c;
    begin_picture();                        /* this access unit's parse is already under way */
    return true;
}

enum AVPixelFormat x360hw_get_format(AVCodecContext *c, const enum AVPixelFormat *fmt)
{
    for (const enum AVPixelFormat *f = fmt; *f != AV_PIX_FMT_NONE; f++)
        if (*f == AV_PIX_FMT_X360 && open_gpu(c))
            return AV_PIX_FMT_X360;
    return avcodec_default_get_format(c, fmt);     /* skips hardware formats */
}

void x360hw_allow_interlaced(int on)
{
    ff_h264_gpujob_interlaced = on;
}

void x360hw_wait(const AVFrame *f)
{
    gpu_deblock_wait();
    if (f && f->format == AV_PIX_FMT_X360 && f->data[3])
        gpu_deblock_invalidate_planes((int)((X360HwPicture *)f->data[3] - g_pics));
}

X360HwPicture *x360hw_frame_hold(const AVFrame *f)
{
    if (!g_open || !f || f->format != AV_PIX_FMT_X360 || !f->data[3])
        return NULL;
    X360HwPicture *p = (X360HwPicture *)f->data[3];
    return gpu_deblock_hold((int)(p - g_pics), 1) ? NULL : p;
}

void x360hw_frame_release(X360HwPicture *p)
{
    if (g_open && p)
        gpu_deblock_hold((int)(p - g_pics), -1);
}

void x360hw_close(AVCodecContext **c)
{
    if (*c && *c == g_ctx)
        close_gpu();
    if (*c) {
        avcodec_close(*c);
        av_free(*c);
        *c = NULL;
    }
}
