/* H.264 deblocking on the GPU for the FFmpeg path (gpu_deblock.cpp). FFmpeg decodes the slices in parallel with
 * its loop filter only recording the edges; gpu_deblock_frame() then filters the picture on the GPU, bit-exact,
 * and writes it back into FFmpeg's planes before the next picture uses it as a reference. */
#ifndef GPU_DEBLOCK_H
#define GPU_DEBLOCK_H
#include <stdint.h>

struct GpuJob;                      /* libavcodec/h264_gpujob.h */

struct gpu_deblock_times {
    double jobs_ms, copy_in_ms, gpu_ms, copy_out_ms;
    int steps, luma_jobs, chroma_jobs;
    double stage_ms[4];             /* test bit 1: edges, tile, steps, detile on the GPU (fence wait after each) */
    int mc_jobs;                    /* GPU motion compensation: luma 4x4 jobs */
    int mc_wrong, mc_first;         /* test bit 2: tile bytes the MC wrote differently from FFmpeg; first macroblock */
    double mc_ms;                   /* test bit 2: MC and intra passes with the fence wait */
    double in_ms, recjobs_ms;       /* test bit 1: intra pass; CPU time building the MC and intra job lists */
    double mcjobs_ms;               /* of that, the MC job list */
    int in_jobs, in_levels, in_bad; /* GPU intra: jobs, levels (export steps), unsupported macroblocks */
};

/* Test only: 1 = time each GPU stage (fence wait after each), 2 = check the GPU motion compensation, 4 = wait
 * for the GPU after each picture (total time). */
extern int gpu_deblock_test;

/* Allocates for one picture size (up to 1920x1088) and makes FFmpeg record instead of filter. */
/* gpu_edges: FFmpeg neither filters nor records (skip_loop_filter); it fills a GpuJobMb per macroblock and the GPU computes the edges from them. */
/* jobs: njobs zeroed jobs, one per picture in the CPU's or the GPU's hands; their memory is allocated here. */
bool gpu_deblock_open(int width, int height, bool gpu_edges, GpuJob *jobs, int njobs);
/* Test only: the GPU edge pass vs the recorded edge tables; returns the macroblocks that differ. */
int gpu_deblock_check_edges(char *msg, size_t max, double *gpu_ms);
/* FFmpeg filters on the CPU again. */
void gpu_deblock_close(void);
/* Deblocks the picture FFmpeg decoded last, in place, once. Takes the device with gfx_begin(). False when no
 * new picture was decoded since the last call. */
bool gpu_deblock_frame(struct gpu_deblock_times *t);
/* Hash of the recorded edges (test only). */
uint32_t gpu_deblock_hash(void);
int gpu_deblock_mb_hashes(uint32_t *out, int max);
size_t gpu_deblock_copy_tables(void *dst, size_t max);
/* GPU motion compensation and intra prediction in the gpu_edges mode (test so far): mem = the GPU IDCT's residual (gpu_idct.h), whose
 * pass must have run for the picture before gpu_deblock_frame; NULL = off. Call after gpu_deblock_open. */
void gpu_deblock_set_residual(const void *mem, unsigned bytes);
/* Full GPU decoding: FFmpeg only parses; no pixels are copied in or out, MC and intra build
 * every macroblock (needs the residual set). */
void gpu_deblock_set_full(bool full);
/* Early mode (full decoding; else the slice hook only builds the lists): each slice's IDCT and MC run on the GPU when the slice is parsed (the slice hook);
 * gpu_deblock_frame then runs the edges, the intra blocks and the deblocking. */
void gpu_deblock_set_early(bool early);
/* Early mode: waits until the feeder thread has sent every parsed slice to the GPU (call before gpu_idct_begin and
 * gpu_idct_run). */
void gpu_deblock_sync(void);
/* Plane set `set` in GPU memory (linear) and LIN_L8 texture headers over it (D3DTexture *). False when closed. */
bool gpu_deblock_planes(int set, uint8_t *planes[3], int pitch[3], void *tex[3]);
/* Drops the CPU's cached lines of plane set `set` before the CPU reads it. */
void gpu_deblock_invalidate_planes(int set);
/* Before the parse writes job k: waits if the GPU still reads it, sets its keep mask. */
void gpu_deblock_begin(int k);
/* Frame threads, after the parse of job k: finishes its lists (on the thread that parsed). */
void gpu_deblock_parsed(int k);
/* Job k is the one the passes build next. */
void gpu_deblock_select(int k);
/* Until the last picture's GPU work is done (before CPU reads). */
void gpu_deblock_wait(void);
/* Parse-only mode: the plane set of the picture to show (FFmpeg's output order, GpuJob.out_set). */
void gpu_deblock_show(int set);
/* The app holds (delta 1) or releases (-1) plane set `set`: a held set is not reused. -1 when 4 sets are already
 * held or the set is not held. */
int gpu_deblock_hold(int set, int delta);
/* Takes back the last picture (bad: not shown, not a reference); the one before is shown again. */
void gpu_deblock_drop_last(void);
/* Forgets what was recorded (after a decode error). */
void gpu_deblock_discard(void);

#endif
