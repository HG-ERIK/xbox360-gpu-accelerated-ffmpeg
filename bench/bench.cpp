/* Bench: decodes game:\clip.h264 with plain FFmpeg and with the GPU path, checks that every GPU picture is
 * identical to FFmpeg's (deblocking on, C loop filter) and writes the times per picture to game:\bench.txt.
 *
 * Rows (each RUNS times over the whole clip, 4 slice threads):
 *   FFmpeg            software decoding with deblocking; its output is the reference
 *   FFmpeg fast       FFmpeg's fast mode without deblocking (output differs by design, not compared)
 *   GPU check         x360hw: parse time, then the wait until the GPU has finished the picture; compared
 *   GPU overlapped    x360hw without waiting: the CPU parses the next picture while the GPU builds this one
 * With game:\list.txt (one file name in game:\ per line) it checks each listed clip instead: one FFmpeg run as the
 * reference, one GPU check run. game:\opts.txt (optional) sets the options of every decoder: low_delay,
 * skip=all|nonkey|bidir|nonref (skip_loop_filter), hold=1..4, 8 with frames= (the check run holds that many pictures and checks
 * each again when it releases it). */
#include "../examples/common/app.h"

#define RUNS 3
#include "libavcodec/h264_gpujob.h"
extern long x360hw_bad;   /* why the last picture was not built (0: the GPU job builder) */
void gpu_deblock_invalidate_planes(int set);
static int hold_n;
extern const BYTE *gpu_deblock_dbg_rec;
extern const BYTE *gpu_deblock_dbg_refidx;
extern int gpu_deblock_mc_bad;                 /* of these: sub-8x8 motion (else intra) */
static int runs = RUNS;
#define DRAIN 20                /* empty packets after the clip: the pictures still held for display order */

static uint32_t *ref_hash;
static int ref_count;
static uint32_t *yuv_hash;      /* list mode: the conformance reference YUV (game:\<clip>.yuv) per picture; assumes
                                   FFmpeg outputs all of them, in order */
static int yuv_count;
#define KEEP 16                 /* FFmpeg's first pictures kept for diff_detail */
static int16_t *ref_mv[KEEP];   /* FFmpeg's motion vectors of the kept pictures (list 0, 4x4 blocks) */
static uint8_t *ref_pic[KEEP];
static char ref_type[KEEP];

/* FNV-1a over the visible part of the three planes. */
static uint32_t hash_planes(uint8_t *const data[3], const int pitch[3], int w, int h)
{
    uint32_t x = 2166136261u;
    for (int p = 0; p < 3; p++) {
        int pw = p ? w / 2 : w, ph = p ? h / 2 : h;
        for (int y = 0; y < ph; y++) {
            const uint8_t *r = data[p] + y * pitch[p];
            for (int i = 0; i < pw; i++)
                x = (x ^ r[i]) * 16777619u;
        }
    }
    return x;
}

struct stats {
    double sum, max;
    int n;
    void add(double v) { sum += v; if (v > max) max = v; n++; }
    double avg() const { return n ? sum / n : 0; }
};

static void row_software(const app_clip *clip, bool fast, bool reference)
{
    stats dec = { 0 };
    int bad = 0, errors = 0, yuv_bad = 0, yuv_first = -1;
    AVFrame *f = avcodec_alloc_frame();
    for (int run = 0; run < runs; run++) {
        AVCodecContext *c = app_open_software(fast);
        int out = 0;
        for (int i = 0; c && i < clip->count + DRAIN; i++) {
            AVPacket pkt;
            int got = 0;
            app_packet(clip, i, &pkt);
            LARGE_INTEGER t0 = app_now();
            int r = avcodec_decode_video2(c, f, &got, &pkt);
            dec.add(app_ms(t0, app_now()));
            if (r < 0) { errors++; continue; }
            if (!got) continue;
            if (reference && run == 0) {
                ref_hash[out] = hash_planes(f->data, f->linesize, clip->width, clip->height);
                if (out < yuv_count && ref_hash[out] != yuv_hash[out] && yuv_bad++ == 0)
                    yuv_first = out;
                ref_count = out + 1;
                if (out < KEEP && (ref_pic[out] = (uint8_t *)malloc(clip->width * clip->height * 3 / 2)) != NULL) {
                    uint8_t *d = ref_pic[out];
                    for (int p = 0; p < 3; p++) {
                        int pw = p ? clip->width / 2 : clip->width, ph = p ? clip->height / 2 : clip->height;
                        for (int y = 0; y < ph; y++, d += pw)
                            memcpy(d, f->data[p] + y * f->linesize[p], pw);
                    }
                    ref_type[out] = av_get_picture_type_char(f->pict_type);
                    int n = (clip->width / 4 + 1) * (clip->height / 4);
                    if (f->motion_val[0] && (ref_mv[out] = (int16_t *)malloc(n * 4)) != NULL)
                        memcpy(ref_mv[out], f->motion_val[0], n * 4);
                }
            } else if (reference && ref_hash[out] != hash_planes(f->data, f->linesize, clip->width, clip->height))
                bad++;                          /* FFmpeg not repeatable: the reference is not usable */
            out++;
        }
        app_close_software(&c);
    }
    avcodec_free_frame(&f);
    app_log("%-16s decode %6.2f ms avg, %6.2f max | access units %d, errors %d%s\n", fast ? "FFmpeg fast" : "FFmpeg",
            dec.avg(), dec.max, clip->count, errors, reference && bad ? ", REFERENCE NOT REPEATABLE" : "");
    if (reference && yuv_count)
        app_log("FFmpeg vs YUV    %d of %d pictures differ (first %d)\n", yuv_bad, yuv_count, yuv_first);
}

/* The first GPU picture that differs (one of the first KEEP): the macroblocks that differ and the first differing
 * pixel of each plane, against FFmpeg's saved picture. */
static void diff_detail(const app_clip *clip, int index, const X360HwPicture *pic)
{
    if (index >= KEEP || !ref_pic[index])
        return;
    int w = clip->width, h = clip->height, bad[3] = { 0 }, fx[3] = { -1, -1, -1 }, fy[3] = { -1, -1, -1 };
    for (int p = 0; p < 3; p++) {
        int s = p ? 8 : 16, pw = p ? w / 2 : w, ph = p ? h / 2 : h;
        const uint8_t *r = ref_pic[index] + (p ? w * h + (p - 1) * (w / 2) * (h / 2) : 0);
        for (int my = 0; my < ph / s; my++)
            for (int mx = 0; mx < pw / s; mx++) {
                bool d = false;
                for (int y = 0; y < s; y++)
                    for (int x = 0; x < s; x++)
                        if (r[(my * s + y) * pw + mx * s + x] != pic->data[p][(my * s + y) * pic->pitch[p] + mx * s + x]) {
                            if (!d && fx[p] < 0) { fx[p] = mx * s + x; fy[p] = my * s + y; }
                            d = true;
                        }
                bad[p] += d;
            }
    }
    app_log("first mismatch: picture %d type %c, macroblocks differing Y %d U %d V %d, first pixel Y (%d,%d) "
            "U (%d,%d) V (%d,%d)\n", index, ref_type[index], bad[0], bad[1], bad[2], fx[0], fy[0], fx[1], fy[1], fx[2], fy[2]);
    if (fx[0] >= 0)                               /* the first differing luma macroblock: GPU - FFmpeg per pixel */
        for (int y = fy[0] & ~15; y < (fy[0] & ~15) + 16; y++) {
            char line[16 * 4 + 1];
            for (int x = 0; x < 16; x++) {
                int X = (fx[0] & ~15) + x;
                sprintf(line + 4 * x, "%4d", pic->data[0][y * pic->pitch[0] + X] - ref_pic[index][y * w + X]);
            }
            app_log("  %s\n", line);
        }
    if (fx[0] >= 0)                               /* that row, GPU and FFmpeg values, and FFmpeg's row above */
        for (int k = 0; k < 3; k++) {
            int y = fy[0] - (k == 2 && fy[0] > 0);
            char line[16 * 4 + 1];
            for (int x = 0; x < 16; x++) {
                int X = (fx[0] & ~15) + x;
                sprintf(line + 4 * x, "%4d", k ? ref_pic[index][y * w + X] : pic->data[0][y * pic->pitch[0] + X]);
            }
            app_log("  %s %s\n", k == 0 ? "gpu" : k == 1 ? "ref" : "up ", line);
        }
    if (fx[0] < 0 && fx[1] >= 0)                  /* chroma only: Cb GPU - FFmpeg, 16x16 from the first block */
        for (int y = fy[1] & ~7; y < (fy[1] & ~7) + 16 && y < h / 2; y++) {
            char line[16 * 4 + 1] = "";
            const uint8_t *r = ref_pic[index] + w * h;
            for (int x = 0; x < 16 && (fx[1] & ~7) + x < w / 2; x++) {
                int X = (fx[1] & ~7) + x;
                sprintf(line + 4 * x, "%4d", pic->data[1][y * pic->pitch[1] + X] - r[y * (w / 2) + X]);
            }
            app_log("  %s\n", line);
        }
    if (fx[0] >= 0 && ref_mv[index] && gpu_deblock_dbg_rec) {   /* that macroblock's list 0 vectors: FFmpeg | record */
        int mx = fx[0] / 16, my = fy[0] / 16, st = w / 4;
        const int16_t *rm = (const int16_t *)(gpu_deblock_dbg_rec + 80 * (my * (w / 16) + mx) + 16);
        for (int y = 0; y < 4; y++) {
            const int16_t *fm = ref_mv[index] + 2 * ((my * 4 + y) * st + mx * 4);
            app_log("  mv %d,%d %d,%d %d,%d %d,%d | %d,%d %d,%d %d,%d %d,%d\n", fm[0], fm[1], fm[2], fm[3], fm[4], fm[5],
                    fm[6], fm[7], rm[8 * y], rm[8 * y + 1], rm[8 * y + 2], rm[8 * y + 3], rm[8 * y + 4], rm[8 * y + 5],
                    rm[8 * y + 6], rm[8 * y + 7]);
        }
        const uint8_t *ri = gpu_deblock_dbg_refidx + 4 * (my * (w / 16) + mx);
        const BYTE *rc = gpu_deblock_dbg_rec + 80 * (my * (w / 16) + mx);
        app_log("  ref %d %d %d %d, intra %d t8 %d qp %d nnz %04x coded %04x %04x\n", ri[0], ri[1], ri[2], ri[3], rc[0], rc[1],
                rc[2], *(const WORD *)(rc + 8), *(const WORD *)(rc + 12), *(const WORD *)(rc + 14));
    }
    for (int my = 0; my < h / 16; my++) {        /* map: luma macroblocks that differ (max difference 1-9, + more) */
        char row[256];
        int n = 0;
        for (int mx = 0; mx < w / 16 && n < 250; mx++) {
            int m = 0;
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++) {
                    int v = ref_pic[index][(my * 16 + y) * w + mx * 16 + x] - pic->data[0][(my * 16 + y) * pic->pitch[0] + mx * 16 + x];
                    if (v < 0) v = -v;
                    if (v > m) m = v;
                }
            row[n++] = m == 0 ? '.' : m < 10 ? (char)('0' + m) : '+';
        }
        row[n] = 0;
        app_log("%s\n", row);
    }
}


/* The 99th percentile and the three slowest access units (run, index, ms, bytes) of the n times. */
static void slowest(const app_clip *clip, const float *ms, int n, int per, const char *row)
{
    if (!ms || !n)
        return;
    float *s = (float *)malloc(n * sizeof(float));
    if (!s)
        return;
    memcpy(s, ms, n * sizeof(float));
    for (int i = 1; i < n; i++) {               /* insertion sort: a few thousand values */
        float v = s[i];
        int j = i;
        for (; j > 0 && s[j - 1] > v; j--)
            s[j] = s[j - 1];
        s[j] = v;
    }
    int top[3] = { -1, -1, -1 };
    for (int i = 0; i < n; i++)
        for (int k = 0; k < 3; k++)
            if (top[k] < 0 || ms[i] > ms[top[k]]) {
                for (int m = 2; m > k; m--)
                    top[m] = top[m - 1];
                top[k] = i;
                break;
            }
    app_log("%-16s p99 %6.2f ms | slowest:", row, s[(n * 99) / 100]);
    for (int k = 0; k < 3 && top[k] >= 0; k++) {
        int au = top[k] % per;
        app_log(" run %d unit %d %.2f ms %d bytes;", top[k] / per, au, ms[top[k]], au < clip->count ? clip->size[au] : 0);
    }
    app_log("\n");
    free(s);
}

static void row_gpu(const app_clip *clip, bool check)
{
    stats parse = { 0 }, wait = { 0 }, total = { 0 };
    int bad = 0, first_bad = -1, unsupported = -1, errors = 0, out = 0, per = clip->count + DRAIN, n = 0;
    int gyuv_bad = 0, gyuv_first = -1, nheld = 0, held_out[8], held_bad = 0;
    X360HwPicture *held[8];
    float *ms = (float *)calloc(runs * per, sizeof(float));    /* parse time of every access unit, every run */
    AVFrame *f = avcodec_alloc_frame();
    for (int run = 0; run < runs && unsupported < 0; run++) {
        AVCodecContext *c = app_open_software(false);
        if (!c || !f) { app_log("decoder could not open\n"); return; }
        c->get_format = x360hw_get_format;
        out = 0;
        LARGE_INTEGER start = app_now();
        for (int i = 0; i < clip->count + DRAIN; i++) {
            AVPacket pkt;
            int got = 0;
            app_packet(clip, i, &pkt);
            LARGE_INTEGER t0 = app_now();
            int r = avcodec_decode_video2(c, f, &got, &pkt);
            LARGE_INTEGER t1 = app_now();
            if (i < clip->count)            /* the drain calls only hand out held pictures */
                parse.add(app_ms(t0, t1));
            if (ms) ms[run * per + i] = (float)app_ms(t0, t1);
            n = run * per + i + 1;
            if (r == AVERROR_PATCHWELCOME) { unsupported = i; break; }
            if (r < 0) { errors++; continue; }
            if (!got) continue;
            if (f->format != AV_PIX_FMT_X360) { app_log("GPU decoder not used: FFmpeg returned plain pictures\n"); unsupported = i; break; }
            if (check) {
                const X360HwPicture *pic = (const X360HwPicture *)f->data[3];
                x360hw_wait(f);
                wait.add(app_ms(t1, app_now()));
                uint32_t hg = hash_planes(pic->data, pic->pitch, clip->width, clip->height);
                if (out < yuv_count && hg != yuv_hash[out] && gyuv_bad++ == 0)
                    gyuv_first = out;
                if (out >= ref_count || ref_hash[out] != hg) {
                    bad++;
                    if (first_bad < 0) {
                        first_bad = out;
                        diff_detail(clip, out, pic);
                    }
                }
                if (hold_n && nheld == hold_n) {        /* the oldest held picture: unchanged? then release it */
                    X360HwPicture *p = held[0];
                    for (int k = 0; k < GJ_MAXSETS; k++)
                        if (ff_h264_gpujob_frames[k] == p)
                            gpu_deblock_invalidate_planes(k);
                    held_bad += ref_hash[held_out[0]] != hash_planes(p->data, p->pitch, clip->width, clip->height);
                    x360hw_frame_release(p);
                    memmove(held, held + 1, --nheld * sizeof(held[0]));
                    memmove(held_out, held_out + 1, nheld * sizeof(held_out[0]));
                }
                if (hold_n && out < ref_count) {
                    held[nheld] = x360hw_frame_hold(f);
                    if (!held[nheld])
                        held_bad++;
                    else
                        held_out[nheld++] = out;
                }
            }
            out++;
        }
        x360hw_wait(NULL);
        while (nheld)
            x360hw_frame_release(held[--nheld]);
        if (out) total.add(app_ms(start, app_now()) / out);
        x360hw_close(&c);
    }
    slowest(clip, ms, n, per, check ? "GPU check" : "GPU overlapped");
    free(ms);
    avcodec_free_frame(&f);
    if (unsupported >= 0) {
        app_log("%-16s access unit %d uses a feature the GPU path does not support yet (bits %lx, sub8x8 %d)\n",
                check ? "GPU check" : "GPU overlapped", unsupported, x360hw_bad, gpu_deblock_mc_bad);
        return;
    }
    if (check)
        app_log("GPU check        parse %6.2f ms avg, %6.2f max | GPU wait after parse %6.2f avg, %6.2f max | "
                "pictures %d, errors %d, MISMATCHES %d (first %d)\n",
                parse.avg(), parse.max, wait.avg(), wait.max, out, errors, bad, first_bad);
    if (check && hold_n)
        app_log("GPU check        held %d pictures at a time: %d changed or not held\n", hold_n, held_bad);
    if (check && yuv_count)
        app_log("GPU vs YUV       %d of %d pictures differ (first %d)\n", gyuv_bad, yuv_count, gyuv_first);
    else
        app_log("GPU overlapped   parse %6.2f ms avg, %6.2f max | wall time per picture %6.2f ms\n",
                parse.avg(), parse.max, total.avg());
}

void __cdecl main()
{
    app_clip clip;
    app_log_file = fopen("game:\\bench.txt", "w");
    if (!app_init_display()) { app_log("no display\n"); return; }
    av_log_set_level(AV_LOG_QUIET);         /* damaged clips: thousands of lines */
    x360hw_allow_interlaced(1);             /* the bench tests the GPU path on interlaced clips too */
    app_cpu_dsp();
    if (FILE *o = fopen("game:\\opts.txt", "r")) {
        char w[32];
        while (fscanf(o, "%31s", w) == 1) {
            if (!strcmp(w, "low_delay")) app_flags |= CODEC_FLAG_LOW_DELAY;
            else if (!strcmp(w, "skip=all")) app_skip_lf = AVDISCARD_ALL;
            else if (!strcmp(w, "skip=nonkey")) app_skip_lf = AVDISCARD_NONKEY;
            else if (!strcmp(w, "skip=bidir")) app_skip_lf = AVDISCARD_BIDIR;
            else if (!strcmp(w, "skip=nonref")) app_skip_lf = AVDISCARD_NONREF;
            else if (!strncmp(w, "frames=", 7)) app_frame_threads = atoi(w + 7);
            else if (!strncmp(w, "hold=", 5)) hold_n = atoi(w + 5) < 1 ? 0 : atoi(w + 5) > 8 ? 8 : atoi(w + 5);
            app_log("option %s\n", w);
        }
        fclose(o);
    }
    if (FILE *list = fopen("game:\\list.txt", "r")) {
        char name[128], path[160];
        runs = 1;
        while (fscanf(list, "%127s", name) == 1) {
            sprintf(path, "game:\\%s", name);
            app_log("== %s\n", name);
            if (!app_load_clip(path, &clip) || !app_probe_size(&clip)) {
                app_log("could not read the clip\n");
                continue;
            }
            app_log("clip: %d access units, %dx%d\n", clip.count, clip.width, clip.height);
            ref_hash = (uint32_t *)malloc(clip.count * sizeof(uint32_t));
            yuv_count = 0;
            strcpy(strrchr(path, '.'), ".yuv");
            if (FILE *y = fopen(path, "rb")) {          /* the conformance reference pictures, hashed */
                int w = clip.width, h = clip.height, fs = w * h * 3 / 2;
                uint8_t *buf = (uint8_t *)malloc(fs);
                yuv_hash = (uint32_t *)malloc(clip.count * sizeof(uint32_t));
                while (buf && yuv_hash && yuv_count < clip.count && fread(buf, 1, fs, y) == (size_t)fs) {
                    uint8_t *pl[3] = { buf, buf + w * h, buf + w * h + w * h / 4 };
                    int pitch[3] = { w, w / 2, w / 2 };
                    yuv_hash[yuv_count++] = hash_planes(pl, pitch, w, h);
                }
                free(buf);
                fclose(y);
            }
            row_software(&clip, false, true);
            row_gpu(&clip, true);
            free(ref_hash);
            free(yuv_hash);
            yuv_hash = NULL;
            yuv_count = 0;
            for (int i = 0; i < KEEP; i++) { free(ref_pic[i]); ref_pic[i] = NULL; free(ref_mv[i]); ref_mv[i] = NULL; }
            free(clip.data); free(clip.offset); free(clip.size);
            MEMORYSTATUS ms;
            GlobalMemoryStatus(&ms);
            app_log("memory free %u KB\n", (unsigned)(ms.dwAvailPhys / 1024));
            if (app_log_file) fflush(app_log_file);
        }
        fclose(list);
        app_log("done\n");
        if (app_log_file) fclose(app_log_file);
        XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0);
    }
    app_log("loading clip\n");
    bool loaded = app_load_clip("game:\\clip.h264", &clip);
    app_log("loaded %d access units, probing\n", clip.count);
    if (!loaded || !app_probe_size(&clip)) {
        app_log("could not read game:\\clip.h264\n");
        return;
    }
    app_log("clip: %d access units, %dx%d, %d runs per row\n", clip.count, clip.width, clip.height, RUNS);
    ref_hash = (uint32_t *)malloc(clip.count * sizeof(uint32_t));
    row_software(&clip, false, true);
    row_software(&clip, true, false);
    row_gpu(&clip, true);
    row_gpu(&clip, false);
    app_log("done\n");
    if (app_log_file) fclose(app_log_file);
    XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0);
}
