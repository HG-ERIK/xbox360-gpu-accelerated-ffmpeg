/* H.264 deblocking on the GPU (vertex shaders with memexport): the picture is in macroblock tiles stored wave by wave, every
 * wave of macroblocks (x + y) is filtered in a vertical-edge step and a horizontal-edge step, and the tiles are
 * copied back. Only macroblocks with a filtered edge get a job. Bit-exact with FFmpeg's C loop filter. */
#include "x360hw_internal.h"
#include "gpu_deblock.h"
#include "gpu_idct.h"
#include <d3dx9shader.h>
#include <xgraphics.h>
#include <d3d9gpu.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>

#include "shaders/db_luma_v.h"
#include "shaders/dec_mc_luma0_f.h"
#include "shaders/dec_mc_luma1_f.h"
#include "shaders/dec_mc_luma2_f.h"
#include "shaders/dec_mc_luma3_f.h"
#include "shaders/dec_mc_luma4_f.h"
#include "shaders/dec_mc_luma5_f.h"
#include "shaders/dec_mc_chroma_f.h"
#include "shaders/dec_mc_lumae0_f.h"
#include "shaders/dec_mc_lumae1_f.h"
#include "shaders/dec_mc_lumae2_f.h"
#include "shaders/dec_mc_lumae3_f.h"
#include "shaders/dec_mc_lumae4_f.h"
#include "shaders/dec_mc_lumae5_f.h"
#include "shaders/dec_mc_chromas_f.h"
#include "shaders/dec_mcbi_luma0_f.h"
#include "shaders/dec_mcbi_luma1_f.h"
#include "shaders/dec_mcbi_luma2_f.h"
#include "shaders/dec_mcbi_luma3_f.h"
#include "shaders/dec_mcbi_luma4_f.h"
#include "shaders/dec_mcbi_luma5_f.h"
#include "shaders/dec_mcbi_chroma_f.h"
#include "shaders/dec_mcbi_lumae0_f.h"
#include "shaders/dec_mcbi_lumae1_f.h"
#include "shaders/dec_mcbi_lumae2_f.h"
#include "shaders/dec_mcbi_lumae3_f.h"
#include "shaders/dec_mcbi_lumae4_f.h"
#include "shaders/dec_mcbi_lumae5_f.h"
#include "shaders/dec_mcbi_chromas_f.h"
#include "shaders/dec_i16_m0_f.h"
#include "shaders/dec_i16_m1_f.h"
#include "shaders/dec_i16_m2_f.h"
#include "shaders/dec_i16_m3_f.h"
#include "shaders/dec_i16_m4_f.h"
#include "shaders/dec_i16_m5_f.h"
#include "shaders/dec_i16_m6_f.h"
#include "shaders/dec_i8_m0_f.h"
#include "shaders/dec_i8_m1_f.h"
#include "shaders/dec_i8_m2_f.h"
#include "shaders/dec_i8_m3_f.h"
#include "shaders/dec_i8_m4_f.h"
#include "shaders/dec_i8_m5_f.h"
#include "shaders/dec_i8_m6_f.h"
#include "shaders/dec_i8_m7_f.h"
#include "shaders/dec_i8_m8_f.h"
#include "shaders/dec_i8_m9_f.h"
#include "shaders/dec_i8_m10_f.h"
#include "shaders/dec_i8_m11_f.h"
#include "shaders/dec_c8_m0_f.h"
#include "shaders/dec_c8_m1_f.h"
#include "shaders/dec_c8_m2_f.h"
#include "shaders/dec_c8_m3_f.h"
#include "shaders/dec_c8_m4_f.h"
#include "shaders/dec_c8_m5_f.h"
#include "shaders/dec_c8_m6_f.h"
#include "shaders/dec_i4_m0_f.h"
#include "shaders/dec_i4_m1_f.h"
#include "shaders/dec_i4_m2_f.h"
#include "shaders/dec_i4_m3_f.h"
#include "shaders/dec_i4_m4_f.h"
#include "shaders/dec_i4_m5_f.h"
#include "shaders/dec_i4_m6_f.h"
#include "shaders/dec_i4_m7_f.h"
#include "shaders/dec_i4_m8_f.h"
#include "shaders/dec_i4_m9_f.h"
#include "shaders/dec_i4_m10_f.h"
#include "shaders/dec_i4_m11_f.h"
#include "shaders/db_luma_h.h"
#include "shaders/db_luma_vs.h"
#include "shaders/db_luma_hs.h"
#include "shaders/db_chroma_v.h"
#include "shaders/db_chroma_h.h"
#include "shaders/gd_tile_luma.h"
#include "shaders/gd_detile_luma.h"
#include "shaders/gd_tile_chroma.h"
#include "shaders/gd_detile_chroma.h"
#include "shaders/db_edges_v.h"
#include "shaders/db_edges_h.h"
#include "shaders/db_luma_vr.h"
#include "shaders/db_luma_hm.h"
#include "shaders/db_chroma_vr.h"
#include "shaders/db_mbaff_lv.h"
#include "shaders/db_mbaff_cv.h"
#include "shaders/db_mbaff_lh.h"
#include "shaders/db_mbaff_ch.h"
#include "shaders/db_chroma_hm.h"
#include "shaders/dec_mc_luma0.h"
#include "shaders/dec_mc_luma1.h"
#include "shaders/dec_mc_luma2.h"
#include "shaders/dec_mc_luma3.h"
#include "shaders/dec_mc_luma4.h"
#include "shaders/dec_mc_luma5.h"
#include "shaders/dec_mc_chroma.h"
#include "shaders/dec_mc_lumae0.h"
#include "shaders/dec_mc_lumae1.h"
#include "shaders/dec_mc_lumae2.h"
#include "shaders/dec_mc_lumae3.h"
#include "shaders/dec_mc_lumae4.h"
#include "shaders/dec_mc_lumae5.h"
#include "shaders/dec_mc_chromas.h"
#include "shaders/dec_mcbi_luma0.h"
#include "shaders/dec_mcbi_luma1.h"
#include "shaders/dec_mcbi_luma2.h"
#include "shaders/dec_mcbi_luma3.h"
#include "shaders/dec_mcbi_luma4.h"
#include "shaders/dec_mcbi_luma5.h"
#include "shaders/dec_mcbi_chroma.h"
#include "shaders/dec_mcbi_lumae0.h"
#include "shaders/dec_mcbi_lumae1.h"
#include "shaders/dec_mcbi_lumae2.h"
#include "shaders/dec_mcbi_lumae3.h"
#include "shaders/dec_mcbi_lumae4.h"
#include "shaders/dec_mcbi_lumae5.h"
#include "shaders/dec_mcbi_chromas.h"
#include "shaders/dec_i16_m0.h"
#include "shaders/dec_i16_m1.h"
#include "shaders/dec_i16_m2.h"
#include "shaders/dec_i16_m3.h"
#include "shaders/dec_i16_m4.h"
#include "shaders/dec_i16_m5.h"
#include "shaders/dec_i16_m6.h"
#include "shaders/dec_i8_m0.h"
#include "shaders/dec_i8_m1.h"
#include "shaders/dec_i8_m2.h"
#include "shaders/dec_i8_m3.h"
#include "shaders/dec_i8_m4.h"
#include "shaders/dec_i8_m5.h"
#include "shaders/dec_i8_m6.h"
#include "shaders/dec_i8_m7.h"
#include "shaders/dec_i8_m8.h"
#include "shaders/dec_i8_m9.h"
#include "shaders/dec_i8_m10.h"
#include "shaders/dec_i8_m11.h"
#include "shaders/dec_i4_m0.h"
#include "shaders/dec_i4_m1.h"
#include "shaders/dec_i4_m2.h"
#include "shaders/dec_i4_m3.h"
#include "shaders/dec_i4_m4.h"
#include "shaders/dec_i4_m5.h"
#include "shaders/dec_i4_m6.h"
#include "shaders/dec_i4_m7.h"
#include "shaders/dec_i4_m8.h"
#include "shaders/dec_i4_m9.h"
#include "shaders/dec_i4_m10.h"
#include "shaders/dec_i4_m11.h"
#include "shaders/dec_c8_m0.h"
#include "shaders/dec_c8_m1.h"
#include "shaders/dec_c8_m2.h"
#include "shaders/dec_c8_m3.h"
#include "shaders/dec_c8_m4.h"
#include "shaders/dec_c8_m5.h"
#include "shaders/dec_c8_m6.h"

extern "C" {
#include "libavcodec/h264_gpujob.h"
extern void (*ff_h264_deblock_hook)(int kind, const uint8_t *pix, int alpha, int beta, const int8_t *tc);
extern void (*ff_h264_deblock_mbaff)(int kind, const uint8_t *pix, int stride, int alpha, int beta, const int8_t *tc);
extern uint8_t *ff_h264_deblock_plane[3];
extern int ff_h264_deblock_linesize[2];
extern BOOL D3D__NoExtraVerticesInEndExport;
}

static GpuJob *g_job;               /* the picture the passes build (gpu_deblock_select) */

namespace {

/* Luma: alpha, beta, tc per edge (tc: 0 = off, tc0 + 1, 255 = strong). Chroma: a = alpha of edge 0, 1, beta of
 * edge 0, 1; b = tc per lane of edge 0, t = of edge 1 (0 = off, 255 = strong). */
struct Job { BYTE a[4], b[4], t[4], x, y, part, pad; };

const int ROWS = 90;                /* the shaders' tile layout: macroblock (x, y) is tile (x + y) * 90 + y */
int g_mbw, g_mbh, g_mbs, g_w, g_h, g_steps, g_stepJobs;
int g_lumaBase, g_cplane, g_chromaBase, g_ljob, g_cjob, g_plane, g_pitchY, g_pitchC, g_planeU, g_planeV;
int g_planeC, g_planeIn, g_planeInU, g_planeInV;   /* planes: out set (detile, next picture's reference), in set (copy in) */
DWORD g_size;
BYTE *g_mem;
Job *g_lj, *g_cj;                   /* [direction][macroblock][part], filled by the hook */
BYTE *g_touched;                    /* [macroblock]: the hook wrote a job of it */
int *g_count;                       /* [3][steps]: luma, chroma, luma with a strong edge 0 */
IDirect3DVertexBuffer9 g_vb;
IDirect3DVertexDeclaration9 *g_decl;
IDirect3DPixelShader9 *g_ps;
IDirect3DVertexShader9 *g_vs[16];
IDirect3DVertexShader9 *g_mbVs[4];  /* MBAFF deblocking: luma, chroma vertical (per row); luma, chroma horizontal */
/* GPU edges: the edge pass reads FFmpeg's GpuJobMb records (g_rec) and writes every step's jobs in fixed slots
 * (macroblock row * 4 + part): luma (normal and strong in one list), chroma. The step shaders (db_*m) take a
 * job's position from its slot, so the pixel fetches do not wait for the job fetch. */
bool g_gpuEdges;
/* GPU motion compensation (gpu_deblock_set_residual): P blocks are predicted from the out planes of the previous
 * picture (L8 textures), the residual of the GPU IDCT added, and written into the tiles over the copied-in pixels. */
int g_mcl, g_mcc;                   /* job lists: luma 4x4 (16 bytes, by fraction class), chroma quadrants (32 bytes) */
const int MAXSETS = GJ_MAXSETS;     /* output plane sets */
int g_maxHeld;                       /* pictures the app may hold: 4, with frame threads 8 (a player decodes ahead) */
int g_held[MAXSETS];                /* the app's holds per set (gpu_deblock_hold) */
unsigned g_heldMask;
const int MAXREF = 64;               /* MC reference slots: 0-31 frames; MBAFF field macroblocks 32 + 2 x frame + parity */
const int NK = 13;                  /* per reference slot: fraction class 0-5; sub-8x8 quadrants: 6 chroma, 7-12 luma */
const int K1 = MAXREF * NK;         /* MC job groups: reference slot * NK + class, per kind: */
const int MCK = 4 * K1 + 1;         /* list 0, list 1, bi first pass (list 0), bi second pass (list 1); [MCK - 1] */
int g_bmask;                        /* 4 bytes per macroblock after the reference sets: B strengths (bmasks) */
bool g_useMask;                     /* this picture's edges take the motion strengths from g_bmask */
IDirect3DVertexDeclaration9 *g_biDecl;
IDirect3DVertexShader9 *g_biVs[14], *g_biVsF[14];      /* F: the MBAFF variants (field macroblocks) */
int g_refs;                         /* 4 bytes per macroblock after the records: each quadrant's reference set */
const void *g_resMem;
bool g_full;                        /* parse-only FFmpeg: no copy in or out, the GPU builds every macroblock */
DWORD g_resBytes;
IDirect3DVertexBuffer9 g_resVb;
IDirect3DVertexDeclaration9 *g_mcDecl;
IDirect3DVertexShader9 *g_mcVs[14], *g_mcVsF[14];  /* luma classes 0-5, chroma, sub-8x8 chroma, luma classes */
/* Output plane sets (detile target, read by later pictures' MC and by the display). Parse-only mode: FFmpeg gives
 * each picture a set no reference uses (GpuJob.cur_set); else three in turn, the previous one the reference.
 * g_last: the newest finished picture (shown), g_prev: the one before. */
int g_set[MAXSETS], g_nsets, g_setSize, g_cur, g_last = -1, g_prev = -1;
IDirect3DTexture9 g_setTex[MAXSETS][3];
BYTE *g_snap;                       /* test bit 2: tiles after the copy in (= FFmpeg's unfiltered picture) */
/* GPU intra prediction: every intra block gets a level (1 + the highest level of the intra blocks it reads in its
 * slice; inter blocks are 0) and level k runs as one export step. Shaders: 0-6 I16x16 4x4 blocks by mode, 7-18
 * I8x8 blocks by mode, 19-25 chroma 8x8 blocks by mode, 26-37 I4x4 4x4 blocks by mode (FFmpeg's mode numbers). */
const int IN_SHADERS = 38;
int g_inj;                          /* job list (16 bytes per job, sorted by level and shader) */
struct InJob { int key; short j[4]; };
/* What the CPU builds from one GpuJob's records: the MC and intra job lists, a range of macroblocks per slice. */
const int MAXRANGES = 256;
struct Build {
    GpuJob *job;
    short *mcl, *mcc, *inj;             /* the lists in GPU memory (g_mcl, g_mcc, g_inj) */
    short *key;                         /* [macroblock][quadrant][2]: MC job groups */
    int *cell;                          /* intra levels: luma 4x4 cells [mbh * 4][mbw * 4], then chroma per macroblock */
    InJob *inTmp;                       /* 18 per macroblock, unsorted */
    short *mbLevel;                     /* per macroblock: its last intra level (0: inter) */
    int *inCount, inCountSize;          /* [level][shader] */
    int inLevels;
    int inNeed[256 + 90];               /* per deblock wave w: the last intra level in macroblocks with x + y <= w + 2 */
    int range[MAXRANGES][4];            /* first macroblock, macroblocks, intra jobs, their last level */
    int *mc[MAXRANGES];                 /* frame threads: McJobsRange's cnt and fst of each range */
    volatile long nRanges, bad, mcBad;  /* unsupported macroblocks; of them sub-8x8 motion */
    bool parsed;                        /* gpu_deblock_parsed built everything */
    int inJobs;
} g_build[GJ_MAXJOBS], *g_b;            /* g_b: g_job's */
int *g_rowL, *g_rowC;               /* MBAFF intra levels per picture row (IntraRange) */
IDirect3DVertexDeclaration9 *g_inDecl;
IDirect3DVertexShader9 *g_inVs[IN_SHADERS], *g_inVsF[IN_SHADERS];
}
int gpu_deblock_test;
namespace {
int g_rec;
/* The CPU-written GPU inputs exist several times: the CPU writes one while the GPU still
 * reads those of the pictures before (a job's records and lists: g_rec .. g_inEnd). */
GpuJob *g_jobs;
int g_njobs, g_rec0, g_refs0, g_bmask0, g_mcl0, g_mcc0, g_inj0, g_recOff[GJ_MAXJOBS];
DWORD g_recFence[GJ_MAXJOBS], g_lastFence;
float g_tables[104][4];
GPU_MEMEXPORT_STREAM_CONSTANT g_sc;
/* The plane sets live in their own memory (g_pmem; offsets g_set, g_plane... count from it): an export reaches 32 MB,
 * so each set has its own export stream (the copy from the tiles to the planes writes there). */
BYTE *g_pmem;
GPU_MEMEXPORT_STREAM_CONSTANT g_scSet[MAXSETS];
int g_inEnd;                        /* end of the CPU-written inputs in g_mem (the second input set follows) */
LARGE_INTEGER g_freq;

double Ms(LARGE_INTEGER a, LARGE_INTEGER b) { return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)g_freq.QuadPart; }
LARGE_INTEGER Now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t; }

void FlushLines(const void *p, size_t n)        /* CPU writes -> memory, before the GPU reads (then __sync) */
{
    const BYTE *b = (const BYTE *)((size_t)p & ~(size_t)127), *e = (const BYTE *)p + n;
    for (; b < e; b += 128) __dcbst(0, b);
}

void Flush(const void *p, size_t n)
{
    FlushLines(p, n);
    __sync();
}

void Invalidate(const void *p, size_t n)        /* drop CPU cache lines before reading what the GPU wrote */
{
    const BYTE *b = (const BYTE *)((size_t)p & ~(size_t)127), *e = (const BYTE *)p + n;
    for (; b < e; b += 128) __dcbf(0, b);
    __sync();
}

void Hook(int kind, const uint8_t *pix, int alpha, int beta, const int8_t *tc)
{
    if (kind < 0) {                             /* forget a macroblock (recorded again) */
        int ls = ff_h264_deblock_linesize[0], off = (int)(pix - ff_h264_deblock_plane[0]), y = off / ls, x = off - y * ls;
        int mb = (y >> 4) * g_mbw + (x >> 4);
        for (int d = 0; d < 2; d++) {
            memset(&g_lj[(d * g_mbs + mb) * 4], 0, 4 * sizeof(Job));
            memset(&g_cj[(d * g_mbs + mb) * 4], 0, 4 * sizeof(Job));
        }
        return;
    }
    if (kind < 2) {
        int ls = ff_h264_deblock_linesize[0], off = (int)(pix - ff_h264_deblock_plane[0]), y = off / ls, x = off - y * ls;
        int ed = ((kind ? y : x) & 15) >> 2;
        g_touched[(y >> 4) * g_mbw + (x >> 4)] = 1;
        Job *j = &g_lj[(kind * g_mbs + (y >> 4) * g_mbw + (x >> 4)) * 4];
        for (int p = 0; p < 4; p++) {
            j[p].a[ed] = (BYTE)alpha;
            j[p].b[ed] = (BYTE)beta;
            j[p].t[ed] = tc ? (BYTE)(tc[p] + 1) : 255;
        }
        return;
    }
    int ls = ff_h264_deblock_linesize[1], plane = 1, off = (int)(pix - ff_h264_deblock_plane[1]);
    if (off < 0 || off >= ls * g_mbh * 8) {
        plane = 2;
        off = (int)(pix - ff_h264_deblock_plane[2]);
    }
    int y = off / ls, x = off - y * ls, dir = kind - 2, ed = ((dir ? y : x) & 7) >> 2;
    g_touched[(y >> 3) * g_mbw + (x >> 3)] = 1;
    Job *j = &g_cj[(dir * g_mbs + (y >> 3) * g_mbw + (x >> 3)) * 4 + (plane - 1) * 2];
    for (int sub = 0; sub < 2; sub++) {
        j[sub].a[ed] = (BYTE)alpha;
        j[sub].a[2 + ed] = (BYTE)beta;
        BYTE *t = ed ? j[sub].t : j[sub].b;
        for (int lane = 0; lane < 4; lane++) {
            int v = tc ? tc[2 * sub + lane / 2] : 255;
            t[lane] = (BYTE)(v > 0 ? v : 0);
        }
    }
}

/* Recorded edges -> jobs in each step's slots (and the hook's tables cleared for the next picture). */
void BuildJobs(int *lumaJobs, int *chromaJobs)
{
    memset(g_count, 0, 3 * g_steps * sizeof(int));
    *lumaJobs = *chromaJobs = 0;
    for (int c = 0; c < 2; c++) {
        Job *table = c ? g_cj : g_lj;
        BYTE *dst = g_mem + (c ? g_cjob : g_ljob) * 4;
        for (int dir = 0; dir < 2; dir++)
            for (int mb = 0; mb < g_mbs; mb++) {
                if (!g_touched[mb])
                    continue;
                Job *j = &table[(dir * g_mbs + mb) * 4];
                int mx = mb % g_mbw, my = mb / g_mbw, step = (mx + my) * 2 + dir;
                for (int p = 0; p < 4; p++, j++) {
                    DWORD active = c ? (*(DWORD *)j->b | *(DWORD *)j->t) : *(DWORD *)j->t;
                    if (!active)
                        continue;
                    j->x = (BYTE)mx;
                    j->y = (BYTE)my;
                    j->part = (BYTE)p;
                    int slot = !c && j->t[0] == 255 ? g_stepJobs - ++g_count[2 * g_steps + step] : g_count[c * g_steps + step]++;
                    memcpy(dst + (step * g_stepJobs + slot) * 16, j, sizeof(Job));
                    memset(j, 0, sizeof(Job));
                    ++*(c ? chromaJobs : lumaJobs);
                }
            }
        for (int s = 0; s < g_steps; s++) {
            BYTE *range = dst + s * g_stepJobs * 16;
            FlushLines(range, g_count[c * g_steps + s] * 16);
            if (!c && g_count[2 * g_steps + s])
                FlushLines(range + (g_stepJobs - g_count[2 * g_steps + s]) * 16, g_count[2 * g_steps + s] * 16);
        }
    }
    __sync();
    memset(g_touched, 0, g_mbs);
}

/* MBAFF deblocking. FFmpeg's loop filter records every edge it would filter (ff_h264_deblock_mbaff, with the row
 * stride); the GPU filters them after the intra levels (MbaffSteps), per macroblock pair wave: all vertical edges,
 * then the top macroblock's horizontal edges, then the bottom one's. A field macroblock's horizontal edges are those
 * of 16 (chroma 8) rows of its parity; a frame macroblock under a field pair has its top edge twice, once per parity
 * (slots 4, 5). t: 0 not filtered, 255 strong, luma tc + 1, chroma tc. */
struct MbE { BYTE a, b, t[4]; };
MbE *g_mvl, *g_mvc, *g_mhl, *g_mhc;  /* vertical: per row and edge; horizontal: per macroblock and edge */
bool g_mbaffDb;                     /* this picture's edges were recorded */
/* GPU jobs (16 bytes, position3 = x, z, Y low, Y high), per pair wave and kind: 0 / 1 luma / chroma vertical rows,
 * 2 / 3 the twice filtered top edge, 4 / 5 the top macroblock's horizontal edges, 6 / 7 the bottom one's. */
struct MJ { BYTE a[4], b[4], t[4], x, z, ylo, yhi; };
BYTE *g_mbJob;
IDirect3DVertexBuffer9 g_mbVb;
int *g_mbFirst;                     /* [waves * 8 + 1] */
DWORD g_mbFence;                    /* the last picture that read g_mbJob (one buffer: refilled only after it) */

void MbaffHook(int kind, const uint8_t *pix, int stride, int alpha, int beta, const int8_t *tc)
{
    int plane = 0, ls = ff_h264_deblock_linesize[0], off = (int)(pix - ff_h264_deblock_plane[0]);
    if (kind == 2 || kind == 3 || kind == 5) {
        ls = ff_h264_deblock_linesize[1];
        plane = 1;
        off = (int)(pix - ff_h264_deblock_plane[1]);
        if (off < 0 || off >= ls * g_mbh * 8) {
            plane = 2;
            off = (int)(pix - ff_h264_deblock_plane[2]);
        }
    }
    const int y = off / ls, x = off - y * ls, s = stride / ls, c = plane > 0, sz = c ? 8 : 16;
    if (kind < 0) {                                 /* forget the pair at pix (recorded again) */
        const int mx = x >> 4, pr = y >> 5;
        for (int Y = pr * 32; Y < pr * 32 + 32; Y++)
            memset(&g_mvl[(Y * g_mbw + mx) * 4], 0, 4 * sizeof(MbE));
        for (int p = 0; p < 2; p++)
            for (int Y = pr * 16; Y < pr * 16 + 16; Y++)
                memset(&g_mvc[((p * g_mbh * 8 + Y) * g_mbw + mx) * 2], 0, 2 * sizeof(MbE));
        for (int b = 0; b < 2; b++) {
            const int mb = (2 * pr + b) * g_mbw + mx;
            memset(&g_mhl[mb * 6], 0, 6 * sizeof(MbE));
            memset(&g_mhc[mb * 6], 0, 6 * sizeof(MbE));
            memset(&g_mhc[(g_mbs + mb) * 6], 0, 6 * sizeof(MbE));
        }
        return;
    }
    g_mbaffDb = true;
    if (kind != 1 && kind != 3) {                   /* vertical: one entry per row */
        const int rows = kind == 4 ? 8 : kind == 5 ? 4 : sz, per = kind == 0 ? 4 : kind == 5 ? 1 : 2;
        const int e = (x & (sz - 1)) >> 2, ne = c ? 2 : 4;
        for (int i = 0; i < rows; i++) {
            const int Y = y + i * s;
            MbE *m = c ? &g_mvc[(((plane - 1) * g_mbh * 8 + Y) * g_mbw + x / 8) * ne + e]
                       : &g_mvl[(Y * g_mbw + x / 16) * ne + e];
            m->a = (BYTE)alpha;
            m->b = (BYTE)beta;
            m->t[0] = !tc ? 255 : (BYTE)(c ? (tc[i / per] > 0 ? tc[i / per] : 0) : tc[i / per] + 1);
        }
        return;
    }
    /* horizontal: which macroblock and edge (slot 4, 5: the twice filtered top edge, parity 0, 1) */
    const int pr = y / (2 * sz), r = y - pr * 2 * sz, mx = x / sz;
    int my, e;
    if (s == 1) {
        my = y / sz;
        e = (y & (sz - 1)) >> 2;
    } else if (g_job->field[2 * pr * g_mbw + mx]) {
        my = 2 * pr + (r & 1);
        e = r >> 3;
    } else {
        my = 2 * pr;
        e = 4 + r;
    }
    MbE *m = c ? &g_mhc[((plane - 1) * g_mbs + my * g_mbw + mx) * 6 + e] : &g_mhl[(my * g_mbw + mx) * 6 + e];
    m->a = (BYTE)alpha;
    m->b = (BYTE)beta;
    for (int k = 0; k < 4; k++)
        m->t[k] = !tc ? 255 : (BYTE)(c ? (tc[k] > 0 ? tc[k] : 0) : tc[k] + 1);
}

/* The jobs from the recorded edges (fill: else only counted), sorted by wave and kind into g_mbFirst. */
int MbaffBuild(bool fill)
{
    const int waves = g_mbw + g_mbh / 2 - 1;
    MJ *out = (MJ *)g_mbJob;
    static int cur[(256 + 45) * 8];
    if (!fill)
        memset(cur, 0, sizeof(cur));
    else
        for (int i = 0; i < waves * 8; i++) cur[i] = g_mbFirst[i];
#define EMIT(kind, j) do { int k_ = w * 8 + (kind); if (fill) out[cur[k_]] = (j); cur[k_]++; } while (0)
    for (int py = 0; py < g_mbh / 2; py++)
        for (int mx = 0; mx < g_mbw; mx++) {
            const int w = mx + py;
            for (int Y = py * 32; Y < py * 32 + 32; Y++) {
                const MbE *m = &g_mvl[(Y * g_mbw + mx) * 4];
                if (!(m[0].t[0] | m[1].t[0] | m[2].t[0] | m[3].t[0]))
                    continue;
                MJ j = { { m[0].a, m[1].a, m[2].a, m[3].a }, { m[0].b, m[1].b, m[2].b, m[3].b },
                         { m[0].t[0], m[1].t[0], m[2].t[0], m[3].t[0] }, (BYTE)mx, 0, (BYTE)Y, (BYTE)(Y >> 8) };
                EMIT(0, j);
            }
            for (int c = 0; c < 2; c++)
                for (int Y = py * 16; Y < py * 16 + 16; Y++) {
                    const MbE *m = &g_mvc[((c * g_mbh * 8 + Y) * g_mbw + mx) * 2];
                    if (!(m[0].t[0] | m[1].t[0]))
                        continue;
                    MJ j = { { m[0].a, m[1].a, m[0].b, m[1].b }, { m[0].t[0], 0, 0, 0 }, { m[1].t[0], 0, 0, 0 },
                             (BYTE)mx, (BYTE)c, (BYTE)Y, (BYTE)(Y >> 8) };
                    EMIT(1, j);
                }
            for (int b = 0; b < 2; b++) {
                const int my = 2 * py + b, mb = my * g_mbw + mx, fld = g_job->field[mb];
                const MbE *m = &g_mhl[mb * 6];
                for (int e = 4; e < 6 && !b && !fld; e++)
                    for (int g = 0; g < 4; g++)
                        if (m[e].t[g]) {
                            const int Y = py * 32 + e - 4;
                            MJ j = { { m[e].a, 0, 0, 0 }, { m[e].b, 0, 0, 0 }, { m[e].t[g], 0, 0, 0 }, (BYTE)mx,
                                     (BYTE)(g + 4), (BYTE)Y, (BYTE)(Y >> 8) };
                            EMIT(2, j);
                        }
                for (int g = 0; g < 4; g++) {
                    if (!(m[0].t[g] | m[1].t[g] | m[2].t[g] | m[3].t[g]))
                        continue;
                    const int Y = fld ? py * 32 + b : my * 16;
                    MJ j = { { m[0].a, m[1].a, m[2].a, m[3].a }, { m[0].b, m[1].b, m[2].b, m[3].b },
                             { m[0].t[g], m[1].t[g], m[2].t[g], m[3].t[g] }, (BYTE)mx, (BYTE)(g + 4 * fld), (BYTE)Y,
                             (BYTE)(Y >> 8) };
                    EMIT(4 + 2 * b, j);
                }
                for (int c = 0; c < 2; c++) {
                    const MbE *n = &g_mhc[(c * g_mbs + mb) * 6];
                    for (int e = 4; e < 6 && !b && !fld; e++)
                        for (int g = 0; g < 2; g++) {
                            const BYTE *t = n[e].t + 2 * g;
                            if (!(t[0] | t[1]))
                                continue;
                            const int Y = py * 16 + e - 4;
                            MJ j = { { n[e].a, 0, n[e].b, 0 }, { t[0], t[0], t[1], t[1] }, { 0, 0, 0, 0 }, (BYTE)mx,
                                     (BYTE)(g + 2 * c + 4), (BYTE)Y, (BYTE)(Y >> 8) };
                            EMIT(3, j);
                        }
                    for (int g = 0; g < 2; g++) {
                        const BYTE *t0 = n[0].t + 2 * g, *t1 = n[1].t + 2 * g;
                        if (!(t0[0] | t0[1] | t1[0] | t1[1]))
                            continue;
                        const int Y = fld ? py * 16 + b : my * 8;
                        MJ j = { { n[0].a, n[1].a, n[0].b, n[1].b }, { t0[0], t0[0], t0[1], t0[1] },
                                 { t1[0], t1[0], t1[1], t1[1] }, (BYTE)mx, (BYTE)(g + 2 * c + 4 * fld), (BYTE)Y,
                                 (BYTE)(Y >> 8) };
                        EMIT(5 + 2 * b, j);
                    }
                }
            }
        }
#undef EMIT
    if (!fill) {
        int n = 0;
        for (int i = 0; i < waves * 8; i++) {
            g_mbFirst[i] = n;
            n += cur[i];
        }
        g_mbFirst[waves * 8] = n;
        return n;
    }
    return g_mbFirst[waves * 8];
}

/* The MBAFF deblocking passes: per pair wave the vertical rows, the twice filtered top edges, the top macroblocks'
 * horizontal edges, the bottom ones' (each an export of its own: the next reads what it wrote). */
void MbaffSteps(D3DDevice *d)
{
    const int waves = g_mbw + g_mbh / 2 - 1;
    d->InvalidateGpuCache(g_mbJob, g_mbFirst[waves * 8] * 16, 0);
    d->SetStreamSource(0, &g_mbVb, 0, 16);
    for (int w = 0; w < waves; w++)
        for (int g = 0; g < 4; g++) {
            const int *f = &g_mbFirst[w * 8 + 2 * g];
            if (f[2] == f[0])
                continue;
            d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
            for (int c = 0; c < 2; c++) {
                if (f[c + 1] == f[c])
                    continue;
                float k[4] = { (float)f[c], 0, (float)(c ? g_chromaBase : g_lumaBase), (float)g_cplane };
                d->SetVertexShaderConstantF(1, k, 1);
                d->SetVertexShader(g_mbVs[(g ? 2 : 0) + c]);
                d->DrawPrimitive(D3DPT_POINTLIST, 0, f[c + 1] - f[c]);
            }
            d->EndExport(0, &g_vb, 0);
        }
    d->SetStreamSource(0, &g_vb, 0, 16);
}

void CopyIn(uint8_t *const planes[3], const int linesize[3])
{
    for (int y = 0; y < g_h; y++)
        memcpy(g_mem + (g_planeIn + y * g_pitchY) * 4, planes[0] + y * linesize[0], g_w);
    for (int y = 0; y < g_h / 2; y++) {
        memcpy(g_mem + (g_planeInU + y * g_pitchC) * 4, planes[1] + y * linesize[1], g_w / 2);
        memcpy(g_mem + (g_planeInV + y * g_pitchC) * 4, planes[2] + y * linesize[2], g_w / 2);
    }
    Flush(g_mem + g_planeIn * 4, (g_planeInV + g_planeC - g_planeIn) * 4);
}

void CopyOut(uint8_t *const planes[3], const int linesize[3])
{
    Invalidate(g_pmem + g_plane * 4, (g_planeV + g_planeC - g_plane) * 4);
    for (int y = 0; y < g_h; y++)
        memcpy(planes[0] + y * linesize[0], g_pmem + (g_plane + y * g_pitchY) * 4, g_w);
    for (int y = 0; y < g_h / 2; y++) {
        memcpy(planes[1] + y * linesize[1], g_pmem + (g_planeU + y * g_pitchC) * 4, g_w / 2);
        memcpy(planes[2] + y * linesize[2], g_pmem + (g_planeV + y * g_pitchC) * 4, g_w / 2);
    }
}

void Constants(D3DDevice *d, float w0, float w1, float w2, float w3, float pitch)
{
    float w[4] = { w0, w1, w2, w3 }, r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)g_cplane, pitch };
    d->SetVertexShaderConstantF(1, w, 1);
    d->SetVertexShaderConstantF(3, r, 1);
}

/* Draws the copy of macroblock rows y0..y0+rows-1 (inside an export). */
void CopyRows(D3DDevice *d, bool toTiles, int y0, int rows)
{
    float first = (float)(y0 * g_mbw * 4);
    if (!toTiles)
        d->SetVertexShaderConstantF(0, g_scSet[g_cur].c, 1);
    Constants(d, first, (float)(toTiles ? g_planeIn : 0), (float)g_lumaBase, 0, (float)g_pitchY);
    d->SetVertexShader(g_vs[toTiles ? 6 : 7]);
    d->DrawPrimitive(D3DPT_POINTLIST, 0, rows * g_mbw * 4);
    Constants(d, first, (float)(toTiles ? g_planeInU : g_planeU - g_plane), (float)g_chromaBase, (float)g_planeC,
              (float)g_pitchC);
    d->SetVertexShader(g_vs[toTiles ? 8 : 9]);
    d->DrawPrimitive(D3DPT_POINTLIST, 0, rows * g_mbw * 4);
    if (!toTiles)
        d->SetVertexShaderConstantF(0, g_sc.c, 1);
}

void Copy(D3DDevice *d, bool toTiles, int y0 = 0)
{
    d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
    CopyRows(d, toTiles, y0, g_mbh - y0);
    d->EndExport(0, &g_vb, 0);
}

/* Edge pass: both directions' jobs from the records. */
void EdgeDraws(D3DDevice *d)
{
    float w[4] = { (float)g_rec, (float)g_ljob, (float)g_refs, (float)g_cjob };
    float u[4] = { g_useMask ? 1.0f : 0.0f, (float)g_bmask, 0, 0 };
    d->SetVertexShaderConstantF(4, u, 1);
    float r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)(g_stepJobs * 4), (float)(g_mbw + 1) };
    d->SetVertexShaderConstantF(1, w, 1);
    d->SetVertexShaderConstantF(3, r, 1);
    d->SetVertexShaderConstantF(16, &g_tables[0][0], 104);
    for (int dir = 0; dir < 2; dir++) {
        d->SetVertexShader(g_vs[10 + dir]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, g_mbs * 2);
    }
}

void Edges(D3DDevice *d)
{
    d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
    EdgeDraws(d);
    d->EndExport(0, &g_vb, 0);
}

/* Steps over the fixed slots of the edge pass: every step, only the rows of its wave. */
void IntraLevel(D3DDevice *d, int L, int *first);

/* intra: also runs the intra levels (Intra() not called): level L shares an export with a deblock step once every
 * wave that needs it (g_inNeed) is later; level L's blocks are then on diagonals the step neither reads nor writes. */
int StepsFixed(D3DDevice *d, bool intra)
{
    int level = 1, ifirst = 0, levels = intra ? g_b->inLevels : 0, alone = 0;
    for (int s = 0; s < g_steps; s++) {
        int w = s >> 1, y0 = w - g_mbw + 1 > 0 ? w - g_mbw + 1 : 0, y1 = w < g_mbh - 1 ? w : g_mbh - 1, n = (y1 - y0 + 1) * 4;
        int first = s * g_stepJobs + y0 * 4;
        for (; level <= levels && level <= g_b->inNeed[w]; level++) {     /* levels this wave waits for */
            d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
            IntraLevel(d, level, &ifirst);
            d->EndExport(0, &g_vb, 0);
            alone++;
        }
        d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
        float wave[4] = { (float)w, 0, 0, 0 };
        d->SetVertexShaderConstantF(4, wave, 1);
        /* chroma first: the GPU overlaps the shorter chroma draw with the luma draw better in this order */
        float cc[4] = { (float)(g_cjob / 4 + first), (float)y0, (float)g_chromaBase, (float)g_cplane };
        d->SetVertexShaderConstantF(1, cc, 1);
        d->SetVertexShader(g_vs[14 + (s & 1)]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, s & 1 ? n : n * 4);
        float cl[4] = { (float)(g_ljob / 4 + first), (float)y0, (float)g_lumaBase, 0 };
        d->SetVertexShaderConstantF(1, cl, 1);
        d->SetVertexShader(g_vs[12 + (s & 1)]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, s & 1 ? n : n * 4);    /* V: one item per pixel row (db_*_vr) */
        int row = w - g_mbw - 1;            /* macroblock (x, y) is final after wave x + y + 1: copy out finished rows */
        if (!(s & 1) && row >= 0)
            CopyRows(d, false, row, 1);
        if (level <= levels)
            IntraLevel(d, level++, &ifirst);
        d->EndExport(0, &g_vb, 0);
    }
    return g_steps + alone;                 /* exports */
}

void BeginPasses(D3DDevice *d, DWORD *colorWrite)
{
    float k01[4] = { 0, 1, 0, 0 };
    d->GetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    d->InvalidateGpuCache(g_mem, g_size, 0);
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_vb, 0, 4);
    d->SetStreamSource(2, &g_vb, 0, 4);
    d->SetPixelShader(g_ps);
    d->SetVertexShaderConstantF(0, g_sc.c, 1);
    d->SetVertexShaderConstantF(2, k01, 1);
    D3D__NoExtraVerticesInEndExport = TRUE;
}

void EndPasses(D3DDevice *d, DWORD colorWrite)
{
    D3D__NoExtraVerticesInEndExport = FALSE;
    d->SetStreamSource(0, NULL, 0, 0);
    d->SetStreamSource(1, NULL, 0, 0);
    d->SetStreamSource(2, NULL, 0, 0);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
}

/* Same layout as GpuJobMb (h264.h). */
struct Rec { BYTE intra, t8, qp, qpc[2], filter, alpha_off, beta_off; WORD nnz, slice, coded[2]; short mv[16][2]; };

int McClass(const short *mv)
{
    int fx = mv[0] & 3, fy = mv[1] & 3;
    return !fx && !fy ? 0 : !fy ? 1 : !fx ? 2 : fx == 2 ? 3 : fy == 2 ? 4 : 5;
}

/* MC jobs from FFmpeg's records: one per 8x8 quadrant of an inter macroblock with one vector, sorted by fraction
 * class. A quadrant with sub-8x8 partitions: four jobs in a row for the chroma (group 6) and one per 4x4 block for
 * the luma, by the block's class (groups 7-12); .w + 512 x block. Returns the luma items; *bad counts quadrants the
 * GPU path cannot build. */
int McJobsRange(Build *B, int first, int n, int base, int *cnt, int *fst, int *bad);

/* Bi-prediction weights of plane p (0 luma, 1 Cb, 2 Cr) for the second pass, FFmpeg's biweight_h264_pixels:
 * (w0, w1, ((o + 1) | 1) << d, 2^(d + 1)); implicit: d 5, w1 = 64 - w0; none: the average. r0, r1: MC slots;
 * par: an MBAFF field macroblock's parity (its implicit weights are per field), else -1. */
void BiWeights(const Build *B, const GpuSliceRefs *t, int r0, int r1, int p, int slice, int par, short *out)
{
    int w0 = 1, w1 = 1, o = 0, dn = 0;
    if (t && t->weight == 2) {
        w0 = par < 0 ? B->job->implicit[slice & 63][r0][r1] : B->job->implicitf[slice & 63][par][r0 - 32][r1 - 32];
        w1 = 64 - w0;
        dn = 5;
    } else if (t && t->weight == 1 && par >= 0) {
        BiWeights(B, t, (r0 - 32) >> 1, (r1 - 32) >> 1, p, slice, -1, out);     /* a field takes its frame's weights */
        return;
    } else if (t && t->weight == 1) {
        dn = p ? t->cdenom : t->ldenom;
        w0 = p ? t->cw[0][r0][p - 1][0] : t->lw[0][r0][0];
        w1 = p ? t->cw[1][r1][p - 1][0] : t->lw[1][r1][0];
        o = p ? t->cw[0][r0][p - 1][1] + t->cw[1][r1][p - 1][1] : t->lw[0][r0][1] + t->lw[1][r1][1];
    }
    out[0] = (short)w0;
    out[1] = (short)w1;
    out[2] = (short)(((o + 1) | 1) << dn);
    out[3] = (short)(1 << (dn + 1));
}

/* A field macroblock's reference index r: MBAFF counts fields (frame index r >> 1, the same parity first); a field
 * picture lists fields (index r, its own parity). MC slot: 32 + 2 x index + the reference field's parity. */
static inline int FIdx(const GpuSliceRefs *t, int r) { return t && t->paff ? (r < 16 ? r : 32) : r >> 1; }
static inline int FSlot(const GpuSliceRefs *t, int l, int r, int f, int par)
{
    return 32 + 2 * f + (t && t->paff ? t->fpar[l][r] : (r & 1) ^ par);
}

/* The jobs of macroblocks first .. first + n - 1, at job base of the list; cnt / fst: per class count and first
 * job (from base), [6] all. */
/* McJobsRange for ranges whose quadrants all have one vector (the code before sub-8x8, kept for its speed);
 * -1 at the first sub-8x8 quadrant. */
static int McJobsOne(Build *B, int first, int n, int base, int *cnt, int *fst, int *bad)
{
    const Rec *rec = (const Rec *)B->job->mbs;
    const GpuSliceRefs *tab = g_full ? &B->job->slices[rec[first].slice & 255] : NULL;
    short *const key = B->key;
    int nbad = 0;
    memset(cnt, 0, MCK * sizeof(int));
    const bool mbaff = B->job->mbaff;
    for (int mb = first; mb < first + n; mb++) {
        if (!(mb & 1)) __dcbt(256, &rec[mb]);
        if (rec[mb].intra)
            continue;
        const int fld = mbaff ? B->job->field[mb] : 0, par = (mb / g_mbw) & 1;
        for (int q = 0; q < 4; q++) {
            int b = (q >> 1) * 8 + (q & 1) * 2;
            int r0 = tab ? B->job->refidx[mb * 4 + q] : 0, r1 = tab ? B->job->refidx1[mb * 4 + q] : 255;
            bool u0 = r0 != 255, u1 = r1 != 255;
            /* a field macroblock's index counts fields: frame index >> 1, the same parity first */
            int f0 = fld && u0 ? FIdx(tab, r0) : r0, f1 = fld && u1 ? FIdx(tab, r1) : r1;
            if ((u0 && (f0 >= 32 || tab && (tab->set[0][f0] < 0 || tab->set[0][f0] >= g_nsets))) ||
                (u1 && (f1 >= 32 || tab->set[1][f1] < 0 || tab->set[1][f1] >= g_nsets)) || (!u0 && !u1)) {
                nbad++;
                u0 = true; u1 = false; r0 = f0 = 0;
            }
            if (fld) {                  /* slots: 32 + 2 x frame + the reference field's parity */
                if (u0) r0 = FSlot(tab, 0, r0, f0, par);
                if (u1) r1 = FSlot(tab, 1, r1, f1, par);
            }
            const short *m1 = B->job->mv1 + (mb * 16 + b) * 2;
            if (u0) {
                int v = *(const int *)rec[mb].mv[b];
                if (*(const int *)rec[mb].mv[b + 1] != v || *(const int *)rec[mb].mv[b + 4] != v ||
                    *(const int *)rec[mb].mv[b + 5] != v)
                    return -1;
            }
            if (u1) {
                int v = *(const int *)m1;
                if (*(const int *)(m1 + 2) != v || *(const int *)(m1 + 8) != v || *(const int *)(m1 + 10) != v)
                    return -1;
            }
            int k0 = u0 && u1 ? 2 * K1 + r0 * NK + McClass(rec[mb].mv[b])
                   : u0 ? r0 * NK + McClass(rec[mb].mv[b]) : K1 + r1 * NK + McClass(m1);
            int k1 = u0 && u1 ? 3 * K1 + r1 * NK + McClass(m1) : -1;
            key[mb * 8 + q * 2] = (short)k0;
            key[mb * 8 + q * 2 + 1] = (short)k1;
            cnt[k0]++;
            if (k1 >= 0) cnt[k1]++;
        }
    }
    int total = 0, totalBi = 0;
    for (int k = 0; k < 3 * K1; k++) {
        fst[k] = total;
        total += cnt[k];
    }
    for (int k = 3 * K1; k < 4 * K1; k++) {
        fst[k] = totalBi;
        totalBi += cnt[k];
    }
    cnt[MCK - 1] = total;
    fst[MCK - 1] = 0;
    short *L = B->mcl + base * 32;
    short *BL = B->mcc + base * 32;
    int w[MCK] = { 0 };                 /* write positions; two threads feed slices at once */
    memcpy(w, fst, sizeof(int) * (MCK - 1));
    for (int mb = first, mx = first % g_mbw, my = first / g_mbw; mb < first + n;
         mb++, mx = mx + 1 == g_mbw ? (my++, 0) : mx + 1) {
        const Rec *r = &rec[mb];
        if (r->intra)
            continue;
        int c0 = r->coded[0], c1 = r->coded[1];
        for (int q = 0; q < 4; q++) {
            int b = (q >> 1) * 8 + (q & 1) * 2;
            int k0 = key[mb * 8 + q * 2], k1 = key[mb * 8 + q * 2 + 1];
            int flags = q + 4 * ((c0 >> (4 * q)) & 15) + 64 * ((c1 >> q) & 1) + 128 * ((c1 >> (4 + q)) & 1);
            const short *mv = k0 >= K1 && k0 < 2 * K1 ? B->job->mv1 + (mb * 16 + b) * 2 : r->mv[b];
            const int fld = mbaff ? B->job->field[mb] : 0, y0 = fld ? (my >> 1) * 16 : my * 16;  /* field: field rows */
            short *j = L + 4 * w[k0]++;
            j[0] = (short)((mx * 16 + (q & 1) * 8) * 4 + mv[0]);
            j[1] = (short)((y0 + (q >> 1) * 8) * 4 + mv[1]);
            j[2] = (short)mb;
            j[3] = (short)((k1 >= 0 ? q : flags) + 256 * fld);  /* first pass of a bi-prediction: no residual */
            if (k1 < 0)
                continue;
            const short *m1 = B->job->mv1 + (mb * 16 + b) * 2;
            int r0 = (k0 - 2 * K1) / NK, r1 = (k1 - 3 * K1) / NK;
            short *jb = BL + 16 * w[k1]++;
            jb[0] = (short)((mx * 16 + (q & 1) * 8) * 4 + m1[0]);
            jb[1] = (short)((y0 + (q >> 1) * 8) * 4 + m1[1]);
            jb[2] = (short)mb;
            jb[3] = (short)(flags + 256 * fld);
            for (int p = 0; p < 3; p++)
                BiWeights(B, tab, r0, r1, p, rec[mb].slice, fld ? my & 1 : -1, jb + 4 + 4 * p);
        }
    }
    *bad += nbad;
    FlushLines(L, total * 8);
    if (totalBi)
        FlushLines(BL, totalBi * 32);
    __sync();
    return total * 4;
}

int McJobsRange(Build *B, int first, int n, int base, int *cnt, int *fst, int *bad)
{
    const int one = McJobsOne(B, first, n, base, cnt, fst, bad);
    if (one >= 0)
        return one;
    const Rec *rec = (const Rec *)B->job->mbs;
    const GpuSliceRefs *tab = g_full ? &B->job->slices[rec[first].slice & 255] : NULL;
    short *const key = B->key;
    int nbad = 0;
    memset(cnt, 0, MCK * sizeof(int));
    const bool mbaff = B->job->mbaff;
    for (int mb = first; mb < first + n; mb++) {
        if (!(mb & 1)) __dcbt(256, &rec[mb]);
        if (rec[mb].intra)
            continue;
        const int fld = mbaff ? B->job->field[mb] : 0, par = (mb / g_mbw) & 1;
        for (int q = 0; q < 4; q++) {
            int b = (q >> 1) * 8 + (q & 1) * 2;
            int r0 = tab ? B->job->refidx[mb * 4 + q] : 0, r1 = tab ? B->job->refidx1[mb * 4 + q] : 255;
            bool u0 = r0 != 255, u1 = r1 != 255;
            /* a field macroblock's index counts fields: frame index >> 1, the same parity first */
            int f0 = fld && u0 ? FIdx(tab, r0) : r0, f1 = fld && u1 ? FIdx(tab, r1) : r1;
            if ((u0 && (f0 >= 32 || tab && (tab->set[0][f0] < 0 || tab->set[0][f0] >= g_nsets))) ||
                (u1 && (f1 >= 32 || tab->set[1][f1] < 0 || tab->set[1][f1] >= g_nsets)) || (!u0 && !u1)) {
                nbad++;
                u0 = true; u1 = false; r0 = f0 = 0;
            }
            if (fld) {                  /* slots: 32 + 2 x frame + the reference field's parity */
                if (u0) r0 = FSlot(tab, 0, r0, f0, par);
                if (u1) r1 = FSlot(tab, 1, r1, f1, par);
            }
            const short *m1 = B->job->mv1 + (mb * 16 + b) * 2;
            bool sub = false;
            if (u0) {
                int v = *(const int *)rec[mb].mv[b];
                sub = *(const int *)rec[mb].mv[b + 1] != v || *(const int *)rec[mb].mv[b + 4] != v ||
                      *(const int *)rec[mb].mv[b + 5] != v;
            }
            if (u1) {
                int v = *(const int *)m1;
                sub |= *(const int *)(m1 + 2) != v || *(const int *)(m1 + 8) != v || *(const int *)(m1 + 10) != v;
            }
            int c0 = sub || !u0 ? 6 : McClass(rec[mb].mv[b]), c1 = sub || !u1 ? 6 : McClass(m1);  /* unused list: not read */
            int k0 = u0 && u1 ? 2 * K1 + r0 * NK + c0 : u0 ? r0 * NK + c0 : K1 + r1 * NK + c1;
            int k1 = u0 && u1 ? 3 * K1 + r1 * NK + c1 : -1;
            key[mb * 8 + q * 2] = (short)k0;
            key[mb * 8 + q * 2 + 1] = (short)k1;
            if (!sub) {
                cnt[k0]++;
                if (k1 >= 0) cnt[k1]++;
                continue;
            }
            const bool l1 = !u0;        /* the vectors of the first pass's list */
            for (int sb = 0; sb < 4; sb++) {
                const int bs = b + (sb & 1) + 4 * (sb >> 1);
                cnt[k0 + 1 + McClass(l1 ? B->job->mv1 + (mb * 16 + bs) * 2 : rec[mb].mv[bs])]++;
                if (k1 >= 0)
                    cnt[k1 + 1 + McClass(B->job->mv1 + (mb * 16 + bs) * 2)]++;
            }
            cnt[k0] += 4;
            if (k1 >= 0) cnt[k1] += 4;
        }
    }
    int total = 0, totalBi = 0;
    for (int k = 0; k < 3 * K1; k++) {
        fst[k] = total;
        total += cnt[k];
    }
    for (int k = 3 * K1; k < 4 * K1; k++) {
        fst[k] = totalBi;
        totalBi += cnt[k];
    }
    cnt[MCK - 1] = total;
    fst[MCK - 1] = 0;
    if (totalBi > 2 * n * 4) {          /* the second-pass list holds 2 jobs per quadrant */
        *bad += 1;
        memset(cnt, 0, MCK * sizeof(int));
        return 0;
    }
    short *L = B->mcl + base * 32;        /* up to 8 jobs per quadrant */
    short *BL = B->mcc + base * 32;
    int w[MCK] = { 0 };                 /* write positions; two threads feed slices at once */
    memcpy(w, fst, sizeof(int) * (MCK - 1));
    for (int mb = first, mx = first % g_mbw, my = first / g_mbw; mb < first + n;
         mb++, mx = mx + 1 == g_mbw ? (my++, 0) : mx + 1) {
        const Rec *r = &rec[mb];
        if (r->intra)
            continue;
        int c0 = r->coded[0], c1 = r->coded[1];
        for (int q = 0; q < 4; q++) {
            int b = (q >> 1) * 8 + (q & 1) * 2;
            int k0 = key[mb * 8 + q * 2], k1 = key[mb * 8 + q * 2 + 1];
            int flags = q + 4 * ((c0 >> (4 * q)) & 15) + 64 * ((c1 >> q) & 1) + 128 * ((c1 >> (4 + q)) & 1);
            const bool l1 = k0 >= K1 && k0 < 2 * K1, sub = k0 % NK == 6;
            const int fld = mbaff ? B->job->field[mb] : 0, y0 = fld ? (my >> 1) * 16 : my * 16;  /* field: field rows */
            /* sub-8x8: each 4x4 block with its own vector, twice: the chroma group (in a row), the luma by class */
            for (int sb = 0; sb < (sub ? 8 : 1); sb++) {
                const int bs = b + (sb & 1) + 4 * ((sb >> 1) & 1), ox = (q & 1) * 8 + (sb & 1) * 4;
                const int oy = (q >> 1) * 8 + ((sb >> 1) & 1) * 4, pos = sub ? 512 * (sb & 3) : 0;
                const short *mv = l1 ? B->job->mv1 + (mb * 16 + bs) * 2 : r->mv[bs];
                const int ka = sb < 4 ? k0 : k0 + 1 + McClass(mv);
                short *j = L + 4 * w[ka]++;
                j[0] = (short)((mx * 16 + ox) * 4 + mv[0]);
                j[1] = (short)((y0 + oy) * 4 + mv[1]);
                j[2] = (short)mb;
                j[3] = (short)((k1 >= 0 ? q : flags) + 256 * fld + pos);  /* bi first pass: no residual */
                if (k1 < 0)
                    continue;
                const short *m1 = B->job->mv1 + (mb * 16 + bs) * 2;
                int r0 = (k0 - 2 * K1) / NK, r1 = (k1 - 3 * K1) / NK;
                short *jb = BL + 16 * w[sb < 4 ? k1 : k1 + 1 + McClass(m1)]++;
                jb[0] = (short)((mx * 16 + ox) * 4 + m1[0]);
                jb[1] = (short)((y0 + oy) * 4 + m1[1]);
                jb[2] = (short)mb;
                jb[3] = (short)(flags + 256 * fld + pos);
                for (int p = 0; p < 3; p++)
                    BiWeights(B, tab, r0, r1, p, rec[mb].slice, fld ? my & 1 : -1, jb + 4 + 4 * p);
            }
        }
    }
    *bad += nbad;
    FlushLines(L, total * 8);
    if (totalBi)
        FlushLines(BL, totalBi * 32);
    __sync();
    int items = 0;                      /* a sub-8x8 luma job is one 4x4 block */
    for (int k = 0; k < 3 * K1; k++)
        items += k % NK < 6 ? 4 * cnt[k] : k % NK > 6 ? cnt[k] : 0;
    return items;
}

/* edges: the edge pass shares the export (it reads only the records and writes only the edge jobs). */
void Mc(D3DDevice *d, bool edges, int base, const int *cnt, const int *fst)
{
    d->InvalidateGpuCache((void *)g_resMem, g_resBytes, 0);
    d->SetVertexDeclaration(g_mcDecl);
    d->SetStreamSource(0, &g_vb, 0, 8);
    d->SetStreamSource(1, &g_resVb, 0, 16);
    DWORD s = D3DVERTEXTEXTURESAMPLER0;
    d->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
    if (edges) {
        d->SetVertexDeclaration(g_decl);
        d->SetStreamSource(0, &g_vb, 0, 16);
        d->SetStreamSource(1, &g_vb, 0, 4);
        EdgeDraws(d);
        d->SetVertexDeclaration(g_mcDecl);
        d->SetStreamSource(0, &g_vb, 0, 8);
        d->SetStreamSource(1, &g_resVb, 0, 16);
    }
    /* parse-only mode: the slice's references (plane set, explicit weights); else the previous picture, unweighted.
     * Groups: list 0, list 1, first pass of bi-prediction (list 0, unweighted, no residual), then after a sync the
     * second pass (list 1, combined with the first from the tiles). */
    const GpuSliceRefs *tab = g_full ? &g_job->slices[((const Rec *)(g_mem + g_rec * 4))[base / 4].slice & 255]
                                     : NULL;
    IDirect3DVertexShader9 *const *mcv = g_job->mbaff ? g_mcVsF : g_mcVs;
    IDirect3DVertexShader9 *const *biv = g_job->mbaff ? g_biVsF : g_biVs;
    for (int g = 0; g < 4; g++) {
        int list = g == 1 || g == 3, any = 0;
        for (int k = g * K1; k < (g + 1) * K1; k++)
            any |= cnt[k];
        if (!any)
            continue;
        if (g == 3) {
            d->EndExport(0, &g_vb, 0);      /* the first passes' tiles must be written */
            d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
            d->SetVertexDeclaration(g_biDecl);
            d->SetStreamSource(0, &g_vb, 0, 32);
            d->SetStreamSource(2, &g_vb, 0, 4);
        }
        for (int ri = 0; ri < (tab ? MAXREF : 1); ri++) {
            int k0 = g * K1 + ri * NK, jobs = 0;
            for (int c = 0; c < 6; c++)
                jobs += cnt[k0 + c];
            if (!jobs && !cnt[k0 + 6])
                continue;
            const int fr = ri < 32 ? ri : (ri - 32) >> 1;     /* frame index; a field slot: its frame's weights */
            const float fm = ri < 32 ? 0.0f : (float)(1 + (ri & 1));   /* 1 top field, 2 bottom field */
            int set = tab ? tab->set[list][fr] : (g_last < 0 ? g_cur : g_last);
            if (set < 0 || set >= g_nsets)  /* damaged stream: a counted bad quadrant, the picture is dropped */
                set = g_cur;
            IDirect3DTexture9 *ref = g_setTex[set];
            float first = g == 3 ? (float)(g_mcc / 8 + base * 2) : (float)(g_mcl / 2 + base * 8);
            float r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)(g_w - 1), (float)(g_h - 1) };
            float dm[4] = { 1.0f / (float)g_w, 1.0f / (float)g_h, 0, fm };
            float wl[4] = { 1, 0, 1, 0 };
            if (tab && g < 2 && tab->weight == 1) {    /* FFmpeg's weight_h264_pixels: (p * w + o << d + round) >> d */
                int dn = tab->ldenom;
                wl[0] = tab->lw[list][fr][0];
                wl[1] = (float)((tab->lw[list][fr][1] << dn) + (dn ? 1 << (dn - 1) : 0));
                wl[2] = (float)(1 << dn);
            }
            d->SetVertexShaderConstantF(3, r, 1);
            d->SetVertexShaderConstantF(4, dm, 1);
            d->SetVertexShaderConstantF(5, wl, 1);
            d->SetTexture(s, &ref[0]);
            for (int c = 0; c < NK; c++) {      /* 0-5 quadrants, 7-12 sub-8x8 4x4 blocks (shaders 8-13) */
                if (c == 6 || !cnt[k0 + c])
                    continue;
                float w[4] = { first + fst[k0 + c], 0, (float)g_lumaBase, 0 };
                d->SetVertexShaderConstantF(1, w, 1);
                d->SetVertexShader(g == 3 ? biv[c < 6 ? c : c + 1] : mcv[c < 6 ? c : c + 1]);
                d->DrawPrimitive(D3DPT_POINTLIST, 0, cnt[k0 + c] * (c < 6 ? 4 : 1));
            }
            float rc[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)(g_w / 2 - 1), (float)(g_h / 2 - 1) };
            d->SetVertexShaderConstantF(3, rc, 1);
            for (int p = 0; p < 2; p++)
            for (int sc = 0; sc < 2; sc++) {    /* the quadrants with one vector, then the sub-8x8 ones */
                const int n = sc ? cnt[k0 + 6] / 4 : jobs;
                if (!n)
                    continue;
                d->SetVertexShader(g == 3 ? biv[6 + sc] : mcv[6 + sc]);
                float w[4] = { first + fst[k0 + 6 * sc], 0, (float)(g_chromaBase + p * g_cplane), 0 };
                float dc[4] = { 2.0f / (float)g_w, 2.0f / (float)g_h, (float)p, fm };
                float wc[4] = { 1, 0, 1, 0 };
                if (tab && g < 2 && tab->weight == 1 && tab->wchroma == 1) {    /* FFmpeg keeps a stale wchroma */
                    int dn = tab->cdenom;
                    wc[0] = tab->cw[list][fr][p][0];
                    wc[1] = (float)((tab->cw[list][fr][p][1] << dn) + (dn ? 1 << (dn - 1) : 0));
                    wc[2] = (float)(1 << dn);
                }
                d->SetVertexShaderConstantF(1, w, 1);
                d->SetVertexShaderConstantF(4, dc, 1);
                d->SetVertexShaderConstantF(5, wc, 1);
                d->SetTexture(s, &ref[1 + p]);
                d->DrawPrimitive(D3DPT_POINTLIST, 0, n);
            }
        }
    }
    d->EndExport(0, &g_vb, 0);
    d->SetTexture(s, NULL);
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_vb, 0, 4);
    d->SetStreamSource(2, &g_vb, 0, 4);
}

/* Intra job lists from FFmpeg's records. Returns the jobs; *bad counts unsupported macroblocks (I4x4, PCM, modes). */
/* Intra jobs of macroblocks first .. first + mbs - 1 into inTmp from first * 18 (unsorted), each macroblock's
 * last level into mbLevel. Neighbours before first are in other slices. Returns the jobs; *maxLevel: the last. */
/* MBAFF intra levels: the highest level in n rows (from picture row y, step rs) of 4-pixel column cx (luma) or
 * macroblock column x (chroma), 0 outside the picture or the slice. A pair is in one slice. */
int RowDep(const Rec *rec, int cx, int y, int n, int rs, int first, int sl)
{
    if (cx < 0 || cx >= g_mbw * 4 || y < 0)
        return 0;
    const int top = (y >> 5) * 2 * g_mbw + (cx >> 2);
    if (top < first || rec[top].slice != sl)
        return 0;
    int m = 0;
    for (int i = 0; i < n; i++)
        if (g_rowL[(y + i * rs) * g_mbw * 4 + cx] > m) m = g_rowL[(y + i * rs) * g_mbw * 4 + cx];
    return m;
}

int RowDepC(const Rec *rec, int x, int y, int n, int rs, int first, int sl)
{
    if (x < 0 || x >= g_mbw || y < 0)
        return 0;
    const int top = (y >> 4) * 2 * g_mbw + x;
    if (top < first || rec[top].slice != sl)
        return 0;
    int m = 0;
    for (int i = 0; i < n; i++)
        if (g_rowC[(y + i * rs) * g_mbw + x] > m) m = g_rowC[(y + i * rs) * g_mbw + x];
    return m;
}

int IntraRange(Build *B, int first, int mbs, int *bad, int *maxLevel)
{
    const Rec *rec = (const Rec *)B->job->mbs;
    int w4 = g_mbw * 4, n = first * 18, maxL = 0, nbad = 0;
    int *cell = B->cell, *cl = B->cell + w4 * g_mbh * 4;
    /* MBAFF: macroblock pairs in decode order (top, bottom). A field macroblock's rows are every second row of the
     * pair, so the levels go by picture row (g_rowL: luma row x 4-pixel column, g_rowC: chroma row x macroblock):
     * a block depends on the rows it reads, its own rows to the left and the row above its view. */
    const bool mbaff = B->job->mbaff;
    if (mbaff && (first % (2 * g_mbw) || mbs % (2 * g_mbw))) {
        *bad += 1;
        *maxLevel = 0;
        return 0;
    }
    for (int k = 0; k < mbs; k++) {
        int mb = first + k;
        if (mbaff) {
            int p = k >> 1;
            mb = first + ((p / g_mbw) * 2 + (k & 1)) * g_mbw + p % g_mbw;
        }
        const int mx = mb % g_mbw, my = mb / g_mbw, fld = mbaff ? B->job->field[mb] : 0;
        const Rec *r = &rec[mb];
        if (r->intra == 2) {                    /* a field picture: the other field's macroblock */
            cl[mb] = 0;
            B->mbLevel[mb] = 0;
            continue;
        }
        int cx0 = mx * 4, cy0 = my * 4;
        for (int i = 0; i < 16; i++)            /* inter and unsupported macroblocks: level 0 */
            cell[(cy0 + (i >> 2)) * w4 + cx0 + (i & 3)] = 0;
        const int rs = fld ? 2 : 1, top = (my & ~1) * 16, topc = (my & ~1) * 8;
#define VY(v) (fld ? top + (my & 1) + 2 * (v) : my * 16 + (v))
#define VC(v) (fld ? topc + (my & 1) + 2 * (v) : my * 8 + (v))
        if (mbaff) {
            for (int v = 0; v < 16; v++)
                memset(&g_rowL[VY(v) * w4 + cx0], 0, 4 * sizeof(int));
            for (int v = 0; v < 8; v++)
                g_rowC[VC(v) * g_mbw + mx] = 0;
        }
        cl[mb] = 0;
        B->mbLevel[mb] = 0;
        if (!r->intra)
            continue;
        int n0 = n;
        const BYTE *q = (const BYTE *)r->mv;
        int sl = r->slice;
        int tl = q[8] << 8 | q[9], tr = q[10] << 8 | q[11];
        int bt = 0;                                 /* MBAFF: the block's first cell row */
#define CELL(cx, cy) (mbaff ? RowDep(rec, cx, (cy) < bt ? VY(4 * ((cy) - cy0) + 3) : VY(4 * ((cy) - cy0)), \
                                     (cy) < bt ? 1 : 4, rs, first, sl) : \
                      (cx) < 0 || (cy) < 0 || (cx) >= w4 || ((cy) >> 2) * g_mbw + ((cx) >> 2) < first || \
                      rec[((cy) >> 2) * g_mbw + ((cx) >> 2)].slice != sl ? 0 : cell[(cy) * w4 + (cx)])
#define DEP(cx, cy) do { int v_ = CELL(cx, cy); if (v_ > L) L = v_; } while (0)
#define SETROWS(cx, cy, L) do { if (mbaff) for (int i_ = 0; i_ < 4; i_++) \
                                    g_rowL[VY(4 * ((cy) - cy0) + i_) * w4 + (cx)] = (L); } while (0)
        if (q[0] == 1 && q[1] <= 6) {
            int L = 0;
            bt = cy0;
            for (int i = -1; i < 4; i++) DEP(cx0 - 1, cy0 + i);
            for (int i = 0; i < 4; i++) DEP(cx0 + i, cy0 - 1);
            L++;
            for (int i = 0; i < 16; i++) cell[(cy0 + (i >> 2)) * w4 + cx0 + (i & 3)] = L;
            for (int i = 0; i < 16; i++) SETROWS(cx0 + (i & 3), cy0 + (i >> 2), L);
            for (int b = 0; b < 16; b++, n++) {
                B->inTmp[n].key = L * IN_SHADERS + q[1];
                short j[4] = { (short)mb, (short)(b + 32 * ((r->coded[0] >> b) & 1)), 0, (short)(4 * fld) };
                memcpy(B->inTmp[n].j, j, sizeof(j));
            }
            if (L > maxL) maxL = L;
        } else if (q[0] == 2 && q[3] <= 11 && q[4] <= 11 && q[5] <= 11 && q[6] <= 11) {
            for (int b = 0; b < 4; b++, n++) {
                int cx = cx0 + (b & 1) * 2, cy = cy0 + (b >> 1) * 2, htl = (tl << (4 * b)) & 0x8000, htr = (tr << (4 * b)) & 0x4000;
                int L = 0;
                bt = cy;
                for (int i = -1; i < 2; i++) DEP(cx - 1, cy + i);
                for (int i = 0; i < (htr ? 4 : 2); i++) DEP(cx + i, cy - 1);
                L++;
                for (int i = 0; i < 4; i++) cell[(cy + (i >> 1)) * w4 + cx + (i & 1)] = L;
                for (int i = 0; i < 4; i++) SETROWS(cx + (i & 1), cy + (i >> 1), L);
                B->inTmp[n].key = L * IN_SHADERS + 7 + q[3 + b];
                short j[4] = { (short)mb, (short)b, (short)((r->coded[0] >> (4 * b)) & 15),
                               (short)((htl ? 1 : 0) + (htr ? 2 : 0) + 4 * fld) };
                memcpy(B->inTmp[n].j, j, sizeof(j));
                if (L > maxL) maxL = L;
            }
        } else if (q[0] == 3) {
            int ok = 1;
            for (int b = 0; b < 16; b++) ok &= q[12 + b] <= 11;
            if (!ok) {
                ++nbad;
                continue;
            }
            for (int b = 0; b < 16; b++, n++) {    /* FFmpeg's order: each block's neighbours come first */
                int cx = cx0 + (b & 1) + 2 * ((b >> 2) & 1), cy = cy0 + ((b >> 1) & 1) + 2 * (b >> 3);
                int htr = (tr << b) & 0x8000, L = 0;
                bt = cy;
                for (int i = -1; i < 1; i++) DEP(cx - 1, cy + i);
                for (int i = 0; i < (htr ? 2 : 1); i++) DEP(cx + i, cy - 1);
                cell[cy * w4 + cx] = ++L;
                SETROWS(cx, cy, L);
                B->inTmp[n].key = L * IN_SHADERS + 26 + q[12 + b];
                short j[4] = { (short)mb, (short)(b + 32 * ((r->coded[0] >> b) & 1)), 0, (short)((htr ? 1 : 0) + 4 * fld) };
                memcpy(B->inTmp[n].j, j, sizeof(j));
                if (L > maxL) maxL = L;
            }
        } else {
            ++nbad;
            continue;
        }
#undef SETROWS
#undef DEP
#undef CELL
        if (q[2] > 6) {
            ++nbad;
            continue;
        }
        int L = 0, nb[3] = { mx ? mb - 1 : -1, my ? mb - g_mbw : -1, mx && my ? mb - g_mbw - 1 : -1 };
        for (int k = 0; k < 3 && !mbaff; k++)
            if (nb[k] >= first && rec[nb[k]].slice == sl && cl[nb[k]] > L) L = cl[nb[k]];
        if (mbaff) {                                /* chroma: the left column's rows, the row above (and left) */
            int v = RowDepC(rec, mx - 1, VC(0), 8, rs, first, sl);
            if (v > L) L = v;
            v = RowDepC(rec, mx - 1, VC(-1), 1, rs, first, sl);
            if (v > L) L = v;
            v = RowDepC(rec, mx, VC(-1), 1, rs, first, sl);
            if (v > L) L = v;
        }
        cl[mb] = ++L;
        if (mbaff)
            for (int i = 0; i < 8; i++)
                g_rowC[VC(i) * g_mbw + mx] = L;
        if (L > maxL) maxL = L;
        for (int p = 0; p < 2; p++, n++) {
            B->inTmp[n].key = L * IN_SHADERS + 19 + q[2];
            short j[4] = { (short)mb, (short)p, (short)((r->coded[1] >> (4 * p)) & 15), (short)(4 * fld) };
            memcpy(B->inTmp[n].j, j, sizeof(j));
        }
        for (int i = n0; i < n; i++)            /* the macroblock's last level */
            if (B->inTmp[i].key / IN_SHADERS > B->mbLevel[mb]) B->mbLevel[mb] = (short)(B->inTmp[i].key / IN_SHADERS);
    }
#undef VY
#undef VC
    *bad += nbad;
    *maxLevel = maxL;
    return n - first * 18;
}

/* Sorts the ranges' jobs (ranges[i]: first macroblock, macroblocks, jobs; by first) by level and shader into the
 * job list; each deblock wave's need from the macroblocks' levels. */
int IntraSort(Build *B, const int (*ranges)[4], int count, int maxL)
{
    int waves = g_mbw + g_mbh - 1;
    memset(B->inNeed, 0, sizeof(B->inNeed));
    for (int mb = 0, mx = 0, my = 0; mb < g_mbs; mb++, mx = mx + 1 == g_mbw ? (my++, 0) : mx + 1)
        if (B->mbLevel[mb] > B->inNeed[mx + my]) B->inNeed[mx + my] = B->mbLevel[mb];
    for (int w = 0, m = 0; w < waves; w++) {    /* wave w modifies diagonals w - 1 and w, which intra blocks up to
                                                   diagonal w + 2 read unfiltered: they must be done before it */
        for (int k = w ? w + 2 : 0; k <= w + 2 && k < waves; k++) if (B->inNeed[k] > m) m = B->inNeed[k];
        B->inNeed[w] = m;
    }
    int keys = (maxL + 1) * IN_SHADERS, n = 0;
    if (B->inCountSize < keys) {        /* the counts, then the write positions */
        free(B->inCount);
        B->inCount = (int *)malloc(2 * keys * sizeof(int));
        B->inCountSize = B->inCount ? keys : 0;
    }
    if (!B->inCount) {
        B->inLevels = 0;
        return 0;
    }
    int *at = B->inCount + keys;
    memset(B->inCount, 0, keys * sizeof(int));
    for (int r = 0; r < count; r++)
        for (int i = ranges[r][0] * 18; i < ranges[r][0] * 18 + ranges[r][2]; i++)
            B->inCount[B->inTmp[i].key]++;
    for (int k = 0, sum = 0; k < keys; k++) { at[k] = sum; sum += B->inCount[k]; }
    short *dst = B->inj;
    for (int r = 0; r < count; r++)
        for (int i = ranges[r][0] * 18; i < ranges[r][0] * 18 + ranges[r][2]; i++, n++)
            memcpy(dst + at[B->inTmp[i].key]++ * 8, B->inTmp[i].j, 8);
    FlushLines(dst, n * 16);
    __sync();
    B->inLevels = maxL;
    return n;
}

/* The intra job list of the whole picture from the ranges' (which cover it, or it is built anew). */
int IntraFinish(Build *B)
{
    int (*r)[4] = B->range, count = (int)B->nRanges, mbs = 0, maxL = 0, i = 0;
    if (count <= MAXRANGES) {
        for (int k = 1; k < count; k++)             /* by first macroblock */
            for (int j = k; j > 0 && r[j - 1][0] > r[j][0]; j--) {
                int t[4], *m = B->mc[j];
                memcpy(t, r[j], sizeof(t)); memcpy(r[j], r[j - 1], sizeof(t)); memcpy(r[j - 1], t, sizeof(t));
                B->mc[j] = B->mc[j - 1]; B->mc[j - 1] = m;
            }
        for (; i < count && r[i][0] == mbs; i++) {
            mbs += r[i][1];
            if (r[i][3] > maxL) maxL = r[i][3];
        }
    }
    if (i == count && mbs == g_mbs)
        return IntraSort(B, r, count, maxL);
    int all[1][4] = { { 0, g_mbs, 0, 0 } }, bad = 0;    /* a gap or an overlap: not every slice reached the hook */
    all[0][2] = IntraRange(B, 0, g_mbs, &bad, &maxL);
    B->bad += bad;
    return IntraSort(B, all, 1, maxL);
}

/* Draws intra level L (inside an export); *first: its first job. Leaves the deblock passes' state set. */
void IntraLevel(D3DDevice *d, int L, int *first)
{
    d->SetVertexDeclaration(g_inDecl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_resVb, 0, 16);
    d->SetStreamSource(2, &g_vb, 0, 4);
    float r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)g_cplane, 0 };
    d->SetVertexShaderConstantF(3, r, 1);
    const int *c = g_b->inCount + L * IN_SHADERS;
    for (int k = 0; k < IN_SHADERS; k++) {
        if (!c[k])
            continue;
        float w[4] = { (float)(g_inj / 4 + *first), 0, (float)g_lumaBase, (float)g_chromaBase };
        d->SetVertexShaderConstantF(1, w, 1);
        d->SetVertexShader((g_job->mbaff ? g_inVsF : g_inVs)[k]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, c[k]);
        *first += c[k];
    }
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_vb, 0, 4);
    d->SetStreamSource(2, &g_vb, 0, 4);
}

void Intra(D3DDevice *d)
{
    int first = 0;
    for (int L = 1; L <= g_b->inLevels; L++) {
        d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
        IntraLevel(d, L, &first);
        d->EndExport(0, &g_vb, 0);
    }
}

/* Test: waits for the GPU (exports complete) and drops the CPU's cached tiles. */
void WaitTiles(D3DDevice *d)
{
    DWORD fence = d->InsertFence();
    D3DDevice_BlockOnFence(fence);
    Invalidate(g_mem, g_cjob * 4);
}

int Steps(D3DDevice *d)
{
    int steps = 0;
    for (int s = 0; s < g_steps; s++) {
        int nl = g_count[s], nc = g_count[g_steps + s], ns = g_count[2 * g_steps + s];
        if (!nl && !nc && !ns)
            continue;
        d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
        if (nl) {
            float c[4] = { (float)(g_ljob / 4 + s * g_stepJobs), 0, (float)g_lumaBase, 0 };
            d->SetVertexShaderConstantF(1, c, 1);
            d->SetVertexShader(g_vs[s & 1]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, nl);
        }
        if (ns) {
            float c[4] = { (float)(g_ljob / 4 + (s + 1) * g_stepJobs - ns), 0, (float)g_lumaBase, 0 };
            d->SetVertexShaderConstantF(1, c, 1);
            d->SetVertexShader(g_vs[4 + (s & 1)]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, ns);
        }
        if (nc) {
            float c[4] = { (float)(g_cjob / 4 + s * g_stepJobs), 0, (float)g_chromaBase, (float)g_cplane };
            d->SetVertexShaderConstantF(1, c, 1);
            d->SetVertexShader(g_vs[2 + (s & 1)]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, nc);
        }
        d->EndExport(0, &g_vb, 0);
        ++steps;
    }
    return steps;
}

void Release()
{
    for (int i = 0; i < 16; i++)
        if (g_vs[i]) { g_vs[i]->Release(); g_vs[i] = NULL; }
    for (int i = 0; i < 4; i++)
        if (g_mbVs[i]) { g_mbVs[i]->Release(); g_mbVs[i] = NULL; }
    if (g_mbJob) { XPhysicalFree(g_mbJob); g_mbJob = NULL; }
    g_mbFence = 0;
    free(g_mbFirst);
    g_mbFirst = NULL;
    for (int i = 0; i < 14; i++) {
        if (g_mcVs[i]) { g_mcVs[i]->Release(); g_mcVs[i] = NULL; }
        if (g_mcVsF[i]) { g_mcVsF[i]->Release(); g_mcVsF[i] = NULL; }
        if (g_biVsF[i]) { g_biVsF[i]->Release(); g_biVsF[i] = NULL; }
    }
    if (g_mcDecl) { g_mcDecl->Release(); g_mcDecl = NULL; }
    for (int i = 0; i < IN_SHADERS; i++) {
        if (g_inVs[i]) { g_inVs[i]->Release(); g_inVs[i] = NULL; }
        if (g_inVsF[i]) { g_inVsF[i]->Release(); g_inVsF[i] = NULL; }
    }
    if (g_inDecl) { g_inDecl->Release(); g_inDecl = NULL; }
    free(g_snap);
    g_snap = NULL;
    g_resMem = NULL;
    g_full = false;
    for (int k = 0; k < g_njobs; k++) {
        Build *b = &g_build[k];
        free(g_jobs[k].refidx); free(g_jobs[k].refidx1); free(g_jobs[k].mv1); free(g_jobs[k].field);
        free(b->key); free(b->cell); free(b->inTmp); free(b->mbLevel); free(b->inCount);
        for (int i = 0; i < MAXRANGES; i++)
            free(b->mc[i]);
        memset(b, 0, sizeof(*b));
    }
    g_njobs = 0;
    g_jobs = g_job = NULL;
    g_b = NULL;
    for (int i = 0; i < 14; i++)
        if (g_biVs[i]) { g_biVs[i]->Release(); g_biVs[i] = NULL; }
    if (g_biDecl) { g_biDecl->Release(); g_biDecl = NULL; }
    if (g_ps) { g_ps->Release(); g_ps = NULL; }
    if (g_decl) { g_decl->Release(); g_decl = NULL; }
    if (g_mem) { XPhysicalFree(g_mem); g_mem = NULL; }
    if (g_pmem) { XPhysicalFree(g_pmem); g_pmem = NULL; }
    free(g_lj); free(g_cj); free(g_count); free(g_touched);
    free(g_mvl); free(g_mvc); free(g_mhl); free(g_mhc); free(g_rowL); free(g_rowC);
    g_rowL = g_rowC = NULL;
    g_mvl = g_mvc = g_mhl = g_mhc = NULL;
    g_lj = g_cj = NULL;
    g_touched = NULL;
    g_count = NULL;
}

}

/* Test bit 1: waits for the GPU and returns the ms since *t (then *t = now). */
static double Stage(D3DDevice *d, LARGE_INTEGER *t)
{
    if (!(gpu_deblock_test & 1))
        return 0;
    DWORD fence = d->InsertFence();
    D3DDevice_BlockOnFence(fence);
    LARGE_INTEGER n = Now();
    double ms = Ms(*t, n);
    *t = n;
    return ms;
}

/* Copies the recorded edge tables (test only): per direction, macroblock, part a 16-byte job; luma then chroma. */
size_t gpu_deblock_copy_tables(void *dst, size_t max)
{
    size_t n = 2 * (size_t)g_mbs * 4 * sizeof(Job);
    if (!g_mem || 2 * n > max)
        return 0;
    memcpy(dst, g_lj, n);
    memcpy((BYTE *)dst + n, g_cj, n);
    return 2 * n;
}

/* Hashes of the recorded edges, per macroblock and per picture (test only). */
/* A job with the alpha/beta of edges that filter no lane cleared: FFmpeg sometimes reports such edges, the shaders
 * skip them either way. */
static Job Normalized(const Job &in, bool chroma)
{
    Job j = in;
    for (int e = 0; e < (chroma ? 2 : 4); e++) {
        const BYTE *t = chroma ? (e ? j.t : j.b) : &j.t[e];
        int on = 0;
        for (int k = 0; k < (chroma ? 4 : 1); k++) on |= t[k];
        if (!on) {
            if (chroma) j.a[e] = j.a[2 + e] = 0;
            else j.a[e] = j.b[e] = 0;
        }
    }
    return j;
}

static uint32_t MbHash(int mb)
{
    uint32_t x = 2166136261u;
    for (int d = 0; d < 2; d++)
        for (int p = 0; p < 4; p++) {
            Job l = Normalized(g_lj[(d * g_mbs + mb) * 4 + p], false), c = Normalized(g_cj[(d * g_mbs + mb) * 4 + p], true);
            const BYTE *lb = (const BYTE *)&l, *cb = (const BYTE *)&c;
            for (size_t i = 0; i < sizeof(Job); i++)
                x = ((x ^ lb[i]) * 16777619u ^ cb[i]) * 16777619u;
        }
    return x;
}

int gpu_deblock_mb_hashes(uint32_t *out, int max)
{
    if (!g_mem || g_mbs > max)
        return 0;
    for (int mb = 0; mb < g_mbs; mb++)
        out[mb] = MbHash(mb);
    return g_mbs;
}

uint32_t gpu_deblock_hash(void)
{
    uint32_t x = 2166136261u;
    if (!g_mem)
        return 0;
    for (int mb = 0; mb < g_mbs; mb++)
        x = (x ^ MbHash(mb)) * 16777619u;
    return x;
}

static double RunEdges()
{
    Flush(g_mem + g_rec * 4, g_mbs * 80);
    LARGE_INTEGER t0 = Now();
    D3DDevice *d = gfx_begin();
    DWORD colorWrite;
    BeginPasses(d, &colorWrite);
    D3D__NoExtraVerticesInEndExport = FALSE;      /* the CPU reads the result: the export must be complete at the fence */
    Edges(d);
    EndPasses(d, colorWrite);
    DWORD fence = d->InsertFence();
    gfx_end();
    D3DDevice_BlockOnFence(fence);
    double ms = Ms(t0, Now());
    Invalidate(g_mem + g_ljob * 4, (size_t)(g_rec - g_ljob) * 4);
    return ms;
}

static void Add(char *msg, size_t max, size_t *used, const char *fmt, ...)
{
    va_list ap;
    if (*used >= max) return;
    va_start(ap, fmt);
    int n = _vsnprintf(msg + *used, max - *used, fmt, ap);
    va_end(ap);
    *used = n < 0 || (size_t)n >= max - *used ? max : *used + n;
}

static int CompareEdges(char *msg, size_t max, size_t *used)
{
    int wrong = 0;
    for (int mb = 0; mb < g_mbs; mb++) {
        int mx = mb % g_mbw, my = mb / g_mbw, bad = 0;
        for (int k = 0; k < 16; k++) {                  /* luma / chroma, direction, part */
            int c = k >> 3, dir = (k >> 2) & 1, p = k & 3;
            const Job *slot = (const Job *)(g_mem + (c ? g_cjob : g_ljob) * 4) + ((mx + my) * 2 + dir) * g_stepJobs + my * 4 + p;
            Job want = Normalized((c ? g_cj : g_lj)[(dir * g_mbs + mb) * 4 + p], c != 0);
            if (!memcmp(slot, &want, 12) && slot->x == mx && slot->y == my && slot->part == p)
                continue;
            if (!bad++ && wrong < 3 && msg) {
                Add(msg, max, used, "  mb %d,%d %s dir %d part %d: model", mx, my, c ? "chroma" : "luma", dir, p);
                for (int i = 0; i < 12; i++) Add(msg, max, used, " %02x", ((const BYTE *)&want)[i]);
                Add(msg, max, used, " | gpu");
                for (int i = 0; i < 16; i++) Add(msg, max, used, " %02x", ((const BYTE *)slot)[i]);
                Add(msg, max, used, "\n");
                if (!wrong)                             /* the first one: its record and its neighbours' */
                    for (int r = 0; r < 3; r++) {
                        int m = r == 0 ? mb : r == 1 ? (mx ? mb - 1 : mb) : (my ? mb - g_mbw : mb);
                        Add(msg, max, used, "  record %s:", r == 0 ? "mb" : r == 1 ? "left" : "top");
                        for (int i = 0; i < 80; i++) Add(msg, max, used, "%s%02x", i % 4 ? "" : " ", g_mem[g_rec * 4 + m * 80 + i]);
                        Add(msg, max, used, "\n");
                    }
            }
        }
        wrong += bad != 0;
    }
    return wrong;
}

static uint32_t RecordHash()
{
    uint32_t x = 2166136261u;
    const BYTE *r = g_mem + g_rec * 4;
    for (int i = 0; i < g_mbs * 80; i++) x = (x ^ r[i]) * 16777619u;
    return x;
}

/* Test only: runs the edge pass on the jobs FFmpeg filled and compares its slots with the recorded edge tables
 * (12 bytes of each job, normalized, plus its position). Returns the macroblocks that differ; the first ones are
 * described in msg. On a difference the pass runs a second time on the same records. */
int gpu_deblock_check_edges(char *msg, size_t max, double *gpu_ms)
{
    if (!g_mem)
        return -1;
    size_t used = 0;
    msg[0] = 0;
    uint32_t h0 = RecordHash();
    *gpu_ms = RunEdges();
    int wrong = CompareEdges(msg, max, &used);
    if (wrong) {
        uint32_t h1 = RecordHash();
        Invalidate(g_mem + g_rec * 4, g_mbs * 80);    /* test: write back and drop the records' cache lines */
        RunEdges();
        int again = CompareEdges(NULL, 0, &used);
        Add(msg, max, &used, "  second pass after dcbf of the records: %d macroblocks differ; records %s during the check\n",
            again, h0 == h1 ? "unchanged" : "CHANGED");
    }
    return wrong;
}

void gpu_deblock_set_residual(const void *mem, unsigned bytes)
{
    g_resMem = mem;
    g_resBytes = bytes;
    if (mem) {
        XGSetVertexBufferHeader(bytes, 0, 0, 0, &g_resVb);
        XGOffsetResourceAddress(&g_resVb, (void *)mem);
        if (!g_snap && g_mem)
            g_snap = (BYTE *)malloc(g_cjob * 4);
    }
}

void gpu_deblock_set_full(bool full)
{
    g_full = full;
}

bool gpu_deblock_planes(int set, uint8_t *planes[3], int pitch[3], void *tex[3])
{
    if (!g_mem || set < 0 || set >= g_nsets)
        return false;
    int y = g_set[set], at[3] = { y, y + (g_planeU - g_plane), y + (g_planeV - g_plane) };
    for (int k = 0; k < 3; k++) {
        planes[k] = g_pmem + at[k] * 4;
        pitch[k] = (k ? g_pitchC : g_pitchY) * 4;
        tex[k] = &g_setTex[set][k];
    }
    return true;
}

static bool g_early;
void gpu_deblock_slice(GpuJob *job, int ctx, int first, int mbs);

/* This picture's planes and its reference. */
static void SelectPlanes(void)
{
    int du = g_planeU - g_plane;
    if (g_full)
        g_cur = g_job->cur_set < g_nsets ? g_job->cur_set : 0;
    g_plane = g_set[g_cur];
    g_planeU = g_plane + du;
    g_planeV = g_planeU + g_planeC;
}

static bool Sliced(void)
{
    return g_early && g_full && g_resMem && g_gpuEdges && !(gpu_deblock_test & 3);
}

/* The feeder thread (hardware thread 5; thread 0 runs the decoder, which feeds too while it waits): sends each parsed
 * slice's IDCT and MC to the GPU and builds its intra jobs, so the slice threads go on parsing. */
static struct { int tag, first, mbs; } g_feedQ[256];
static volatile long g_feedIn, g_feedClaim, g_feedOut, g_feedQuit;    /* queued, taken, done */
static HANDLE g_feedSem, g_feedDone, g_feedThread;
static CRITICAL_SECTION g_feedLock;
static void FeedSlice(int tag, int first, int mbs);

/* Takes one queued slice and feeds it; false when none is left. */
static bool FeedOne(void)
{
    long c;
    do {
        c = g_feedClaim;
        if (c == g_feedIn)
            return false;
    } while (InterlockedCompareExchange(&g_feedClaim, c + 1, c) != c);
    FeedSlice(g_feedQ[c & 255].tag, g_feedQ[c & 255].first, g_feedQ[c & 255].mbs);
    InterlockedIncrement(&g_feedOut);
    SetEvent(g_feedDone);
    return true;
}

static DWORD WINAPI Feeder(void *)
{
    for (;;) {
        WaitForSingleObject(g_feedSem, INFINITE);
        if (g_feedQuit)
            return 0;
        FeedOne();
    }
}

/* Waits for the queued slices; the calling thread feeds the ones the feeder has not taken yet. */
void gpu_deblock_sync(void)
{
    while (g_feedThread && g_feedOut != g_feedIn)
        if (!FeedOne())
            WaitForSingleObject(g_feedDone, 2);
}

void gpu_deblock_set_early(bool early)
{
    gpu_deblock_sync();
    ff_h264_gpujob_slice_hook = NULL;
    if (g_feedThread) {
        g_feedQuit = 1;
        ReleaseSemaphore(g_feedSem, 1, NULL);
        WaitForSingleObject(g_feedThread, INFINITE);
        CloseHandle(g_feedThread); CloseHandle(g_feedSem); CloseHandle(g_feedDone);
        g_feedThread = NULL;
    }
    g_early = early;
    gpu_idct_early = early;
    ff_h264_gpujob_slice_hook = gpu_deblock_slice;
    if (!early)
        return;
    static bool lockInit;
    if (!lockInit) { InitializeCriticalSection(&g_feedLock); lockInit = true; }
    g_feedIn = g_feedClaim = g_feedOut = g_feedQuit = 0;
    g_feedSem = CreateSemaphore(NULL, 0, 256, NULL);
    g_feedDone = CreateEvent(NULL, FALSE, FALSE, NULL);
    g_feedThread = CreateThread(NULL, 64 * 1024, Feeder, NULL, CREATE_SUSPENDED, NULL);
    if (g_feedThread) {
        XSetThreadProcessor(g_feedThread, 5);
        ResumeThread(g_feedThread);
    }
}

/* The MC jobs of a parsed slice, cnt and fst as McJobsRange; it flushes them and syncs. */
static void SliceMc(Build *b, int first, int mbs, int *cnt, int *fst)
{
    FlushLines(b->job->mbs + first, mbs * 80);
    FlushLines(b->job->refs + first * 4, mbs * 4);
    int bad = 0;
    McJobsRange(b, first, mbs, first * 4, cnt, fst, &bad);
    if (bad)
        InterlockedExchangeAdd(&b->bad, bad), InterlockedExchangeAdd(&b->mcBad, bad);
}

/* Its intra jobs, and the range it is. */
static void SliceIntra(Build *b, int first, int mbs, int *mc)
{
    int maxL, bad = 0, jobs = IntraRange(b, first, mbs, &bad, &maxL);
    if (bad)
        InterlockedExchangeAdd(&b->bad, bad);
    long k = InterlockedIncrement(&b->nRanges) - 1;
    if (k < MAXRANGES) {
        b->range[k][0] = first;
        b->range[k][1] = mbs;
        b->range[k][2] = jobs;
        b->range[k][3] = maxL;
        if (mc)
            b->mc[k] = mc;
    }
}

/* Not the early mode: one thread builds a picture's ranges. */
static void BuildSlice(Build *b, int first, int mbs)
{
    const long k = b->nRanges;
    if (k < MAXRANGES && !b->mc[k])
        b->mc[k] = (int *)malloc(2 * MCK * sizeof(int));
    if (k >= MAXRANGES || !b->mc[k]) {
        b->bad++;
        return;
    }
    SliceMc(b, first, mbs, b->mc[k], b->mc[k] + MCK);
    SliceIntra(b, first, mbs, b->mc[k]);
}

/* A slice is parsed. Early mode (slice thread): its chunks are closed here, the rest goes to the feeder. Frame
 * threads: its lists are built here; gpu_deblock_frame draws them when the picture's turn comes. */
void gpu_deblock_slice(GpuJob *job, int ctx, int first, int mbs)
{
    if (!g_mem || mbs <= 0 || first < 0 || first + mbs > g_mbs)
        return;
    if (!g_early) {
        BuildSlice(&g_build[job - g_jobs], first, mbs);
        return;
    }
    if (!Sliced())
        return;
    int tag = gpu_idct_slice_close(ctx);
    if (!g_feedThread || g_feedIn - g_feedOut >= 255) {
        FeedSlice(tag, first, mbs);
        return;
    }
    EnterCriticalSection(&g_feedLock);  /* several slice threads */
    long k = g_feedIn & 255;
    g_feedQ[k].tag = tag;
    g_feedQ[k].first = first;
    g_feedQ[k].mbs = mbs;
    InterlockedIncrement(&g_feedIn);
    LeaveCriticalSection(&g_feedLock);
    ReleaseSemaphore(g_feedSem, 1, NULL);
}

static void FeedSlice(int tag, int first, int mbs)
{
    int cnt[MCK], fst[MCK];
    SliceMc(g_b, first, mbs, cnt, fst);
    D3DDevice *d = gfx_begin();
    gpu_idct_slice_draw(d, tag);
    DWORD colorWrite;
    BeginPasses(d, &colorWrite);
    Mc(d, false, first * 4, cnt, fst);
    d->InsertFence();                   /* hands the commands to the GPU now */
    EndPasses(d, colorWrite);
    gfx_end();
    SliceIntra(g_b, first, mbs, NULL);  /* while the GPU runs the MC */
}

void gpu_deblock_parsed(int k)
{
    Build *b = &g_build[k];
    b->inJobs = IntraFinish(b);
    FlushLines(b->job->mbs, g_mbs * 88);    /* the records, reference sets and masks */
    __sync();
    b->parsed = true;
}

void gpu_deblock_begin(int k)
{
    if (g_recFence[k])
        D3DDevice_BlockOnFence(g_recFence[k]);  /* the GPU is done with this job's previous picture */
    g_recFence[k] = 0;
    g_build[k].nRanges = g_build[k].bad = g_build[k].mcBad = 0;
    g_build[k].parsed = false;
    g_jobs[k].keep = (g_last >= 0 ? 1u << g_last : 0) | (g_prev >= 0 ? 1u << g_prev : 0) | g_heldMask;
}

void gpu_deblock_select(int k)
{
    g_job = &g_jobs[k];
    g_b = &g_build[k];
    SelectPlanes();
    const int d = g_recOff[k];
    g_rec = g_rec0 + d;
    g_refs = g_refs0 + d;
    g_bmask = g_bmask0 + d;
    g_mcl = g_mcl0 + d;
    g_mcc = g_mcc0 + d;
    g_inj = g_inj0 + d;
}

void gpu_deblock_wait(void)
{
    if (g_mem && g_lastFence)
        D3DDevice_BlockOnFence(g_lastFence);
}

void gpu_deblock_invalidate_planes(int set)
{
    if (g_mem && set >= 0 && set < g_nsets)
        Invalidate(g_pmem + g_set[set] * 4, g_setSize * 4);
}

bool gpu_deblock_open(int width, int height, bool gpu_edges, GpuJob *jobs, int njobs)
{
    gpu_deblock_close();
    QueryPerformanceFrequency(&g_freq);
    g_mbw = (width + 15) / 16;
    g_mbh = (height + 15) / 16;
    if (g_mbw > 255 || g_mbh > ROWS || g_mbh < 4)     /* 4 rows: room for the scratch macroblock */
        return false;
    g_gpuEdges = gpu_edges;
    g_mbs = g_mbw * g_mbh;
    g_w = g_mbw * 16;
    g_h = g_mbh * 16;
    int waves = g_mbw + g_mbh - 1, tiles = (waves + 1) * ROWS + 2, tile0 = ROWS + 1;
    g_steps = waves * 2;
    g_stepJobs = g_mbh * 4;
    /* Elements of 4 bytes: luma tiles, U and V tiles, luma jobs, chroma jobs, Y U V planes. One spare tile and
     * wave in front: the filters read (and write back unchanged) left of column 0 and above row 0. */
    g_lumaBase = tile0 * 64;
    g_cplane = tiles * 16;
    g_chromaBase = tiles * 64 + tile0 * 16;
    g_ljob = tiles * 64 + 2 * g_cplane;
    g_cjob = g_ljob + g_steps * g_stepJobs * 4;
    g_rec = g_cjob + g_steps * g_stepJobs * 4;
    /* Planes start on 4 KB with a 256-byte chroma pitch: they are also read as linear textures. */
    g_refs = g_rec + g_mbs * 20;
    g_bmask = g_refs + g_mbs;
    g_mcl = (g_bmask + g_mbs + 7) & ~7;
    g_mcc = g_mcl + g_mbs * 16 * 4;
    g_pitchY = ((g_w + 255) & ~255) / 4;      /* linear textures: rows on 256 bytes */
    g_pitchC = ((g_w / 2 + 255) & ~255) / 4;
    g_planeC = (g_pitchC * g_h / 2 + 1023) & ~1023;
    g_inj = g_mcc + g_mbs * 8 * 8;
    g_inEnd = (g_inj + g_mbs * 18 * 4 + 1023) & ~1023;
    g_plane = 0;
    g_planeU = g_plane + ((g_pitchY * g_h + 1023) & ~1023);
    g_planeV = g_planeU + g_planeC;
    g_setSize = g_planeV + g_planeC - g_plane;
    /* The planes are their own allocation (g_pmem). Export streams index at most 2^23 elements, so everything the
     * passes export (tiles, edge jobs) lies below g_rec; the shaders' float indices are exact below 2^24. */
    g_maxHeld = njobs > 2 ? 8 : 4;
    g_nsets = 16 + g_maxHeld + (njobs > 2 ? njobs - 3 : 0);     /* frame threads: a picture parsed ahead has its set already */
    for (int k = 0; k < g_nsets; k++)
        g_set[k] = g_plane + k * g_setSize;
    g_cur = 0;
    g_last = g_prev = -1;
    memset(g_held, 0, sizeof(g_held));
    g_heldMask = 0;
    g_planeIn = g_inEnd;                    /* deblocking only (not parse-only): the decoded picture's copy */
    g_planeInU = g_planeIn + (g_planeU - g_plane);
    g_planeInV = g_planeInU + g_planeC;
    g_rec0 = g_rec; g_refs0 = g_refs; g_bmask0 = g_bmask; g_mcl0 = g_mcl; g_mcc0 = g_mcc; g_inj0 = g_inj;
    /* The other sets follow, at multiples of 4 KB from the first. With frame threads (never deblocking only) from
     * g_planeIn on. */
    const int stride = ((g_inEnd - g_rec + 1023) & ~1023) + (g_rec & 1023 ? 1024 : 0);
    int off = ((njobs > 2 ? g_planeIn : g_planeInV + g_planeC) + 1023 & ~1023) - (g_rec & ~1023);
    g_recOff[0] = 0;
    for (int k = 1; k < njobs; k++, off += stride)
        g_recOff[k] = off;
    memset(g_recFence, 0, sizeof(g_recFence));
    g_lastFence = 0;
    g_size = (DWORD)(g_inEnd + g_recOff[njobs - 1]) * 4 + 4096;
    g_mem = (BYTE *)XPhysicalAlloc(g_size, MAXULONG_PTR, 0, PAGE_READWRITE | MEM_LARGE_PAGES);
    g_pmem = (BYTE *)XPhysicalAlloc((DWORD)g_nsets * g_setSize * 4, MAXULONG_PTR, 4096, PAGE_READWRITE);
    if (!g_mem || !g_pmem || g_rec >= 1 << 23 || g_size / 4 > 1 << 24) {
        Release();
        return false;
    }
    memset(g_pmem, 0, (DWORD)g_nsets * g_setSize * 4);
    Flush(g_pmem, (DWORD)g_nsets * g_setSize * 4);
    for (int k = 0; k < g_nsets; k++)
        GPU_SET_MEMEXPORT_STREAM_CONSTANT(&g_scSet[k], g_pmem + g_set[k] * 4, g_setSize - 1, SURFACESWAP_LOW_RED,
                                          GPUSURFACENUMBER_UINTEGER, GPUCOLORFORMAT_8_8_8_8, GPUENDIAN128_8IN32);
    g_lj = (Job *)calloc(2 * g_mbs * 4, sizeof(Job));
    g_cj = (Job *)calloc(2 * g_mbs * 4, sizeof(Job));
    g_count = (int *)calloc(3 * g_steps, sizeof(int));
    g_touched = (BYTE *)calloc(g_mbs, 1);
    g_jobs = g_job = jobs;
    g_njobs = njobs;
    bool ok = true;
    for (int k = 0; k < njobs; k++) {
        GpuJob *j = &jobs[k];
        j->mbs = (GpuJobMb *)(g_mem + (g_rec + g_recOff[k]) * 4);
        j->refs = g_mem + (g_refs + g_recOff[k]) * 4;
        j->bmask = g_mem + (g_bmask + g_recOff[k]) * 4;
        j->sets = g_nsets;
        j->refidx = (BYTE *)calloc(g_mbs, 4);
        j->refidx1 = (BYTE *)calloc(g_mbs, 4);
        j->mv1 = (short *)calloc(g_mbs, 64);
        j->field = (BYTE *)calloc(g_mbs, 1);
        Build *b = &g_build[k];
        b->job = j;
        b->mcl = (short *)(g_mem + (g_mcl + g_recOff[k]) * 4);
        b->mcc = (short *)(g_mem + (g_mcc + g_recOff[k]) * 4);
        b->inj = (short *)(g_mem + (g_inj + g_recOff[k]) * 4);
        b->key = (short *)malloc(g_mbs * 8 * sizeof(short));
        b->cell = (int *)malloc(g_mbs * 17 * sizeof(int));
        b->inTmp = (InJob *)malloc(g_mbs * 18 * sizeof(InJob));
        b->mbLevel = (short *)calloc(g_mbs, sizeof(short));
        ok = ok && j->refidx && j->refidx1 && j->mv1 && j->field && b->key && b->cell && b->inTmp && b->mbLevel;
    }
    g_rowL = (int *)calloc(g_mbs * 64, sizeof(int));
    g_rowC = (int *)calloc(g_mbs * 8, sizeof(int));
    g_mvl = (MbE *)calloc(g_mbs * 16 * 4, sizeof(MbE));
    g_mvc = (MbE *)calloc(2 * g_mbs * 8 * 2, sizeof(MbE));
    g_mhl = (MbE *)calloc(g_mbs * 6, sizeof(MbE));
    g_mhc = (MbE *)calloc(2 * g_mbs * 6, sizeof(MbE));
    if (!ok || !g_rowL || !g_rowC || !g_mvl || !g_mvc || !g_mhl || !g_mhc || !g_lj || !g_cj || !g_count || !g_touched) {
        Release();
        return false;
    }
    memset(g_mem, 0, g_size);
    Flush(g_mem, g_size);
    XGSetVertexBufferHeader(g_size, 0, 0, 0, &g_vb);
    XGOffsetResourceAddress(&g_vb, g_mem);
    GPU_SET_MEMEXPORT_STREAM_CONSTANT(&g_sc, g_mem, (g_size / 4 < 1 << 23 ? g_size / 4 : 1 << 23) - 1,
                                      SURFACESWAP_LOW_RED, GPUSURFACENUMBER_UINTEGER,
                                      GPUCOLORFORMAT_8_8_8_8, GPUENDIAN128_8IN32);
    D3DVERTEXELEMENT9 el[25];
    int n = 0;
    for (int i = 0; i < 4; ++i) {
        D3DVERTEXELEMENT9 e = { 0, (WORD)(i * 4), D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, (BYTE)i };
        el[n++] = e;
    }
    for (int i = 0; i < 16; ++i) {
        D3DVERTEXELEMENT9 e = { 1, (WORD)(i * 4), D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, (BYTE)i };
        el[n++] = e;
    }
    for (int i = 0; i < 4; ++i) {
        D3DVERTEXELEMENT9 e = { 2, (WORD)(i * 4), D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, (BYTE)i };
        el[n++] = e;
    }
    D3DVERTEXELEMENT9 end = D3DDECL_END();
    el[n] = end;
    const DWORD *vs[16] = { g_vs_db_luma_v, g_vs_db_luma_h, g_vs_db_chroma_v, g_vs_db_chroma_h, g_vs_db_luma_vs, g_vs_db_luma_hs,
                            g_vs_gd_tile_luma, g_vs_gd_detile_luma, g_vs_gd_tile_chroma, g_vs_gd_detile_chroma,
                            g_vs_db_edges_v, g_vs_db_edges_h, g_vs_db_luma_vr, g_vs_db_luma_hm, g_vs_db_chroma_vr,
                            g_vs_db_chroma_hm };
    D3DDevice *d = gfx_begin();
    d->CreateVertexDeclaration(el, &g_decl);
    const char *src = "float4 main() : COLOR { return 0; }";
    ID3DXBuffer *code = NULL;
    if (SUCCEEDED(D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", "ps_3_0", 0, &code, NULL, NULL)) && code) {
        d->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &g_ps);
        code->Release();
    }
    ok = g_decl && g_ps;
    for (int i = 0; i < 16; i++)
        ok = SUCCEEDED(d->CreateVertexShader(vs[i], &g_vs[i])) && ok;
    const DWORD *mbvs[4] = { g_vs_db_mbaff_lv, g_vs_db_mbaff_cv, g_vs_db_mbaff_lh, g_vs_db_mbaff_ch };
    for (int i = 0; i < 4; i++)
        ok = SUCCEEDED(d->CreateVertexShader(mbvs[i], &g_mbVs[i])) && ok;
    const DWORD *mvs[14] = { g_vs_dec_mc_luma0, g_vs_dec_mc_luma1, g_vs_dec_mc_luma2, g_vs_dec_mc_luma3, g_vs_dec_mc_luma4,
                             g_vs_dec_mc_luma5, g_vs_dec_mc_chroma, g_vs_dec_mc_chromas, g_vs_dec_mc_lumae0,
                             g_vs_dec_mc_lumae1, g_vs_dec_mc_lumae2, g_vs_dec_mc_lumae3, g_vs_dec_mc_lumae4, g_vs_dec_mc_lumae5 };
    const DWORD *mvsF[14] = { g_vs_dec_mc_luma0_f, g_vs_dec_mc_luma1_f, g_vs_dec_mc_luma2_f, g_vs_dec_mc_luma3_f, g_vs_dec_mc_luma4_f, g_vs_dec_mc_luma5_f, g_vs_dec_mc_chroma_f, g_vs_dec_mc_chromas_f, g_vs_dec_mc_lumae0_f, g_vs_dec_mc_lumae1_f, g_vs_dec_mc_lumae2_f, g_vs_dec_mc_lumae3_f, g_vs_dec_mc_lumae4_f, g_vs_dec_mc_lumae5_f };
    for (int i = 0; i < 14; i++)
        ok = SUCCEEDED(d->CreateVertexShader(mvs[i], &g_mcVs[i])) && SUCCEEDED(d->CreateVertexShader(mvsF[i], &g_mcVsF[i])) && ok;
    D3DVERTEXELEMENT9 mel[5] = {
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 1 },
        { 0, 16, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 2 },
        { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0 },
        D3DDECL_END()
    };
    d->CreateVertexDeclaration(mel, &g_mcDecl);
    ok = g_mcDecl && ok;
    const DWORD *bvs[14] = { g_vs_dec_mcbi_luma0, g_vs_dec_mcbi_luma1, g_vs_dec_mcbi_luma2, g_vs_dec_mcbi_luma3,
                             g_vs_dec_mcbi_luma4, g_vs_dec_mcbi_luma5, g_vs_dec_mcbi_chroma, g_vs_dec_mcbi_chromas,
                             g_vs_dec_mcbi_lumae0, g_vs_dec_mcbi_lumae1, g_vs_dec_mcbi_lumae2, g_vs_dec_mcbi_lumae3,
                             g_vs_dec_mcbi_lumae4, g_vs_dec_mcbi_lumae5 };
    const DWORD *bvsF[14] = { g_vs_dec_mcbi_luma0_f, g_vs_dec_mcbi_luma1_f, g_vs_dec_mcbi_luma2_f, g_vs_dec_mcbi_luma3_f, g_vs_dec_mcbi_luma4_f, g_vs_dec_mcbi_luma5_f, g_vs_dec_mcbi_chroma_f, g_vs_dec_mcbi_chromas_f, g_vs_dec_mcbi_lumae0_f, g_vs_dec_mcbi_lumae1_f, g_vs_dec_mcbi_lumae2_f, g_vs_dec_mcbi_lumae3_f, g_vs_dec_mcbi_lumae4_f, g_vs_dec_mcbi_lumae5_f };
    for (int i = 0; i < 14; i++)
        ok = SUCCEEDED(d->CreateVertexShader(bvs[i], &g_biVs[i])) && SUCCEEDED(d->CreateVertexShader(bvsF[i], &g_biVsF[i])) && ok;
    D3DVERTEXELEMENT9 bel[7] = {
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 1 },
        { 0, 16, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 2 },
        { 0, 24, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 3 },
        { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0 },
        { 2, 0, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    d->CreateVertexDeclaration(bel, &g_biDecl);
    ok = g_biDecl && ok;
    const DWORD *ivs[IN_SHADERS] = {
        g_vs_dec_i16_m0, g_vs_dec_i16_m1, g_vs_dec_i16_m2, g_vs_dec_i16_m3, g_vs_dec_i16_m4, g_vs_dec_i16_m5, g_vs_dec_i16_m6,
        g_vs_dec_i8_m0, g_vs_dec_i8_m1, g_vs_dec_i8_m2, g_vs_dec_i8_m3, g_vs_dec_i8_m4, g_vs_dec_i8_m5, g_vs_dec_i8_m6,
        g_vs_dec_i8_m7, g_vs_dec_i8_m8, g_vs_dec_i8_m9, g_vs_dec_i8_m10, g_vs_dec_i8_m11,
        g_vs_dec_c8_m0, g_vs_dec_c8_m1, g_vs_dec_c8_m2, g_vs_dec_c8_m3, g_vs_dec_c8_m4, g_vs_dec_c8_m5, g_vs_dec_c8_m6,
        g_vs_dec_i4_m0, g_vs_dec_i4_m1, g_vs_dec_i4_m2, g_vs_dec_i4_m3, g_vs_dec_i4_m4, g_vs_dec_i4_m5, g_vs_dec_i4_m6, g_vs_dec_i4_m7, g_vs_dec_i4_m8, g_vs_dec_i4_m9, g_vs_dec_i4_m10, g_vs_dec_i4_m11 };
    const DWORD *ivsF[IN_SHADERS] = { g_vs_dec_i16_m0_f, g_vs_dec_i16_m1_f, g_vs_dec_i16_m2_f, g_vs_dec_i16_m3_f, g_vs_dec_i16_m4_f, g_vs_dec_i16_m5_f, g_vs_dec_i16_m6_f, g_vs_dec_i8_m0_f, g_vs_dec_i8_m1_f, g_vs_dec_i8_m2_f, g_vs_dec_i8_m3_f, g_vs_dec_i8_m4_f, g_vs_dec_i8_m5_f, g_vs_dec_i8_m6_f, g_vs_dec_i8_m7_f, g_vs_dec_i8_m8_f, g_vs_dec_i8_m9_f, g_vs_dec_i8_m10_f, g_vs_dec_i8_m11_f, g_vs_dec_c8_m0_f, g_vs_dec_c8_m1_f, g_vs_dec_c8_m2_f, g_vs_dec_c8_m3_f, g_vs_dec_c8_m4_f, g_vs_dec_c8_m5_f, g_vs_dec_c8_m6_f, g_vs_dec_i4_m0_f, g_vs_dec_i4_m1_f, g_vs_dec_i4_m2_f, g_vs_dec_i4_m3_f, g_vs_dec_i4_m4_f, g_vs_dec_i4_m5_f, g_vs_dec_i4_m6_f, g_vs_dec_i4_m7_f, g_vs_dec_i4_m8_f, g_vs_dec_i4_m9_f, g_vs_dec_i4_m10_f, g_vs_dec_i4_m11_f };
    for (int i = 0; i < IN_SHADERS; i++)
        ok = SUCCEEDED(d->CreateVertexShader(ivs[i], &g_inVs[i])) && SUCCEEDED(d->CreateVertexShader(ivsF[i], &g_inVsF[i])) && ok;
    D3DVERTEXELEMENT9 iel[4] = {
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0 },
        { 2, 0, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    d->CreateVertexDeclaration(iel, &g_inDecl);
    ok = g_inDecl && ok;
    gfx_end();
    for (int i = 0; i < g_nsets * 3; i++) {
        int set = i / 3, k = i % 3, at = g_set[set] + (k == 0 ? 0 : k == 1 ? g_planeU - g_plane : g_planeV - g_plane);
        IDirect3DTexture9 *t = &g_setTex[set][k];
        XGSetTextureHeader(k ? g_w / 2 : g_w, k ? g_h / 2 : g_h, 1, 0, D3DFMT_LIN_L8, 0, 0, XGHEADER_CONTIGUOUS_MIP_OFFSET, 0,
                           t, NULL, NULL);
        XGOffsetResourceAddress(t, g_pmem + at * 4);
        XGTEXTURE_DESC desc;
        XGGetTextureDesc(t, 0, &desc);
        ok = desc.RowPitch == (UINT)(k ? g_pitchC : g_pitchY) * 4 && ok;
    }
    if (!ok) {
        Release();
        return false;
    }
    ff_h264_gpujob_tables(g_tables);
    if (!g_gpuEdges)
        ff_h264_deblock_hook = Hook;
    ff_h264_deblock_mbaff = MbaffHook;
    return true;
}

void gpu_deblock_close(void)
{
    ff_h264_deblock_hook = NULL;
    ff_h264_deblock_mbaff = NULL;
    if (g_mem) {
        D3DDevice *d = gfx_begin();
        d->SetVertexShader(NULL);       /* the device must not keep our shaders and buffers bound after Release */
        d->SetPixelShader(NULL);
        d->SetVertexDeclaration(NULL);
        for (int i = 0; i < 4; i++) { d->SetStreamSource(i, NULL, 0, 0); d->SetTexture(i, NULL); }
        DWORD fence = d->InsertFence();
        gfx_end();
        D3DDevice_BlockOnFence(fence);  /* nothing of ours may still run on the GPU */
    }
    Release();
}

int gpu_deblock_hold(int set, int delta)
{
    if (!g_mem || set < 0 || set >= g_nsets || (delta < 0 && !g_held[set]))
        return -1;
    if (delta > 0 && !g_held[set]) {
        int n = 0;
        for (unsigned m = g_heldMask; m; m &= m - 1)
            n++;
        if (n >= g_maxHeld)
            return -1;
    }
    g_held[set] += delta;
    g_heldMask = g_held[set] ? g_heldMask | 1u << set : g_heldMask & ~(1u << set);
    return 0;
}

void gpu_deblock_show(int set)
{
    if (set < 0 || set >= g_nsets || set == g_last)
        return;
    g_prev = g_last;
    g_last = set;
}

void gpu_deblock_drop_last(void)
{
    if (g_last < 0)
        return;
    if (!g_full)
        g_cur = g_last;
    g_last = g_prev;
    g_prev = -1;
}

void gpu_deblock_discard(void)
{
    if (!g_mem)
        return;
    memset(g_lj, 0, 2 * g_mbs * 4 * sizeof(Job));
    memset(g_cj, 0, 2 * g_mbs * 4 * sizeof(Job));
    memset(g_touched, 0, g_mbs);
}

int gpu_deblock_mc_bad;             /* diagnostics: the last picture's quadrants with more than one vector */
const BYTE *gpu_deblock_dbg_rec;    /* diagnostics: the last picture's records (80 bytes per macroblock) */
const BYTE *gpu_deblock_dbg_refidx; /* and its list 0 reference indexes (4 per macroblock) */

bool gpu_deblock_frame(struct gpu_deblock_times *t)
{
    memset(t, 0, sizeof(*t));
    if (!g_mem || !g_job->pictures)
        return false;
    SelectPlanes();
    uint8_t *planes[3] = { ff_h264_deblock_plane[0], ff_h264_deblock_plane[1], ff_h264_deblock_plane[2] };
    int linesize[3] = { ff_h264_deblock_linesize[0], ff_h264_deblock_linesize[1], ff_h264_deblock_linesize[1] };
    LARGE_INTEGER t0 = Now();
    g_useMask = g_full && g_job->has_b;
    if (g_b->parsed)
        ;                                       /* gpu_deblock_parsed flushed them */
    else if (g_gpuEdges)
        FlushLines(g_mem + g_rec * 4, g_mbs * 88);  /* the records and reference sets; CopyIn's Flush syncs */
    else
        BuildJobs(&t->luma_jobs, &t->chroma_jobs);
    LARGE_INTEGER t1 = Now();
    t->jobs_ms = Ms(t0, t1);
    if (!g_gpuEdges && !t->luma_jobs && !t->chroma_jobs)
        return true;
    bool full = g_full && g_resMem && g_gpuEdges;
    bool mbDb = false;
    const bool noDb = g_full && g_gpuEdges && g_resMem && !g_job->deblock;  /* no slice filters */
    if (g_mbaffDb) {                        /* MBAFF: the recorded edges -> job lists, the tables cleared */
        const int waves = g_mbw + g_mbh / 2 - 1, max = 56 * g_mbs;
        if (!g_mbJob) {
            g_mbJob = (BYTE *)XPhysicalAlloc(max * 16, MAXULONG_PTR, 0, PAGE_READWRITE | MEM_LARGE_PAGES);
            g_mbFirst = (int *)malloc((waves * 8 + 1) * sizeof(int));
            if (g_mbJob) {
                XGSetVertexBufferHeader(max * 16, 0, 0, 0, &g_mbVb);
                XGOffsetResourceAddress(&g_mbVb, g_mbJob);
            }
        }
        if (g_mbFence)
            D3DDevice_BlockOnFence(g_mbFence);
        if (g_mbJob && g_mbFirst && MbaffBuild(false) <= max) {
            FlushLines(g_mbJob, MbaffBuild(true) * 16);
            __sync();
            mbDb = true;
        }
        memset(g_mvl, 0, g_mbs * 16 * 4 * sizeof(MbE));
        memset(g_mvc, 0, 2 * g_mbs * 8 * 2 * sizeof(MbE));
        memset(g_mhl, 0, g_mbs * 6 * sizeof(MbE));
        memset(g_mhc, 0, 2 * g_mbs * 6 * sizeof(MbE));
        g_mbaffDb = false;
        if (!mbDb)
            t->in_bad++;                    /* no memory: the picture is not built */
    }
    if (!full)
        CopyIn(planes, linesize);
    LARGE_INTEGER t2 = Now();
    D3DDevice *d = gfx_begin();
    DWORD colorWrite;
    BeginPasses(d, &colorWrite);
    if ((gpu_deblock_test & 2) && g_resMem)
        D3D__NoExtraVerticesInEndExport = FALSE;  /* test: the CPU reads the tiles after the copy and the MC */
    LARGE_INTEGER ts = t2;
    bool sliced = Sliced();                /* the slices ran their IDCT and MC (gpu_deblock_slice) */
    bool edgesInMc = g_gpuEdges && g_resMem && !(gpu_deblock_test & 3) && !sliced;
    if (g_gpuEdges && !edgesInMc)
        Edges(d);
    t->stage_ms[0] = Stage(d, &ts);
    if (!full)
        Copy(d, true);
    t->stage_ms[1] = Stage(d, &ts);
    if (g_resMem && g_gpuEdges) {
        bool test = (gpu_deblock_test & 2) && g_snap && !full;
        if (test) {
            WaitTiles(d);
            memcpy(g_snap, g_mem, g_cjob * 4);
            const Rec *rec = (const Rec *)(g_mem + g_rec * 4);
            (void)rec;
            for (int mb = 0; mb < g_mbs; mb++) {           /* poison: a block the GPU skips cannot pass */
                int tile = (mb % g_mbw + mb / g_mbw) * ROWS + mb / g_mbw;
                memset(g_mem + (g_lumaBase + tile * 64) * 4, 0xA5, 256);
                memset(g_mem + (g_chromaBase + tile * 16) * 4, 0xA5, 64);
                memset(g_mem + (g_chromaBase + g_cplane + tile * 16) * 4, 0xA5, 64);
            }
            Flush(g_mem, g_cjob * 4);
        }
        LARGE_INTEGER j0 = Now();
        if (!sliced && !g_b->parsed)
            BuildSlice(g_b, 0, g_mbs);
        t->mcjobs_ms = Ms(j0, Now());
        gpu_deblock_mc_bad = g_b->mcBad;
        gpu_deblock_dbg_rec = g_mem + g_rec * 4;
        gpu_deblock_dbg_refidx = g_job->refidx;
        bool early = !(gpu_deblock_test & 3);   /* the GPU runs the MC while the CPU builds the intra jobs */
        if (early && !sliced) {
            for (int k = 0; k < g_b->nRanges && k < MAXRANGES; k++)
                Mc(d, edgesInMc && !k, g_b->range[k][0] * 4, g_b->mc[k], g_b->mc[k] + MCK);
            d->InsertFence();
        }
        t->in_jobs = g_b->parsed ? g_b->inJobs : IntraFinish(g_b);
        t->in_bad += g_b->bad;
        t->in_levels = g_b->inLevels;
        LARGE_INTEGER m0 = Now();
        t->recjobs_ms = Ms(j0, m0);
        ts = m0;
        if (!early && !sliced)
            Mc(d, edgesInMc, 0, g_b->mc[0], g_b->mc[0] + MCK);
        if (!test) t->mc_ms = Stage(d, &ts);
        if ((gpu_deblock_test & 3) || noDb)   /* own passes for the tests, the stage profile, no deblocking (else in
                                                  StepsFixed) */
            Intra(d);
        if (!test) t->in_ms = Stage(d, &ts);
        if (test) {
            WaitTiles(d);
            t->mc_ms = Ms(m0, Now());
            for (int mb = 0; mb < g_mbs; mb++) {
                int mx = mb % g_mbw, my = mb / g_mbw, tile = (mx + my) * ROWS + my;
                const BYTE *a[3] = { g_mem + (g_lumaBase + tile * 64) * 4, g_mem + (g_chromaBase + tile * 16) * 4,
                                     g_mem + (g_chromaBase + g_cplane + tile * 16) * 4 };
                int n[3] = { 256, 64, 64 }, bad = 0;
                for (int p = 0; p < 3; p++)
                    for (int i = 0; i < n[p]; i++)
                        bad += a[p][i] != g_snap[a[p] - g_mem + i];
                if (bad && !t->mc_wrong)
                    t->mc_first = mb;
                t->mc_wrong += bad;
            }
        }
        ts = Now();
    }
    t->steps = noDb ? 0 : g_gpuEdges ? StepsFixed(d, g_resMem && !(gpu_deblock_test & 3)) : Steps(d);
    t->stage_ms[2] = Stage(d, &ts);
    D3D__NoExtraVerticesInEndExport = FALSE;      /* the CPU reads the planes: the export must be complete at the fence */
    if (mbDb)
        MbaffSteps(d);
    Copy(d, false, mbDb || noDb ? 0 : g_gpuEdges ? g_mbh - 2 : 0);  /* StepsFixed copied the rows above */
    t->stage_ms[3] = Stage(d, &ts);
    EndPasses(d, colorWrite);
    DWORD fence = d->InsertFence();
    gfx_end();
    g_recFence[g_job - g_jobs] = g_lastFence = fence;
    if (mbDb)
        g_mbFence = fence;
    if (!full || gpu_deblock_test)          /* full decoding: the display and the next passes follow on the GPU */
        D3DDevice_BlockOnFence(fence);
    LARGE_INTEGER t3 = Now();
    if (!full)
        CopyOut(planes, linesize);
    LARGE_INTEGER t4 = Now();
    t->jobs_ms = Ms(t0, t1);
    t->copy_in_ms = Ms(t1, t2);
    t->gpu_ms = Ms(t2, t3);
    t->copy_out_ms = Ms(t3, t4);
    if (!g_full) {                          /* parse-only mode: gpu_deblock_show */
        g_prev = g_last;
        g_last = g_cur;
        g_cur = (g_cur + 1) % 3;
    }
    return true;
}
