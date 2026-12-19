# Xbox 360 GPU-accelerated FFmpeg

This is FFmpeg for Xbox 360 homebrew, with H.264 video decoding moved onto the console's GPU. On a 720p clip
FFmpeg alone needs about 43 ms per frame, so it cannot keep up even with 30 frames per second. With the GPU doing
the heavy part it takes about 12.6 ms, fast enough for 720p at 60 frames per second, and 1080p30 runs in real time.

It is still FFmpeg: the same library and the same calls, built from the XBMC-360 port of FFmpeg 1.2. The part we
added (called x360hw in the code) lets FFmpeg's H.264 decoder hand the picture building to the GPU. The CPU only
reads the bitstream; the GPU does the rest. The output is the same, pixel for pixel, as FFmpeg's normal software
decoder. Anything the GPU path cannot handle yet, and every other codec, simply decodes in software as before.

## What works

| | H.264 feature | Notes |
|---|---|---|
| ✅ | High profile, 8-bit 4:2:0, progressive | |
| ✅ | CABAC and CAVLC (Baseline, Main and High profile) | |
| ✅ | I, P and B pictures (B: direct spatial and temporal, b-pyramid) | |
| ✅ | Multiple reference pictures, list reordering | |
| ✅ | Weighted prediction: explicit and implicit, in P and B | |
| ✅ | Sub-8x8 motion partitions (4x4, 4x8, 8x4) | |
| ✅ | Intra 4x4, 8x8, 16x16, 8x8 transform | |
| ✅ | Deblocking filter | |
| ✅ | Multiple slices per picture | |
| ✅ | Any size up to 2560x1440 | larger streams decode in software |
| ✅ | Standard FFmpeg hwaccel interface (`get_format`, textures in `AVFrame`) | |
| ✅ | Interlaced: MBAFF and field pictures (PAFF) | off by default (MBAFF is slower than software, see below) |
| ✅ | `low_delay`, `skip_loop_filter`, holding up to 4 output pictures (`x360hw_frame_hold`) | |
| ⬜ | Long-term reference pictures | implemented, not tested yet |
| ⬜ | HEVC | research |

## Speed

Average milliseconds per picture on the Xbox 360 (x264 High profile, 8 slices, 2 B frames, 300 pictures):

| Clip | Mbit/s | FFmpeg | With the GPU | Needed for real time |
|---|---|---|---|---|
| 854x480, 120 fps | 6 | 18.7 | 5.2 | 8.3 |
| 1280x720, 60 fps | 10 | 43.4 | 10.7 | 16.7 |
| 1920x1080, 30 fps | 15 | 99.5 | 23.5 | 33.3 |
| 1920x1080, 60 fps | 20 | 97.8 | 21.1 | 16.7 |
| 2560x1440, 30 fps | 25 | 195.6 | 42.0 | 33.3 |
| 3840x2160, 30 fps | 40 | 433.3 | software | 33.3 |

More clips are in the technical part below.

## Use

You use FFmpeg as usual and set one callback:

```c
#include "x360hw.h"

x360hw_init(device);                          /* once, before any FFmpeg decoder, on the device thread */

AVCodecContext *c = avcodec_alloc_context3(&ff_h264_decoder);
c->get_format = x360hw_get_format;            /* picks AV_PIX_FMT_X360 when the GPU decoder can open */
avcodec_open2(c, &ff_h264_decoder, NULL);

int got;
int r = avcodec_decode_video2(c, frame, &got, &packet);
if (r == AVERROR_PATCHWELCOME) {
    /* a feature the GPU path does not build yet: close, go on with plain FFmpeg */
}
if (got && frame->format == AV_PIX_FMT_X360) {
    X360HwPicture *pic = (X360HwPicture *)frame->data[3];   /* pic->tex[0..2]: Y, U, V as L8 textures */
    D3DDevice *d = x360hw_lock();             /* the library draws from its own threads */
    /* draw the textures, Present */
    x360hw_unlock();
}
x360hw_close(&c);
```

`examples/player` is a complete program that plays `game:\clip.h264` in a loop.

## Build

Needs the Xbox 360 SDK (its compiler, `fxc` and `imagexex`) and Python 3.

```
set XEDK=C:\Program Files (x86)\Microsoft Xbox 360 SDK
python build.py
```

Output in `build/`: `avcodec.lib`, `avutil.lib`, `pthreads.lib`, `x360hw.lib`, `player.xex`, `bench.xex`.

## Technical details

### How it works

The CPU runs only FFmpeg's bitstream parse (CABAC or CAVLC, motion vectors, coefficients) on four threads. Our own
vertex shaders rebuild the picture on the GPU: inverse transforms, motion compensation, intra prediction and the
deblocking filter. They write the Y, U and V planes straight into GPU memory, where the app can draw them as
textures. The GPU starts on each slice while the CPU parses the next ones, so most GPU work (about 5 ms per 720p
frame, 12 ms per 1080p frame) is hidden in the parse time and the CPU parse sets the speed. More in
[docs/DESIGN.md](docs/DESIGN.md).

### More speed results

Four slice threads, x264 High profile, 8 slices, 300 frames, three runs per row. "With the GPU" is the time per
frame with the CPU parse and the GPU overlapped. Every GPU frame was compared with FFmpeg's software output:
0 mismatches.

| Clip | FFmpeg | FFmpeg fast mode, no deblocking (not bit-exact) | With the GPU |
|---|---|---|---|
| 1280x720, P, 15 Mbit/s | 42.9 | 14.9 | 12.6 |
| 1280x720, B, 15 Mbit/s | 49.7 | 16.6 | 12.3 |
| 1280x720, CAVLC High | 42.8 | 14.0 | 10.3 |
| 1920x1080, B, 15 Mbit/s | 110.3 | 37.2 | 25.8 |
| 1920x1080, B, 25 Mbit/s | 108.7 | 36.1 | 24.3 |
| 1920x1080, P, 25 Mbit/s | 88.1 | 27.7 | 21.2 |

B clips: 4 references, 3 B frames, b-pyramid, weighted prediction. 1080p60 is not real time yet; the CPU parse is
the limit.

### Interlaced video

MBAFF (1920x1080 interlaced, x264, 35% field macroblocks) decodes bit-exact on the GPU but is slower than software:
105 ms per frame against 85 ms for FFmpeg on a deblocked 5-slice clip, 110 ms against 39 ms on a one-slice intra
clip, because the CPU parse and job building take longer than a whole software decode. It is off by default;
`x360hw_allow_interlaced(1)` before `avcodec_open2` turns it on.

### Conformance

Of the 167 official H.264 conformance streams (ITU-T H.264.1) we tested, 145 decode fully on the GPU. The other 22
match FFmpeg up to the first picture the GPU path cannot build.

### Robustness

75 damaged streams finished without a hang or crash. 120 streams in a row (about 95 minutes) were bit-exact.

Known issue: free memory drops by about 120 KB per open/close cycle when stream sizes are mixed. The cause is not
known yet.

### Other notes

`x360hw_wait(frame)` is needed only when the CPU reads the planes. `bench` decodes a clip with FFmpeg and with the
GPU path, checks every frame and writes the times to `game:\bench.txt`; `bench/make_clip.ps1` makes a test clip
with FFmpeg and libx264 on a PC.

## Roadmap

1. Switch to software inside the decoder when a stream needs it, without reopening.
2. Faster MBAFF, then 1080p60.
3. HEVC: research.

## License

LGPL 2.1 or later ([LICENSE](LICENSE)), the license of the FFmpeg code this extends, so apps can link it on the
same terms as FFmpeg itself. FFmpeg is in `ffmpeg/`, from the XBMC-360 Xbox 360 port of FFmpeg 1.2.12, with the
changes listed in [docs/DESIGN.md](docs/DESIGN.md).
