# Hardware-accelerated FFmpeg for Xbox 360

FFmpeg's H.264 decoder with a reconstruction backend for the Xbox 360 GPU (Xenos), for homebrew built with the
Xbox 360 SDK.

The CPU runs only FFmpeg's bitstream parse (CABAC or CAVLC, motion vectors, coefficients) on four threads. Our own
vertex shaders rebuild the picture on the GPU: inverse transforms, motion compensation, intra prediction and the
deblocking filter, writing the Y, U and V planes straight into GPU memory, where they can be drawn as textures.
The CPU parses the next picture while the GPU builds the current one. The output is bit-exact with FFmpeg's
software decoder. Streams with features the GPU path does not handle yet go to plain FFmpeg.

## Features

| | H.264 feature | Notes |
|---|---|---|
| ✅ | High profile, 8-bit 4:2:0, progressive | |
| ✅ | CABAC and CAVLC (Baseline, Main and High profile) | |
| ✅ | I, P and B pictures (B: direct spatial and temporal, b-pyramid) | |
| ✅ | Multiple reference pictures, list reordering | |
| ✅ | Weighted prediction: explicit in P, implicit in B | |
| ✅ | Intra 4x4, 8x8, 16x16, 8x8 transform | |
| ✅ | Deblocking filter | |
| ✅ | Multiple slices per picture | |
| ✅ | 1280x720 and 1920x1080 | tested |
| ✅ | Standard FFmpeg hwaccel interface (`get_format`, textures in `AVFrame`) | |
| ✅ | Interlaced, MBAFF | off by default (slower than software, see Speed) |
| ⬜ | Interlaced, field pictures (PAFF) | software for now |
| ⬜ | Sub-8x8 motion partitions (4x4, 4x8, 8x4) | software for now |
| ⬜ | Long-term reference pictures | implemented, not tested yet |
| ⬜ | Weighted prediction: explicit in B | implemented, not tested yet |
| ⬜ | HEVC | research |

## Speed

Xbox 360, four slice threads, x264 High profile, 8 slices, 300 pictures, average milliseconds per picture.
x360hw is the time per picture with the CPU parse and the GPU overlapped.

| Clip | FFmpeg, software | FFmpeg, fast mode, no deblocking (not bit-exact) | x360hw |
|---|---|---|---|
| 1280x720, P, 15 Mbit/s | 42.9 | 14.9 | 12.6 |
| 1280x720, B, 15 Mbit/s | 49.7 | 16.6 | 12.3 |
| 1280x720, CAVLC High | 42.8 | 14.0 | 10.3 |
| 1920x1080, B, 15 Mbit/s | 110.3 | 37.2 | 25.8 |
| 1920x1080, B, 25 Mbit/s | 108.7 | 36.1 | 24.3 |
| 1920x1080, P, 25 Mbit/s | 88.1 | 27.7 | 21.2 |

The GPU starts on each slice while the CPU is still parsing the next ones, so most GPU work (about 5 ms per 720p
picture, 12 ms per 1080p picture) is hidden in the parse time. The CPU parse sets the speed. 1080p30 decodes in
real time; 1080p60 does not yet. B clips: 4 references, 3 B pictures, b-pyramid, weighted prediction.

Measured with `bench/bench.xex`, three runs per row. Every GPU picture was compared with FFmpeg's software output:
0 mismatches.

MBAFF (1920x1080 interlaced, x264, 35% field macroblocks) is bit-exact on the GPU but slower than software:
105 ms per picture against 85 ms for FFmpeg on a deblocked 5-slice clip, 110 ms against 39 ms on a one-slice
intra clip. The CPU parse and job building take longer than a whole software decode. That is why it is off unless
the app asks for it.

## Build

Needs the Xbox 360 SDK (its compiler, `fxc` and `imagexex`) and Python 3.

```
set XEDK=C:\Program Files (x86)\Microsoft Xbox 360 SDK
python build.py
```

Output in `build/`: `avcodec.lib`, `avutil.lib`, `pthreads.lib`, `x360hw.lib`, `player.xex`, `bench.xex`.

## Use

The library plugs into FFmpeg's own decoding calls:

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

`x360hw_allow_interlaced(1)` before `avcodec_open2` sends MBAFF streams to the GPU too. `x360hw_wait(frame)` is
needed only when the CPU reads the planes.

`examples/player` is a complete program: it plays `game:\clip.h264` (Annex B) in a loop. `bench` decodes the same
file with FFmpeg and with the GPU path, checks every picture and writes the times to `game:\bench.txt`.
`bench/make_clip.ps1` makes a suitable test clip with FFmpeg and libx264 on a PC.

How it works in detail: [docs/DESIGN.md](docs/DESIGN.md).

## Roadmap

1. Sub-8x8 motion partitions and field pictures (PAFF) on the GPU. Of the 167 official H.264 conformance streams
   tested, 27 decode fully on the GPU today; most of the others need one of these two. Up to the first picture
   the GPU path cannot build, all 167 are bit-exact with FFmpeg.
2. Switch to software inside the decoder when a stream needs it, without reopening.
3. Faster MBAFF, then 1080p60 (the CPU parse is the limit).
4. HEVC: research.

## License

LGPL 2.1 or later ([LICENSE](LICENSE)), the license of the FFmpeg code this extends, so apps can link it on the
same terms as FFmpeg itself. FFmpeg is in `ffmpeg/`, from the XBMC-360 Xbox 360 port of FFmpeg 1.2.12, with the
changes listed in [docs/DESIGN.md](docs/DESIGN.md).
