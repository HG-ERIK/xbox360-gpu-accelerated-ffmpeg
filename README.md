# Hardware-accelerated FFmpeg for Xbox 360

FFmpeg's H.264 decoder with a reconstruction backend for the Xbox 360 GPU (Xenos), for homebrew built with the
Xbox 360 SDK.

The CPU runs only FFmpeg's bitstream parse (CABAC, motion vectors, coefficients) on four threads. Our own vertex
shaders rebuild the picture on the GPU: inverse transforms, motion compensation, intra prediction and the
deblocking filter, writing the Y, U and V planes straight into GPU memory, where they can be drawn as textures.
The CPU parses the next picture while the GPU builds the current one. The output is bit-exact with FFmpeg's
software decoder. Streams with features the GPU path does not handle yet go to plain FFmpeg.

## Features

| H.264 feature | Status |
|---|---|
| High profile, 8-bit 4:2:0, progressive | supported |
| CABAC | supported |
| I, P and B pictures (B: direct spatial and temporal, b-pyramid) | supported |
| Multiple reference pictures, list reordering | supported |
| Weighted prediction: explicit in P, implicit in B | supported |
| Intra 4x4, 8x8, 16x16 | supported |
| 8x8 transform | supported |
| Deblocking filter | supported |
| Multiple slices per picture | supported |
| 1280x720 | supported, tested |
| Long-term reference pictures | implemented, not tested yet |
| Weighted prediction: explicit in B | implemented, not tested yet |
| CAVLC (Baseline, Main and High profile) | supported |
| Interlaced, MBAFF, PAFF | not yet (software fallback) |
| Standard FFmpeg hwaccel interface (`get_format`) | not yet |
| 1920x1080 | supported, tested |
| HEVC | research |

## Speed

Xbox 360, 1280x720 at 60 frames per second, four slice threads, average milliseconds per picture.

| Decoder | Game clip, 21 Mbit/s | Synthetic clip, 15 Mbit/s |
|---|---|---|
| FFmpeg, software, deblocking on | 45.9 | 29.0 |
| FFmpeg, fast mode, no deblocking (not bit-exact) | 16.9 | 13.7 |
| x360hw, CPU parse | 11.9 | 9.4 |
| x360hw, GPU finishing after the parse | 5.5 | 4.8 |
| x360hw, parse to finished picture | 17.4 | 14.2 |
| x360hw, CPU and GPU overlapped (time per picture) | 11.9 | 9.4 |

The GPU starts on each slice while the CPU is still parsing the next ones, so most GPU work is hidden in the parse
time. Overlapped, the CPU parse sets the speed: about 84 pictures per second on the game clip.

Measured with `bench/bench.xex`, three runs per row (game clip: 300 pictures, x264 High profile, 8 slices; synthetic
clip: 600 pictures from `bench/make_clip.ps1`). Every GPU picture was compared with FFmpeg's software output:
0 mismatches.

1920x1080, x264 High profile, 8 slices, 300 pictures, average milliseconds per picture:

| Decoder | B pictures, 15 Mbit/s | B pictures, 25 Mbit/s | P only, 25 Mbit/s |
|---|---|---|---|
| FFmpeg, software, deblocking on | 111.2 | 109.7 | 88.9 |
| FFmpeg, fast mode, no deblocking (not bit-exact) | 38.7 | 36.0 | 26.9 |
| x360hw, CPU and GPU overlapped (time per picture) | 30.7 | 29.2 | 20.9 |

1080p30 decodes in real time; 1080p60 does not yet (the CPU parse is the limit). B clips: 4 references, 3 B
pictures, b-pyramid, weighted prediction. 0 mismatches.

## Build

Needs the Xbox 360 SDK (its compiler, `fxc` and `imagexex`) and Python 3.

```
set XEDK=C:\Program Files (x86)\Microsoft Xbox 360 SDK
python build.py
```

Output in `build/`: `avcodec.lib`, `avutil.lib`, `pthreads.lib`, `x360hw.lib`, `player.xex`, `bench.xex`.

## Use

```c
#include "x360hw.h"

x360hw_init(device);                          /* once, before any FFmpeg decoder, on the device thread */
AVCodecContext *c = x360hw_open(1280, 720);   /* NULL: use plain FFmpeg */

int got;
if (x360hw_decode(c, &packet, &got) == X360HW_UNSUPPORTED) {
    /* close, continue with plain FFmpeg from the next keyframe */
}
if (got) {
    X360HwPicture pic;
    x360hw_picture(&pic);                     /* pic.tex[0..2]: Y, U, V as L8 textures */
    D3DDevice *d = x360hw_lock();             /* the library draws from its own threads */
    /* draw the textures, Present */
    x360hw_unlock();
}
x360hw_close(&c);
```

`examples/player` is a complete program: it plays `game:\clip.h264` (Annex B) in a loop. `bench` decodes the same
file with FFmpeg and with the GPU path, checks every picture and writes the times to `game:\bench.txt`.
`bench/make_clip.ps1` makes a suitable test clip with FFmpeg and libx264 on a PC.

How it works in detail: [docs/DESIGN.md](docs/DESIGN.md).

## Roadmap

1. Full H.264: B pictures, multiple references, weighted prediction, CAVLC, interlaced; tested with the official
   conformance bitstreams.
2. Standard FFmpeg hwaccel interface: choose the GPU format in `get_format`, get GPU textures in `AVFrame`.
3. 1080p30, then 1080p60 depending on the bitrate (parsing on the CPU sets the limit).
4. HEVC: research.

## License

LGPL 2.1 or later ([LICENSE](LICENSE)), the license of the FFmpeg code this extends, so apps can link it on the
same terms as FFmpeg itself. FFmpeg is in `ffmpeg/`, from the XBMC-360 Xbox 360 port of FFmpeg 1.2.12, with the
changes listed in [docs/DESIGN.md](docs/DESIGN.md).
