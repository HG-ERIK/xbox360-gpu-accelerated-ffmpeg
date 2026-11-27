/* Bench: decodes game:\clip.h264 with plain FFmpeg and with the GPU path, checks that every GPU picture is
 * identical to FFmpeg's (deblocking on, C loop filter) and writes the times per picture to game:\bench.txt.
 *
 * Rows (each RUNS times over the whole clip, 4 slice threads):
 *   FFmpeg            software decoding with deblocking; its output is the reference
 *   FFmpeg fast       FFmpeg's fast mode without deblocking (output differs by design, not compared)
 *   GPU check         x360hw: parse time, then the wait until the GPU has finished the picture; compared
 *   GPU overlapped    x360hw without waiting: the CPU parses the next picture while the GPU builds this one */
#include "../examples/common/app.h"

#define RUNS 3

static uint32_t *ref_hash;
static int ref_count;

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
    int bad = 0, errors = 0;
    AVFrame *f = avcodec_alloc_frame();
    for (int run = 0; run < RUNS; run++) {
        AVCodecContext *c = app_open_software(fast);
        int out = 0;
        for (int i = 0; c && i < clip->count; i++) {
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
                ref_count = out + 1;
            } else if (reference && ref_hash[out] != hash_planes(f->data, f->linesize, clip->width, clip->height))
                bad++;                          /* FFmpeg not repeatable: the reference is not usable */
            out++;
        }
        app_close_software(&c);
    }
    avcodec_free_frame(&f);
    app_log("%-16s decode %6.2f ms avg, %6.2f max | access units %d, errors %d%s\n", fast ? "FFmpeg fast" : "FFmpeg",
            dec.avg(), dec.max, clip->count, errors, reference && bad ? ", REFERENCE NOT REPEATABLE" : "");
}

static void row_gpu(const app_clip *clip, bool check)
{
    stats parse = { 0 }, wait = { 0 }, total = { 0 };
    int bad = 0, first_bad = -1, unsupported = -1, errors = 0, out = 0;
    for (int run = 0; run < RUNS && unsupported < 0; run++) {
        AVCodecContext *c = x360hw_open(clip->width, clip->height);
        if (!c) { app_log("GPU decoder could not open\n"); return; }
        out = 0;
        LARGE_INTEGER start = app_now();
        for (int i = 0; i < clip->count; i++) {
            AVPacket pkt;
            int got = 0;
            app_packet(clip, i, &pkt);
            LARGE_INTEGER t0 = app_now();
            int r = x360hw_decode(c, &pkt, &got);
            LARGE_INTEGER t1 = app_now();
            parse.add(app_ms(t0, t1));
            if (r == X360HW_UNSUPPORTED) { unsupported = i; break; }
            if (r < 0) { errors++; continue; }
            if (!got) continue;
            if (check) {
                X360HwPicture pic;
                x360hw_wait();
                wait.add(app_ms(t1, app_now()));
                x360hw_picture(&pic);
                if (out >= ref_count || ref_hash[out] != hash_planes(pic.data, pic.pitch, clip->width, clip->height)) {
                    bad++;
                    if (first_bad < 0) first_bad = out;
                }
            }
            out++;
        }
        x360hw_wait();
        if (out) total.add(app_ms(start, app_now()) / out);
        x360hw_close(&c);
    }
    if (unsupported >= 0) {
        app_log("%-16s access unit %d uses a feature the GPU path does not support yet\n", check ? "GPU check" : "GPU overlapped",
                unsupported);
        return;
    }
    if (check)
        app_log("GPU check        parse %6.2f ms avg, %6.2f max | GPU wait after parse %6.2f avg, %6.2f max | "
                "pictures %d, errors %d, MISMATCHES %d (first %d)\n",
                parse.avg(), parse.max, wait.avg(), wait.max, out, errors, bad, first_bad);
    else
        app_log("GPU overlapped   parse %6.2f ms avg, %6.2f max | wall time per picture %6.2f ms\n",
                parse.avg(), parse.max, total.avg());
}

void __cdecl main()
{
    app_clip clip;
    app_log_file = fopen("game:\\bench.txt", "w");
    if (!app_init_display()) { app_log("no display\n"); return; }
    app_cpu_dsp();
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
