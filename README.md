# Xbox 360 GPU-accelerated FFmpeg

FFmpeg for Xbox 360 homebrew with H.264 decoding on the console's GPU. 720p at 60 frames per second and 1080p at 30
play in real time; FFmpeg alone takes about 43 ms for a 720p picture, too slow even for 30 frames per second.

The CPU reads the bitstream and the GPU builds the picture. The output is the same, pixel for pixel, as FFmpeg's
software decoder. Other codecs, and H.264 streams the GPU path does not support, decode in software. The base is the
XBMC-360 port of FFmpeg 1.2, and the API is FFmpeg's own.

## Try it

You need a console that runs homebrew (RGH, JTAG or a devkit).

1. Download `player.zip` from [Releases](https://github.com/HG-ERIK/xbox360-gpu-accelerated-ffmpeg/releases) and unpack it.
2. Copy the folder to the console and start `player.xex`.
3. Pick a video. A plays and pauses, B goes back to the list, Back quits.

The player shows the resolution, frame rate, decode time per picture and whether the GPU or the CPU is decoding. It
has no sound and reads raw `.h264` files only. To convert an MP4 or MKV that contains H.264, run this on a PC and copy
the result next to `player.xex`:

```
ffmpeg -i movie.mp4 -an -c:v copy movie.h264
```

## What works on the GPU

| | H.264 feature | Notes |
|---|---|---|
| ✅ | Baseline, Main and High profile, 8-bit 4:2:0 | |
| ✅ | CABAC and CAVLC | |
| ✅ | I, P and B pictures | direct spatial and temporal, b-pyramid |
| ✅ | Multiple reference pictures, list reordering | |
| ✅ | Weighted prediction | explicit and implicit |
| ✅ | All intra modes except PCM, 4x4 and 8x8 transform | |
| ✅ | Motion partitions down to 4x4 | |
| ✅ | Deblocking filter | |
| ✅ | Multiple slices per picture | |
| ✅ | Sizes up to 2560x1440 | larger streams decode in software |
| ✅ | Interlaced: MBAFF and PAFF | off by default, MBAFF is slower than software |
| ⬜ | 10-bit, 4:2:2, 4:4:4 | software |
| ⬜ | HEVC | not started |

## Speed

Milliseconds per picture (x264 High profile, 8 slices, 2 B frames, 300 pictures):

| Clip | Mbit/s | FFmpeg | With the GPU | Needed for real time |
|---|---|---|---|---|
| 854x480, 120 fps | 6 | 18.7 | 5.2 | 8.3 |
| 1280x720, 60 fps | 10 | 43.4 | 10.7 | 16.7 |
| 1920x1080, 30 fps | 15 | 99.5 | 23.5 | 33.3 |
| 1920x1080, 60 fps | 20 | 97.8 | 21.1 | 16.7 |
| 2560x1440, 30 fps | 25 | 195.6 | 42.0 | 33.3 |
| 3840x2160, 30 fps | 40 | 433.3 | software | 33.3 |

1080p60 runs at about 47 frames per second. The CPU's bitstream parsing is the limit there.

## Use it in your own program

Call FFmpeg as usual and set one callback:

```c
#include "x360hw.h"

x360hw_init(device);                          /* once, before any FFmpeg decoder, on the device thread */

AVCodecContext *c = avcodec_alloc_context3(&ff_h264_decoder);
c->get_format = x360hw_get_format;            /* picks AV_PIX_FMT_X360 when the GPU decoder can open */
avcodec_open2(c, &ff_h264_decoder, NULL);

int got;
int r = avcodec_decode_video2(c, frame, &got, &packet);
if (r == AVERROR_PATCHWELCOME) {
    /* a feature the GPU path does not support: close, go on with plain FFmpeg */
}
if (got && frame->format == AV_PIX_FMT_X360) {
    X360HwPicture *pic = (X360HwPicture *)frame->data[3];   /* pic->tex[0..2]: Y, U, V as L8 textures */
    D3DDevice *d = x360hw_lock();             /* the library draws from its own threads */
    /* draw the textures, Present */
    x360hw_unlock();
}
x360hw_close(&c);
```

Options:

| | |
|---|---|
| `CODEC_FLAG_LOW_DELAY` | no reordering delay, for streaming |
| `skip_loop_filter` | no deblocking on the chosen pictures: less GPU work, lower quality |
| `x360hw_frame_hold` | keeps up to 4 decoded pictures, so a player can decode ahead |
| `x360hw_allow_interlaced(1)` | interlaced streams on the GPU |

[examples/player](examples/player/main.cpp) is the complete source of the player. Link `x360hw.lib`, `avcodec.lib`,
`avutil.lib` and `pthreads.lib`.

## Build

Needs the Xbox 360 SDK and Python 3.

```
set XEDK=C:\Program Files (x86)\Microsoft Xbox 360 SDK
python build.py
```

The libraries, `player.xex` and `bench.xex` go to `build/`. `bench` decodes `game:\clip.h264` with FFmpeg and with the
GPU, compares every picture and writes the times to `game:\bench.txt`.

## Testing

- 167 ITU-T H.264.1 conformance streams: 145 decode fully on the GPU. The other 22 match FFmpeg up to the first
  picture the GPU path does not support.
- 75 damaged streams finished without a hang or crash.
- 120 streams in a row (about 95 minutes) matched FFmpeg on every picture.

Known issue: free memory drops by about 120 KB each time a decoder is opened and closed when stream sizes are mixed.
The cause is not known yet.

How it works inside: [docs/DESIGN.md](docs/DESIGN.md).

## License

LGPL 2.1 or later ([LICENSE](LICENSE)), the same as FFmpeg.
