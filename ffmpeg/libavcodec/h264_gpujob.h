/* What FFmpeg's H.264 parse hands to the GPU decoder (AV_PIX_FMT_X360, x360hw.cpp): one GpuJob per picture. */
#ifndef AVCODEC_H264_GPUJOB_H
#define AVCODEC_H264_GPUJOB_H
#include "libavcodec/avcodec.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One per macroblock: what deblocking, motion compensation and intra prediction need. */
typedef struct GpuJobMb {
    uint8_t  intra, t8, qp, qpc[2];
    uint8_t  filter;                 /* h->deblocking_filter: 0 off, 1 on, 2 not across slice edges */
    uint8_t  alpha_off, beta_off;    /* slice_alpha_c0_offset / slice_beta_offset (52 + 2 x offset) */
    uint16_t nnz;                    /* bit y * 4 + x: luma 4x4 block (x, y) has coefficients */
    uint16_t slice;
    uint16_t pad[2];                 /* coded blocks: bit b of pad[0] luma block b (FFmpeg's order), bit k of pad[1]
                                      * chroma block 16 + k. 80 bytes, motion vectors at 16 */
    int16_t  mv[16][2];              /* quarter pel per luma 4x4 block, raster order. Intra: bytes 0 kind (1 I16x16,
                                      * 2 I8x8, 3 I4x4, 4 PCM), 1 16x16 mode, 2 chroma mode, 3-6 8x8 modes, 8-9
                                      * topleft_samples_available, 10-11 topright_samples_available, rest 0 */
} GpuJobMb;

/* Coefficient lists for the GPU IDCT: every 4x4 / 8x8 block with a non-zero coefficient after the luma and chroma DC
 * transforms. 4x4 record: 24 int16 = macroblock, block (0-15 luma in FFmpeg's order, 16-19 Cb, 20-23 Cr), 6 zero,
 * 16 coefficients. 8x8 record: 72 int16 = macroblock, block (0-3), 6 zero, 64 coefficients. Coefficients in FFmpeg's
 * block order (dequantized). Filled by the slice threads: each slice context takes chunks of GJ_CHUNK4 / GJ_CHUNK8
 * records (cache-line aligned, zeroed with dcbz instead of read from memory); the owner fills the unused rest of each
 * chunk with records for the spare macroblock after the last. */
#define GJ_CHUNK4 64
#define GJ_CHUNK8 16
#define GJ_CTX    32
typedef struct GpuCoefLists {
    int16_t *b4, *b8;
    int cap4, cap8;
    volatile long n4, n8;            /* records reserved (chunks); a count beyond the cap means an overflow */
    struct { long cur4, end4, cur8, end8, pad[28]; } ctx[GJ_CTX];  /* per slice context, own cache line: next
                                                                     * record and chunk end */
    uint8_t *own4, *own8;            /* per chunk, the context that took it + 1 (the caller zeroes them) */
    int nown4, nown8;
} GpuCoefLists;

/* Per slice: the plane set and the explicit weights of every reference. */
typedef struct GpuSliceRefs {
    int8_t  set[2][32];
    int16_t lw[2][32][2];               /* luma weight, offset */
    int16_t cw[2][32][2][2];            /* chroma [plane] weight, offset */
    uint8_t ldenom, cdenom, weight, wchroma;    /* log2 denominators, use_weight, use_weight_chroma */
    uint8_t paff, fpar[2][32];          /* a field picture: the parity of each reference field (1 bottom) */
} GpuSliceRefs;

/* GpuJob.bad: stream features the GPU decoder cannot build (GJ_UNSUPPORTED: switch to FFmpeg's software decoder) and
 * a reference without a plane set (GJ_REF_NOT_PREV: wait for an IDR). */
#define GJ_B_SLICE       1
#define GJ_FIELD         4
#define GJ_FORMAT        8
#define GJ_UNSUPPORTED 255
#define GJ_REF_NOT_PREV 256

/* Used in turn: two; with frame threads two more than threads, for the pictures the GPU still builds. The memory belongs to the GPU decoder. */
typedef struct GpuJob {
    GpuJobMb *mbs;                      /* GPU memory, as refs and bmask */
    uint8_t *refs;                      /* per macroblock and 8x8 quadrant: the reference's plane set, 255 intra */
    uint8_t *bmask;                     /* pictures with B slices: the motion part of every deblocking strength, 4
                                         * bytes per macroblock: byte dir * 2 + pair, bit row_or_column * 4 + edge */
    GpuCoefLists *coefs;
    uint8_t *refidx, *refidx1;          /* per quadrant: list 0 / list 1 reference index */
    int16_t *mv1;                       /* list 1 motion vectors, 16 x 2 per macroblock, raster order */
    uint8_t *field;                     /* 1 per field macroblock */
    int sets;                           /* plane sets; ff_h264_frame_start gives each picture one that no reference */
    unsigned keep;                      /* picture and no bit of keep uses */
    int cur_set, out_set;               /* the picture's; the one of the picture FFmpeg outputs with it (-1: none) */
    int has_b, deblock, mbaff;          /* has B slices; a slice has GPU edges; MBAFF or field pictures */
    int pictures;                       /* pictures started in this access unit */
    volatile long bad, parsing;         /* GJ_*; a frame thread is still writing the job */
    GpuSliceRefs slices[256];           /* slice_num & 255 */
    int16_t implicit[64][32][32];       /* implicit weights, slice_num & 63: [ref0][ref1] */
    int16_t implicitf[64][2][32][32];   /* field macroblocks: [parity][ref0][ref1] */
} GpuJob;

#define GJ_MAXJOBS 8
#define GJ_MAXSETS (24 + GJ_MAXJOBS - 3)    /* 16 references, 8 the app holds, 1 per picture parsed ahead; at most 32 */

/* Before the parse of an access unit (on the decoding thread; frame threads: in the setup phase): the picture's job,
 * NULL for software decoding. After it: queues the GPU passes, in decoding order, on the thread that called
 * avcodec_decode_video2. Both NULL while no GPU decoder is open. */
extern GpuJob *(*ff_h264_gpujob_begin)(AVCodecContext *avctx);
extern int (*ff_h264_gpujob_end)(AVCodecContext *avctx, const AVFrame *f, int ret, int *got_frame);
extern void (*ff_h264_gpujob_parsed)(GpuJob *job);   /* frame threads: the parse of a picture is done, on its thread */
extern void *ff_h264_gpujob_frames[GJ_MAXSETS];     /* AVFrame.data[3] per plane set */
/* If set: called by the slice thread when a slice is parsed (context, first macroblock, macroblocks). */
extern void (*ff_h264_gpujob_slice_hook)(GpuJob *job, int ctx, int first_mb, int mbs);
/* The app's skip_loop_filter (the GPU decoder sets AVCodecContext.skip_loop_filter to AVDISCARD_ALL for the parse). */
extern enum AVDiscard ff_h264_gpujob_skip_loop_filter;
extern int ff_h264_gpujob_interlaced;
/* Tables for the GPU edge pass: per index 52..103 (alpha, tc0 of bS 1, 2, 3), then per index (beta, 0, 0, 0). */
void ff_h264_gpujob_tables(float out[104][4]);
/* The application's context and the frame thread's number (-1: no frame threads) of a decoding thread's context. */
AVCodecContext *ff_thread_user(AVCodecContext *avctx, int *index);

#ifdef __cplusplus
}
#endif
#endif
