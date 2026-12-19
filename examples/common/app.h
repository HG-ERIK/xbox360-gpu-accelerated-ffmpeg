/* Small helpers shared by the player and the bench: D3D device, YUV drawing, reading an Annex B .h264 file
 * into access units. Header only. */
#pragma once
#include <xtl.h>
#include <d3dx9shader.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x360hw.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include "xbox_dsp.h"
extern AVCodec ff_h264_decoder;
extern AVCodecParser ff_h264_parser;
}

/* ---------------------------------------------------------------- log */

static FILE *app_log_file;

static void app_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    line[sizeof(line) - 1] = 0;
    OutputDebugStringA(line);
    if (app_log_file) {
        fputs(line, app_log_file);
        fflush(app_log_file);
    }
}

static double app_ms(LARGE_INTEGER a, LARGE_INTEGER b)
{
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
}

static LARGE_INTEGER app_now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t;
}

/* ---------------------------------------------------------------- device and YUV drawing */

static D3DDevice *app_dev;
static D3DVertexShader *app_vs;
static D3DPixelShader *app_ps;
static D3DVertexDeclaration *app_decl;

static const char app_vs_src[] =
    "struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
    "V main(V v) { return v; }\n";
static const char app_ps_src[] =       /* limited range; m: the color matrix */
    "sampler ty : register(s0); sampler tu : register(s1); sampler tv : register(s2);\n"
    "float4 m : register(c0);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
    "    float y = 1.164383 * (tex2D(ty, uv).r - 0.062745);\n"
    "    float u = tex2D(tu, uv).r - 0.501961;\n"
    "    float v = tex2D(tv, uv).r - 0.501961;\n"
    "    return float4(y + m.x * v, y - m.y * u - m.z * v, y + m.w * u, 1);\n"
    "}\n";

static bool app_shader(const char *src, const char *profile, ID3DXBuffer **code)
{
    ID3DXBuffer *errors = NULL;
    HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", profile, 0, code, &errors, NULL);
    if (errors) {
        app_log("shader: %s\n", (const char *)errors->GetBufferPointer());
        errors->Release();
    }
    return SUCCEEDED(hr);
}

/* Creates a 1280x720 device and the YUV shaders, then hands the device to x360hw. */
static bool app_init_display(void)
{
    Direct3D *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp;
    memset(&pp, 0, sizeof(pp));
    pp.BackBufferWidth = 1280;
    pp.BackBufferHeight = 720;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (!d3d || FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &app_dev)))
        return false;
    ID3DXBuffer *code;
    if (!app_shader(app_vs_src, "vs_3_0", &code)) return false;
    app_dev->CreateVertexShader((const DWORD *)code->GetBufferPointer(), &app_vs);
    code->Release();
    if (!app_shader(app_ps_src, "ps_3_0", &code)) return false;
    app_dev->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &app_ps);
    code->Release();
    static const D3DVERTEXELEMENT9 el[] = {
        { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    app_dev->CreateVertexDeclaration(el, &app_decl);
    for (int i = 0; i < 3; i++) {
        app_dev->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        app_dev->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        app_dev->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        app_dev->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    x360hw_init(app_dev);
    return true;
}

/* Draws three L8 textures (Y, U, V) centered on a black screen; call between x360hw_lock and Present.
 * width x height: the visible part of a texture of tex_w x tex_h texels. aspect: shape of the shown picture. */
static void app_draw_yuv(D3DDevice *d, D3DTexture *tex[3], int width, int height, int tex_w, int tex_h,
                         float aspect, bool bt709)
{
    static const float bt601_m[4] = { 1.596027f, 0.391762f, 0.812968f, 2.017232f };
    static const float bt709_m[4] = { 1.792741f, 0.213249f, 0.532909f, 2.112402f };
    float u1 = (float)width / tex_w, v1 = (float)height / tex_h, screen = 16.0f / 9;
    float x = aspect < screen ? aspect / screen : 1, y = aspect > screen ? screen / aspect : 1;
    const float q[4][4] = { { -x, y, 0, 0 }, { x, y, u1, 0 }, { -x, -y, 0, v1 }, { x, -y, u1, v1 } };
    d->Clear(0, NULL, D3DCLEAR_TARGET, 0, 1, 0);
    d->SetPixelShaderConstantF(0, bt709 ? bt709_m : bt601_m, 1);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_HALFPIXELOFFSET, TRUE);
    d->SetVertexDeclaration(app_decl);
    d->SetVertexShader(app_vs);
    d->SetPixelShader(app_ps);
    for (int i = 0; i < 3; i++) d->SetTexture(i, tex[i]);
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
    for (int i = 0; i < 3; i++) d->SetTexture(i, NULL);
}

/* ---------------------------------------------------------------- clip */

struct app_clip {
    uint8_t *data;              /* access units back to back, each followed by padding */
    int *offset, *size, count;
    int width, height;          /* from the first decoded picture */
};

static AVCodecParserContext *app_open_parser(void)
{
    static bool registered;
    if (!registered) { av_register_codec_parser(&ff_h264_parser); registered = true; }
    return av_parser_init(AV_CODEC_ID_H264);
}

/* Reads an Annex B H.264 file and splits it into access units with FFmpeg's parser. */
static bool app_load_clip(const char *path, app_clip *clip)
{
    memset(clip, 0, sizeof(*clip));
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *raw = (uint8_t *)malloc(n + FF_INPUT_BUFFER_PADDING_SIZE);
    bool ok = raw && fread(raw, 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok) { free(raw); return false; }
    memset(raw + n, 0, FF_INPUT_BUFFER_PADDING_SIZE);

    AVCodec *codec = &ff_h264_decoder;
    AVCodecContext *c = avcodec_alloc_context3(codec);
    AVCodecParserContext *p = app_open_parser();
    int cap = 1024, used = 0;
    clip->data = (uint8_t *)malloc(n + cap * FF_INPUT_BUFFER_PADDING_SIZE);
    clip->offset = (int *)malloc(cap * sizeof(int));
    clip->size = (int *)malloc(cap * sizeof(int));
    for (long pos = 0;;) {
        uint8_t *out;
        int out_n, eaten = av_parser_parse2(p, c, &out, &out_n, raw + pos, (int)(n - pos), 0, 0, 0);
        pos += eaten;
        if (out_n > 0) {
            if (clip->count == cap) {           /* grow (rare: more than 1024 pictures) */
                cap *= 2;
                clip->data = (uint8_t *)realloc(clip->data, n + cap * FF_INPUT_BUFFER_PADDING_SIZE);
                clip->offset = (int *)realloc(clip->offset, cap * sizeof(int));
                clip->size = (int *)realloc(clip->size, cap * sizeof(int));
            }
            memcpy(clip->data + used, out, out_n);
            memset(clip->data + used + out_n, 0, FF_INPUT_BUFFER_PADDING_SIZE);
            clip->offset[clip->count] = used;
            clip->size[clip->count++] = out_n;
            used += out_n + FF_INPUT_BUFFER_PADDING_SIZE;
        }
        if (eaten == 0 && out_n == 0 && pos >= n)
            break;
        if (pos >= n && out_n == 0) {          /* flush the last access unit */
            eaten = av_parser_parse2(p, c, &out, &out_n, NULL, 0, 0, 0, 0);
            if (out_n <= 0) break;
            pos = n;
            memcpy(clip->data + used, out, out_n);
            memset(clip->data + used + out_n, 0, FF_INPUT_BUFFER_PADDING_SIZE);
            clip->offset[clip->count] = used;
            clip->size[clip->count++] = out_n;
            used += out_n + FF_INPUT_BUFFER_PADDING_SIZE;
            break;
        }
    }
    av_parser_close(p);
    avcodec_close(c);           /* frees priv_data; the context was never opened */
    av_free(c);
    free(raw);
    return clip->count > 0;
}

static void app_packet(const app_clip *clip, int i, AVPacket *pkt)
{
    av_init_packet(pkt);
    pkt->data = i < clip->count ? clip->data + clip->offset[i] : NULL;  /* past the end: empty, drains the decoder */
    pkt->size = i < clip->count ? clip->size[i] : 0;
}

/* Plain FFmpeg H.264 decoder, 4 slice threads. fast: FFmpeg's fast mode without deblocking. */
static int app_flags;                           /* added to AVCodecContext.flags (e.g. CODEC_FLAG_LOW_DELAY) */
static enum AVDiscard app_skip_lf;              /* AVCodecContext.skip_loop_filter */

static AVCodecContext *app_open_software(bool fast)
{
    AVCodec *codec = &ff_h264_decoder;
    AVCodecContext *c = avcodec_alloc_context3(codec);
    if (!c) return NULL;
    c->err_recognition = AV_EF_CAREFUL;
    c->thread_type = FF_THREAD_SLICE;
    c->thread_count = 4;
    c->flags |= app_flags;
    c->skip_loop_filter = app_skip_lf;
    if (fast) {
        c->flags2 |= CODEC_FLAG2_FAST;
        c->skip_loop_filter = AVDISCARD_ALL;
    }
    if (avcodec_open2(c, codec, NULL) < 0) { avcodec_close(c); av_free(c); return NULL; }
    return c;
}

static void app_close_software(AVCodecContext **c)
{
    if (*c) { avcodec_close(*c); av_free(*c); *c = NULL; }
}

/* Decodes access units until the first picture, to learn the size. */
static bool app_probe_size(app_clip *clip)
{
    AVCodecContext *c = app_open_software(true);
    AVFrame *f = avcodec_alloc_frame();
    for (int i = 0; c && f && i < clip->count && !clip->width; i++) {
        AVPacket pkt;
        int got = 0;
        app_packet(clip, i, &pkt);
        if (avcodec_decode_video2(c, f, &got, &pkt) >= 0 && got) {
            clip->width = c->width;
            clip->height = c->height;
        }
    }
    avcodec_free_frame(&f);
    app_close_software(&c);
    return clip->width > 0;
}

static void app_log_line(const char *line) { app_log("%s", line); }

/* VMX DSP for the CPU decoder; the self-test installs only the functions that match C. Call before opening any
 * decoder. The VMX loop filter stays off: it is not bit-exact. */
static void app_cpu_dsp(void)
{
    ff_xbox_dsp_selftest(app_log_line);
    ff_xbox_vmx_flags = XVMX_ALL & ~XVMX_LOOPFILTER;
}
