/* Public API (x360hw.h) over the GPU passes (gpu_idct.cpp, gpu_deblock.cpp) and FFmpeg's parse-only mode. */
#include "x360hw_internal.h"
#include "x360hw.h"
#include "gpu_deblock.h"
#include "gpu_idct.h"

extern "C" {
#include <libavcodec/avcodec.h>
extern AVCodec ff_h264_decoder;
extern int ff_h264_gpujob_mode;
extern int ff_h264_slice_contexts;
extern volatile long ff_h264_gpujob_bad;
extern int ff_h264_gpujob_out_set;
void ff_h264_gpujob_reset(void);
/* XBMC-360's pthreads (FFmpeg's slice threads) */
int ptw32_processInitialize(void);
extern LONG (WINAPI *ptw32_interlocked_compare_exchange)(LONG *, LONG, LONG);
}

#define GJ_UNSUPPORTED  255     /* h264.h */
#define GJ_REF_NOT_PREV 256

static D3DDevice *g_dev;
static CRITICAL_SECTION g_lock;
static int g_w, g_h;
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

AVCodecContext *x360hw_open(int width, int height)
{
    if (g_open || !g_dev)
        return NULL;
    AVCodec *codec = &ff_h264_decoder;
    AVCodecContext *c = codec ? avcodec_alloc_context3(codec) : NULL;
    if (!c)
        return NULL;
    c->err_recognition = AV_EF_CAREFUL;
    c->thread_type = FF_THREAD_SLICE;
    c->thread_count = 4;
    c->width = width;
    c->height = height;
    c->pix_fmt = AV_PIX_FMT_YUV420P;
    ff_h264_slice_contexts = 16;            /* all slices of a picture in one dispatch (parse only) */
    if (avcodec_open2(c, codec, NULL) < 0) {
        ff_h264_slice_contexts = 0;
        av_free(c);
        return NULL;
    }
    unsigned rb = 0;
    const void *res = NULL;
    bool ok = gpu_deblock_open(width, height, true) && gpu_idct_open(width, height);
    if (ok) {
        res = gpu_idct_residual(&rb);
        ok = res != NULL;
    }
    if (!ok) {
        gpu_idct_close();
        gpu_deblock_close();
        ff_h264_slice_contexts = 0;
        avcodec_close(c);
        av_free(c);
        return NULL;
    }
    c->skip_loop_filter = AVDISCARD_ALL;    /* the GPU computes the edges from the parsed macroblocks */
    gpu_deblock_set_residual(res, rb);
    gpu_deblock_set_full(true);
    gpu_deblock_set_early(true);            /* each slice's IDCT and MC start when the slice is parsed */
    ff_h264_gpujob_mode = 2 | 8;            /* parse only, fill the GPU job records */
    ff_h264_gpujob_reset();
    g_w = width;
    g_h = height;
    g_open = true;
    return c;
}

int x360hw_decode(AVCodecContext *c, AVPacket *pkt, int *got)
{
    static AVFrame *frame;
    struct gpu_deblock_times t;
    if (!frame && !(frame = avcodec_alloc_frame()))
        return X360HW_ERROR;
    *got = 0;
    if (!pkt->size) {                       /* end of stream: FFmpeg outputs the pictures it still holds */
        if (avcodec_decode_video2(c, frame, got, pkt) < 0)
            return X360HW_ERROR;
        if (*got)
            gpu_deblock_show(ff_h264_gpujob_out_set);
        return X360HW_OK;
    }
    gpu_deblock_sync();
    gpu_idct_begin();
    gpu_deblock_begin_picture();
    ff_h264_gpujob_bad = 0;
    int ret = avcodec_decode_video2(c, frame, got, pkt);
    gpu_deblock_sync();
    if (!gpu_idct_run())
        ret = -1;
    if (ret < 0) {
        gpu_deblock_discard();
        *got = 0;
        return X360HW_ERROR;
    }
    memset(&t, 0, sizeof(t));
    bool built = gpu_deblock_frame(&t);
    if ((ff_h264_gpujob_bad & (GJ_UNSUPPORTED | GJ_REF_NOT_PREV)) || (built && t.in_bad)) {
        if (built)
            gpu_deblock_drop_last();
        *got = 0;
        return X360HW_UNSUPPORTED;
    }
    if (*got)                               /* FFmpeg's output picture (display order) */
        gpu_deblock_show(ff_h264_gpujob_out_set);
    return X360HW_OK;
}

int x360hw_picture(X360HwPicture *out)
{
    void *tex[3];
    if (!gpu_deblock_planes(out->data, out->pitch, tex))
        return X360HW_ERROR;
    for (int i = 0; i < 3; i++)
        out->tex[i] = (D3DTexture *)tex[i];
    out->width = g_w;
    out->height = g_h;
    return X360HW_OK;
}

void x360hw_wait(void)
{
    gpu_deblock_wait();
    gpu_deblock_invalidate_planes();
}

void x360hw_close(AVCodecContext **c)
{
    if (g_open) {
        gpu_deblock_sync();
        ff_h264_gpujob_mode = 0;
        ff_h264_slice_contexts = 0;
        gpu_deblock_set_early(false);
        gpu_idct_close();
        gpu_deblock_close();
        g_open = false;
    }
    if (*c) {
        avcodec_close(*c);
        av_free(*c);
        *c = NULL;
    }
}
