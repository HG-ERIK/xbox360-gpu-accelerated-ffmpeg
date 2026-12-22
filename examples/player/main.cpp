/* Example player: lists the .h264 files next to player.xex, plays them with FFmpeg's decoder and
 * x360hw_get_format (GPU decoding), and shows the speed. A clip with a feature the GPU path does not support is
 * decoded by plain FFmpeg. Annex B H.264 only, no sound. Log: game:\player.txt. */
#include "../common/app.h"
#include "font.h"

/* ---------------------------------------------------------------- present */

/* Asynchronous swaps: the picture changes at the vertical blank, but the GPU does not wait for it, so decoding goes
 * on. A plain Present with vsync would hold up the decoder's GPU work too. */
static IDirect3DTexture9 *front[3];
static DWORD front_fence[3];                /* after each buffer's last swap */
static int front_i;

static bool present_init(void)
{
    D3DDevice *d = x360hw_lock();
    bool ok = true;
    for (int i = 0; i < 3; i++)
        ok = ok && SUCCEEDED(d->CreateTexture(1280, 720, 1, 0, D3DFMT_LE_X8R8G8B8, 0, &front[i], NULL));
    d->SetSwapMode(TRUE);
    x360hw_unlock();
    return ok;
}

/* Locks the device to draw the next picture, once its front buffer is off the screen: the GPU has passed the swap
 * after it, and at most the newest swap still waits for its vertical blank. */
static D3DDevice *begin_picture(void)
{
    int older = (front_i + 1) % 3, newest = (front_i + 2) % 3;
    for (;; Sleep(1)) {
        D3DDevice *d = x360hw_lock();
        D3DSWAP_STATUS st;
        d->QuerySwapStatus(&st);
        DWORD waiting = front_fence[newest] && !d->IsFencePending(front_fence[newest]) ? 1 : 0;
        if (!(front_fence[older] && d->IsFencePending(front_fence[older])) && st.EnqueuedCount <= waiting)
            return d;
        x360hw_unlock();
    }
}

static void end_picture(D3DDevice *d)
{
    d->Resolve(D3DRESOLVE_RENDERTARGET0, NULL, front[front_i], NULL, 0, 0, NULL, 0, 0, NULL);
    d->Swap(front[front_i], NULL);
    front_fence[front_i] = d->InsertFence();
    front_i = (front_i + 1) % 3;
    x360hw_unlock();
}

/* ---------------------------------------------------------------- text */

static D3DTexture *font_tex;
static D3DPixelShader *font_ps;

static bool font_init(void)
{
    static const char src[] =
        "sampler t : register(s0); float4 c : register(c0);\n"
        "float4 main(float2 uv : TEXCOORD0) : COLOR { return float4(c.rgb, c.a * tex2D(t, uv).r); }\n";
    const int w = FONT_W * FONT_COLS, h = FONT_H * FONT_ROWS;
    ID3DXBuffer *code;
    D3DLOCKED_RECT r;
    if (!app_shader(src, "ps_3_0", &code)) return false;
    D3DDevice *d = x360hw_lock();
    d->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &font_ps);
    code->Release();
    bool ok = SUCCEEDED(d->CreateTexture(w, h, 1, 0, D3DFMT_LIN_L8, 0, &font_tex, NULL));
    if (ok) {
        font_tex->LockRect(0, &r, NULL, 0);
        for (int i = 0; i < w * h; i++)
            ((uint8_t *)r.pBits)[i / w * r.Pitch + i % w] = (uint8_t)((font_pixels[i / 8] >> (28 - i % 8 * 4) & 15) * 17);
        font_tex->UnlockRect(0);
    }
    x360hw_unlock();
    return ok;
}

/* One font cell over a rectangle in 1280x720 pixels. */
static void font_quad(float q[4][4], int cell, float x, float y, float w, float h)
{
    float u = (float)(cell % FONT_COLS) / FONT_COLS, v = (float)(cell / FONT_COLS) / FONT_ROWS;
    for (int i = 0; i < 4; i++) {
        int right = i == 1 || i == 2, down = i >= 2;
        q[i][0] = (x + right * w) / 640 - 1;
        q[i][1] = 1 - (y + down * h) / 360;
        q[i][2] = u + right / (float)FONT_COLS;
        q[i][3] = v + down / (float)FONT_ROWS;
    }
}

static void font_draw(D3DDevice *d, const float *quads, int count, float r, float g, float b, float a)
{
    const float color[4] = { r, g, b, a };
    if (!count) return;
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_HALFPIXELOFFSET, TRUE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetVertexDeclaration(app_decl);
    d->SetVertexShader(app_vs);
    d->SetPixelShader(font_ps);
    d->SetPixelShaderConstantF(0, color, 1);
    d->SetTexture(0, font_tex);
    d->DrawPrimitiveUP(D3DPT_QUADLIST, count, quads, 4 * sizeof(float));
    d->SetTexture(0, NULL);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
}

static void draw_box(D3DDevice *d, float x, float y, float w, float h, float white, float alpha)
{
    float q[4][4];
    font_quad(q, FONT_COLS * FONT_ROWS - 1, x, y, w, h);
    for (int i = 0; i < 4; i++) {           /* the middle of the solid cell, away from its neighbors */
        q[i][2] = 1 - 0.5f / FONT_COLS;
        q[i][3] = 1 - 0.5f / FONT_ROWS;
    }
    font_draw(d, q[0], 1, white, white, white, alpha);
}

static void draw_text(D3DDevice *d, float x, float y, float white, const char *fmt, ...)
{
    char s[90];                             /* about one screen width */
    float q[90][4][4];
    int n = 0;
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(s, sizeof(s) - 1, fmt, ap);
    va_end(ap);
    s[sizeof(s) - 1] = 0;
    for (const char *p = s; *p; p++) {
        int cell = *p >= 32 && *p < 127 ? *p - 32 : '?' - 32;
        font_quad(q[n++], cell, x - 1, y, FONT_W, FONT_H);
        x += font_advance[cell];
    }
    font_draw(d, q[0][0], n, white, white, white, 1);
}

/* ---------------------------------------------------------------- controller */

/* Buttons pressed since the last call, on any controller. */
static WORD buttons_pressed(void)
{
    static WORD before;
    WORD now = 0;
    for (DWORD i = 0; i < 4; i++) {
        XINPUT_STATE s;
        if (XInputGetState(i, &s) == ERROR_SUCCESS)
            now |= s.Gamepad.wButtons;
    }
    WORD pressed = now & ~before;
    before = now;
    return pressed;
}

/* ---------------------------------------------------------------- reading a file */

struct reader {
    FILE *f;
    AVCodecParserContext *parser;
    AVCodecContext *c;                      /* only for the parser */
    uint8_t buf[256 * 1024 + FF_INPUT_BUFFER_PADDING_SIZE];
    int pos, len;
    uint8_t *au;                            /* the current access unit, padded */
    int au_size;
};

static void reader_close(reader *r)
{
    if (!r) return;
    if (r->parser) av_parser_close(r->parser);
    if (r->c) { avcodec_close(r->c); av_free(r->c); }
    if (r->f) fclose(r->f);
    free(r->au);
    free(r);
}

static reader *reader_open(const char *path)
{
    reader *r = (reader *)calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->f = fopen(path, "rb");
    r->parser = app_open_parser();
    r->c = avcodec_alloc_context3(&ff_h264_decoder);
    if (!r->f || !r->parser || !r->c) { reader_close(r); return NULL; }
    return r;
}

/* The next access unit; at the end of the file an empty packet, which drains the decoder. */
static void reader_next(reader *r, AVPacket *pkt)
{
    av_init_packet(pkt);
    pkt->data = NULL;
    pkt->size = 0;
    for (;;) {
        if (r->pos == r->len) {
            r->pos = 0;
            r->len = (int)fread(r->buf, 1, sizeof(r->buf) - FF_INPUT_BUFFER_PADDING_SIZE, r->f);
            memset(r->buf + r->len, 0, FF_INPUT_BUFFER_PADDING_SIZE);
        }
        bool end = r->len == 0;
        uint8_t *out;
        int n;
        r->pos += av_parser_parse2(r->parser, r->c, &out, &n, end ? NULL : r->buf + r->pos, r->len - r->pos, 0, 0, 0);
        if (n > 0) {
            if (n > r->au_size) {
                free(r->au);
                r->au = (uint8_t *)malloc(n + FF_INPUT_BUFFER_PADDING_SIZE);
                r->au_size = r->au ? n : 0;
                if (!r->au) return;
            }
            memcpy(r->au, out, n);
            memset(r->au + n, 0, FF_INPUT_BUFFER_PADDING_SIZE);
            pkt->data = r->au;
            pkt->size = n;
            return;
        }
        if (end) return;
    }
}

/* ---------------------------------------------------------------- playing */

/* FFmpeg's planes as L8 textures. */
static bool upload_software(const AVFrame *f, int w, int h, D3DTexture *tex[3])
{
    static D3DTexture *sw[3];
    static int sw_w, sw_h;
    bool ok = true;
    D3DDevice *d = x360hw_lock();
    for (int i = 0; i < 3 && ok; i++) {
        int pw = i ? (w + 1) / 2 : w, ph = i ? (h + 1) / 2 : h;
        D3DLOCKED_RECT r;
        if (sw[i] && (sw_w != w || sw_h != h)) { sw[i]->Release(); sw[i] = NULL; }
        if (!sw[i] && FAILED(d->CreateTexture(pw, ph, 1, 0, D3DFMT_LIN_L8, 0, &sw[i], NULL))) {
            sw[i] = NULL;
            ok = false;
            break;
        }
        sw[i]->LockRect(0, &r, NULL, 0);
        for (int y = 0; y < ph; y++)
            memcpy((uint8_t *)r.pBits + y * r.Pitch, f->data[i] + y * f->linesize[i], pw);
        sw[i]->UnlockRect(0);
        tex[i] = sw[i];
    }
    sw_w = w;
    sw_h = h;
    x360hw_unlock();
    return ok;
}

struct stats {
    double fps, ms;                         /* shown: averages of the last half second */
    LARGE_INTEGER since;
    double decode_ms;
    int pictures;
};

static void show(const AVCodecContext *c, const AVFrame *frame, D3DTexture *tex[3], const stats *st, bool paused)
{
    int w = c->width, h = c->height, tex_w = w, tex_h = h;
    bool gpu = frame->format == AV_PIX_FMT_X360;
    if (gpu) {
        D3DSURFACE_DESC desc;
        tex[0]->GetLevelDesc(0, &desc);
        tex_w = desc.Width;
        tex_h = desc.Height;
    }
    float aspect = (float)w / h;
    if (c->sample_aspect_ratio.num > 0 && c->sample_aspect_ratio.den > 0)
        aspect *= (float)av_q2d(c->sample_aspect_ratio);
    bool bt709 = c->colorspace == AVCOL_SPC_BT709 || (c->colorspace == AVCOL_SPC_UNSPECIFIED && h > 576);
    D3DDevice *d = begin_picture();
    app_draw_yuv(d, tex, w, h, tex_w, tex_h, aspect, bt709);
    draw_box(d, 64, 36, 560, 44, 0, 0.6f);
    draw_text(d, 76, 42, 1, "%dx%d   %.0f fps   %.1f ms   %s%s", w, h, st->fps, st->ms, gpu ? "GPU" : "CPU",
              paused ? "   Paused" : "");
    end_picture(d);
}

/* Plays one file. Returns an error text, or NULL. */
static const char *play(const char *path)
{
    const char *error = NULL;
    bool gpu = true, again = true, shown = false;
    AVFrame *frame = avcodec_alloc_frame();
    while (again && !error) {
        again = false;
        reader *r = reader_open(path);
        AVCodecContext *c = app_open_software(false);
        if (!r || !c || !frame) error = "Could not open the file.";
        if (c && gpu) c->get_format = x360hw_get_format;
        stats st;
        memset(&st, 0, sizeof(st));
        LARGE_INTEGER start = app_now();    /* when picture 0 was due */
        int count = 0, dropped = 0;
        LARGE_INTEGER ticks;
        QueryPerformanceFrequency(&ticks);
        while (!error) {
            AVPacket pkt;
            int got = 0;
            reader_next(r, &pkt);
            LARGE_INTEGER t = app_now();
            int ret = avcodec_decode_video2(c, frame, &got, &pkt);
            st.decode_ms += app_ms(t, app_now());
            if (ret == AVERROR_PATCHWELCOME && gpu) {
                app_log("%s: not supported on the GPU, decoding with FFmpeg\n", path);
                gpu = false;
                again = true;
                break;
            }
            if (ret < 0 || !got) {
                if (!pkt.size) break;       /* end of the file */
                continue;
            }

            D3DTexture *tex[3];
            if (frame->format == AV_PIX_FMT_X360) {
                memcpy(tex, ((X360HwPicture *)frame->data[3])->tex, sizeof(tex));
            } else if (frame->format != AV_PIX_FMT_YUV420P && frame->format != AV_PIX_FMT_YUVJ420P) {
                error = "Only 8-bit 4:2:0 video can be shown.";
                break;
            } else if (!upload_software(frame, c->width, c->height, tex)) {
                error = "Not enough memory for this video size.";
                break;
            }

            double fps = c->time_base.num > 0 ? 1 / (av_q2d(c->time_base) * c->ticks_per_frame) : 0;
            if (fps < 1 || fps > 240) fps = 25;     /* no frame rate in the stream: FFmpeg's default */
            if (!count) { start = st.since = app_now(); st.decode_ms = 0; }
            double due = count * 1000 / fps, late = app_ms(start, app_now()) - due;
            for (; late < -0.5; late = app_ms(start, app_now()) - due)
                Sleep(1);
            st.pictures++;
            count++;
            bool keeps_up = !st.ms || st.ms < 1000 / fps;
            if (late > 1000 / fps && keeps_up) {
                dropped++;                  /* faster than the screen, or one slow picture: skip to stay in time */
            } else {
                show(c, frame, tex, &st, false);
            }
            if (late > 250 || !keeps_up)    /* decoding is too slow: play slower */
                start.QuadPart = app_now().QuadPart - (LONGLONG)(count / fps * ticks.QuadPart);
            shown = true;
            double ms = app_ms(st.since, app_now());
            if (ms >= 500) {
                st.fps = st.pictures * 1000 / ms;
                st.ms = st.decode_ms / st.pictures;
                st.pictures = 0;
                st.decode_ms = 0;
                st.since = app_now();
            }

            WORD b = buttons_pressed();
            if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK)) break;
            if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) {
                LARGE_INTEGER from = app_now();
                show(c, frame, tex, &st, true);
                do {
                    Sleep(16);
                    b = buttons_pressed();
                } while (!(b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK)));
                if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK)) break;
                LONGLONG paused = app_now().QuadPart - from.QuadPart;
                start.QuadPart += paused;
                st.since.QuadPart += paused;
            }
        }
        app_log("%s: %d pictures, %d skipped, last %.1f fps %.1f ms\n", path, count, dropped, st.fps, st.ms);
        if (c) x360hw_close(&c);
        reader_close(r);
    }
    avcodec_free_frame(&frame);
    return error ? error : shown ? NULL : "No H.264 video found in this file.";
}

/* ---------------------------------------------------------------- file list */

static char files[200][MAX_PATH];
static int file_count;

static int compare_names(const void *a, const void *b) { return _stricmp((const char *)a, (const char *)b); }

static void find_files(void)
{
    static const char *const patterns[] = { "game:\\*.h264", "game:\\*.264" };
    file_count = 0;
    for (int i = 0; i < 2; i++) {
        WIN32_FIND_DATA fd;
        HANDLE h = FindFirstFile(patterns[i], &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && file_count < 200)
                strcpy(files[file_count++], fd.cFileName);
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
    qsort(files, file_count, sizeof(files[0]), compare_names);
}

/* Returns the chosen file, or -1 to quit. */
static int choose_file(int selected, const char *message)
{
    const int rows = 13;
    for (;;) {
        WORD b = buttons_pressed();
        if (b & XINPUT_GAMEPAD_BACK) return -1;
        if (file_count) {
            if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) return selected;
            if (b & XINPUT_GAMEPAD_DPAD_DOWN) selected = (selected + 1) % file_count;
            if (b & XINPUT_GAMEPAD_DPAD_UP) selected = (selected + file_count - 1) % file_count;
        }
        int top = selected / rows * rows;
        D3DDevice *d = begin_picture();
        d->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(16, 18, 22), 1, 0);
        draw_text(d, 76, 48, 1, "FFmpeg for Xbox 360 with GPU support");
        if (!file_count)
            draw_text(d, 76, 130, 0.8f, "No videos. Copy .h264 files next to player.xex.");
        for (int i = top; i < file_count && i < top + rows; i++) {
            float y = 110.0f + (i - top) * 38;
            if (i == selected) draw_box(d, 64, y - 3, 1152, 38, 1, 0.15f);
            draw_text(d, 76, y, i == selected ? 1 : 0.7f, "%s", files[i]);
        }
        if (message) draw_text(d, 76, 612, 1, "%s", message);
        draw_text(d, 76, 650, 0.6f, "A: play / pause     B: back to the list     Back: quit");
        end_picture(d);
    }
}

void __cdecl main()
{
    app_log_file = fopen("game:\\player.txt", "w");
    if (!app_init_display() || !font_init() || !present_init()) { app_log("no display\n"); return; }
    app_cpu_dsp();
    find_files();
    const char *message = NULL;
    for (int i = 0; (i = choose_file(i, message)) >= 0;) {
        char path[MAX_PATH + 8];
        sprintf(path, "game:\\%s", files[i]);
        message = play(path);
        if (message) app_log("%s: %s\n", path, message);
    }
    if (app_log_file) fclose(app_log_file);
    XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0);
}
