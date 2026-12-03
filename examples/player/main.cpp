/* Minimal player: plays game:\clip.h264 (Annex B H.264) in a loop with FFmpeg's decoder and x360hw_get_format
 * (GPU decoding), one picture per screen refresh. If the clip uses a feature the GPU path does not support yet,
 * it continues with plain FFmpeg.
 * BACK returns to the dashboard. Log: game:\player.txt. */
#include "../common/app.h"

static D3DTexture *sw_tex[3];

/* Software fallback: copies FFmpeg's planes into L8 textures and draws them. */
static void draw_software(const AVFrame *f, int w, int h)
{
    x360hw_lock();
    for (int i = 0; i < 3; i++) {
        int pw = i ? w / 2 : w, ph = i ? h / 2 : h;
        D3DLOCKED_RECT r;
        if (!sw_tex[i])
            app_dev->CreateTexture(pw, ph, 1, 0, D3DFMT_LIN_L8, 0, &sw_tex[i], NULL);
        sw_tex[i]->LockRect(0, &r, NULL, 0);
        for (int y = 0; y < ph; y++)
            memcpy((uint8_t *)r.pBits + y * r.Pitch, f->data[i] + y * f->linesize[i], pw);
        sw_tex[i]->UnlockRect(0);
    }
    x360hw_unlock();
    app_draw_yuv(sw_tex, w, h, w, h);
}

static bool back_pressed(void)
{
    XINPUT_STATE s;
    return XInputGetState(0, &s) == ERROR_SUCCESS && (s.Gamepad.wButtons & XINPUT_GAMEPAD_BACK);
}

void __cdecl main()
{
    app_clip clip;
    app_log_file = fopen("game:\\player.txt", "w");
    if (!app_init_display()) { app_log("no display\n"); return; }
    app_cpu_dsp();
    if (!app_load_clip("game:\\clip.h264", &clip) || !app_probe_size(&clip)) {
        app_log("could not read game:\\clip.h264\n");
        return;
    }
    app_log("clip: %d access units, %dx%d\n", clip.count, clip.width, clip.height);

    bool gpu = true;
    AVFrame *frame = avcodec_alloc_frame();
    while (!back_pressed()) {
        AVCodecContext *c = app_open_software(false);
        if (!c || !frame) break;
        if (gpu)
            c->get_format = x360hw_get_format;
        for (int i = 0; i < clip.count && !back_pressed(); i++) {
            AVPacket pkt;
            int got = 0;
            app_packet(&clip, i, &pkt);
            int r = avcodec_decode_video2(c, frame, &got, &pkt);
            if (r == AVERROR_PATCHWELCOME) {
                app_log("picture %d: not supported on the GPU, switching to FFmpeg\n", i);
                gpu = false;
                break;
            }
            if (r < 0 || !got)
                continue;
            if (frame->format == AV_PIX_FMT_X360) {
                X360HwPicture *pic = (X360HwPicture *)frame->data[3];
                D3DSURFACE_DESC desc;
                pic->tex[0]->GetLevelDesc(0, &desc);
                app_draw_yuv(pic->tex, pic->width, pic->height, desc.Width, desc.Height);
            } else {
                draw_software(frame, clip.width, clip.height);
            }
        }
        x360hw_close(&c);
    }
    avcodec_free_frame(&frame);
    app_log("done\n");
    if (app_log_file) fclose(app_log_file);
    XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0);
}
