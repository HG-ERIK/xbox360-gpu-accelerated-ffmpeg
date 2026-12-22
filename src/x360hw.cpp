/* Public API (x360hw.h) over the GPU passes (gpu_idct.cpp, gpu_deblock.cpp) and FFmpeg's parse-only mode. */
#include "x360hw_internal.h"
#include "x360hw.h"
#include "gpu_deblock.h"
#include "gpu_idct.h"

extern "C" {
#include <libavcodec/h264_gpujob.h>
extern int ff_h264_slice_contexts;
/* XBMC-360's pthreads (FFmpeg's slice threads) */
int ptw32_processInitialize(void);
extern LONG (WINAPI *ptw32_interlocked_compare_exchange)(LONG *, LONG, LONG);
}

static D3DDevice *g_dev;
static CRITICAL_SECTION g_lock;
static X360HwPicture g_pics[GJ_MAXSETS];    /* per plane set: what AVFrame.data[3] points to */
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

static AVCodecContext *g_ctx;           /* the application's decoder that has the GPU */
static GpuJob *g_jobs;                  /* used in turn */
static int g_njobs, g_cur, g_threadJob[GJ_MAXJOBS];     /* frame threads: the job each one writes */
static bool g_pending[GJ_MAXJOBS];      /* parsed or being parsed, not queued on the GPU yet */
long x360hw_bad;                        /* why the last picture was not built (GJ_*) */

/* Before FFmpeg parses an access unit. With frame threads the application's thread waits in its decode call
 * meanwhile. */
static GpuJob *begin_picture(AVCodecContext *c)
{
    int thread;
    if (!g_open || ff_thread_user(c, &thread) != g_ctx)
        return NULL;
    const int k = g_cur = (g_cur + 1) % g_njobs;
    if (thread >= 0)
        g_threadJob[thread] = k;
    else
        gpu_deblock_sync();
    GpuJob *j = &g_jobs[k];
    gpu_idct_begin(k);
    gpu_deblock_begin(k);
    for (int i = 0; i < g_njobs; i++)       /* pictures the application gets with the frames still being parsed */
        if (i != k && g_pending[i] && g_jobs[i].out_set >= 0)
            j->keep |= 1u << g_jobs[i].out_set;
    j->out_set = -1;
    j->pictures = j->has_b = j->deblock = j->mbaff = 0;
    j->bad = 0;
    j->parsing = 1;
    g_pending[k] = true;
    if (thread < 0)
        gpu_deblock_select(k);              /* the slices go to the GPU during the parse */
    return j;
}

/* Frame threads: the picture is parsed (on its thread, the pictures before it may still be). */
static void picture_parsed(GpuJob *j)
{
    gpu_idct_parsed((int)(j - g_jobs));
    gpu_deblock_parsed((int)(j - g_jobs));
}

/* After the parse: queue the GPU passes. AVERROR_PATCHWELCOME when the GPU path cannot build the picture. */
static int end_picture(AVCodecContext *c, const AVFrame *f, int ret, int *got)
{
    struct gpu_deblock_times t;
    int thread, k = g_cur;
    if (!g_open || ff_thread_user(c, &thread) != g_ctx || !g_pending[thread < 0 ? k : k = g_threadJob[thread]]) {
        if (f->format == AV_PIX_FMT_X360)   /* its planes went with the decoder of the old picture size */
            *got = 0;
        return ret;
    }
    g_pending[k] = false;
    GpuJob *j = &g_jobs[k];
    if (thread >= 0) {
        if (ret < 0) {
            *got = 0;
            return ret;
        }
        gpu_deblock_select(k);
    }
    gpu_deblock_sync();
    if (j->bad & GJ_UNSUPPORTED) {          /* never to the GPU: wrong lists make it write outside the planes */
        x360hw_bad = j->bad;
        gpu_deblock_discard();
        *got = 0;
        return AVERROR_PATCHWELCOME;
    }
    if (!gpu_idct_run(k) && ret >= 0)
        ret = -1;
    if (ret < 0) {
        gpu_deblock_discard();
        *got = 0;
        return ret;
    }
    bool built = gpu_deblock_frame(&t);
    x360hw_bad = j->bad;
    if ((j->bad & GJ_REF_NOT_PREV) || (built && t.in_bad)) {
        if (built)
            gpu_deblock_drop_last();
        *got = 0;
        return AVERROR_PATCHWELCOME;
    }
    if (*got)                               /* keeps the shown picture's set out of reuse for a while */
        gpu_deblock_show(j->out_set);
    return ret;
}

/* The parse needs a picture buffer per picture (it tells references apart by address) but no pixels: all pictures share
 * one buffer, 16 bytes apart. Error concealment writes there, nothing reads it. */
const int NBUF = 256;
static uint8_t *g_dummy;
static int g_dummyLine, g_dummyRows;
static volatile LONG g_dummyUsed[NBUF];

static bool alloc_dummy(int w, int h)
{
    g_dummyLine = ((w + 31) & ~31) + 64;
    g_dummyRows = ((h + 31) & ~31) + 66;
    g_dummy = (uint8_t *)_aligned_malloc((g_dummyLine * g_dummyRows + NBUF * 16) * 2, 128);
    return g_dummy != NULL;
}

static int get_buffer(AVCodecContext *c, AVFrame *f)
{
    if (c->pix_fmt != AV_PIX_FMT_X360)      /* the decoder went on in software */
        return avcodec_default_get_buffer(c, f);
    int id = 0;
    while (id < NBUF && InterlockedCompareExchange(&g_dummyUsed[id], 1, 0))
        id++;
    if (id == NBUF || !g_dummy)
        return AVERROR(ENOMEM);
    uint8_t *base = g_dummy + id * 16;
    memset(f->data, 0, sizeof(f->data));
    for (int i = 0; i < 3; i++) {
        const int line = i ? g_dummyLine / 2 : g_dummyLine, edge = i ? 16 : 32;
        f->linesize[i] = line;
        f->base[i] = base;
        f->data[i] = base + line * edge + edge;
        base += line * (i ? g_dummyRows / 2 : g_dummyRows) + NBUF * 16;
    }
    f->base[3] = (uint8_t *)&g_dummyUsed[id];
    f->extended_data = f->data;
    f->type = FF_BUFFER_TYPE_USER;
    for (int k = 0; k < GJ_MAXSETS; k++) {          /* the visible size is known from here on */
        g_pics[k].width = c->width;
        g_pics[k].height = c->height;
    }
    return 0;
}

static void release_buffer(AVCodecContext *c, AVFrame *f)
{
    if (f->type != FF_BUFFER_TYPE_USER) {
        avcodec_default_release_buffer(c, f);
        return;
    }
    InterlockedExchange((volatile LONG *)f->base[3], 0);
    memset(f->data, 0, sizeof(f->data));
}

static void close_gpu(void)
{
    if (!g_open)
        return;
    gpu_deblock_sync();
    ff_h264_gpujob_begin = NULL;
    ff_h264_gpujob_end = NULL;
    ff_h264_slice_contexts = 0;
    memset(ff_h264_gpujob_frames, 0, sizeof(ff_h264_gpujob_frames));
    gpu_deblock_set_early(false);
    gpu_idct_close();
    gpu_deblock_close();
    if (g_ctx)
        g_ctx->skip_loop_filter = ff_h264_gpujob_skip_loop_filter;
    ff_h264_gpujob_skip_loop_filter = AVDISCARD_DEFAULT;
    free(g_jobs);
    g_jobs = NULL;
    _aligned_free(g_dummy);
    g_dummy = NULL;
    g_open = false;
    g_ctx = NULL;
}

static bool open_gpu(AVCodecContext *c)
{
    int self;
    AVCodecContext *u = ff_thread_user(c, &self);
    const int njobs = self < 0 ? 2 : u->thread_count + 2;
    if (!g_dev || c->coded_width <= 0 || c->coded_height <= 0 || (g_open && g_ctx != u) || njobs > GJ_MAXJOBS)
        return false;
    for (int k = 0; self >= 0 && g_open && k < g_njobs; k++)     /* a new size: the frame threads finish their parse */
        while (k != g_threadJob[self] && g_pending[k] && g_jobs[k].parsing)
            Sleep(1);
    close_gpu();                            /* a new size on the same decoder */
    c->skip_loop_filter = u->skip_loop_filter;
    unsigned rb = 0;
    const void *res = NULL;
    g_jobs = (GpuJob *)calloc(njobs, sizeof(GpuJob));
    if (!g_jobs || !alloc_dummy(c->coded_width, c->coded_height) || !gpu_deblock_open(c->coded_width, c->coded_height, true, g_jobs, njobs) ||
        !gpu_idct_open(c->coded_width, c->coded_height, g_jobs, njobs) || !(res = gpu_idct_residual(&rb))) {
        gpu_idct_close();
        gpu_deblock_close();
        free(g_jobs);
        g_jobs = NULL;
        _aligned_free(g_dummy);
        g_dummy = NULL;
        return false;
    }
    g_njobs = njobs;
    g_cur = 0;
    memset(g_pending, 0, sizeof(g_pending));
    for (int k = 0; k < GJ_MAXSETS; k++) {
        void *tex[3];
        ff_h264_gpujob_frames[k] = NULL;
        if (!gpu_deblock_planes(k, g_pics[k].data, g_pics[k].pitch, tex))
            continue;
        for (int i = 0; i < 3; i++)
            g_pics[k].tex[i] = (D3DTexture *)tex[i];
        ff_h264_gpujob_frames[k] = &g_pics[k];
    }
    ff_h264_slice_contexts = 16;            /* all slices of a picture in one dispatch (parse only) */
    ff_h264_gpujob_skip_loop_filter = u->skip_loop_filter;  /* the app's, for the GPU edges */
    c->skip_loop_filter = u->skip_loop_filter = AVDISCARD_ALL;  /* the GPU computes the edges from the parsed macroblocks */
    c->release_buffer = u->release_buffer = release_buffer;
    c->get_buffer = u->get_buffer = get_buffer;     /* the frame threads take both from the application's context */
    gpu_deblock_set_residual(res, rb);
    gpu_deblock_set_full(true);
    gpu_deblock_set_early(self < 0);        /* each slice's IDCT and MC start when the slice is parsed */
    ff_h264_gpujob_begin = begin_picture;
    ff_h264_gpujob_end = end_picture;
    ff_h264_gpujob_parsed = picture_parsed;
    g_open = true;
    g_ctx = u;                              /* FFmpeg calls begin_picture now: the parse is already under way */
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
    if (!*c)
        return;
    avcodec_close(*c);                      /* its threads may still write the jobs */
    if (*c == g_ctx)
        close_gpu();
    av_free(*c);
    *c = NULL;
}
