# State

## Done (verified bit-exact against FFmpeg software on the console)

- High profile 8-bit 4:2:0 progressive, CABAC and CAVLC (Baseline, Main, High).
- I, P and B pictures: multiple references, list reordering, direct spatial and temporal, b-pyramid.
- Weighted prediction: explicit in P pictures, implicit in B pictures.
- 1280x720 and 1920x1080.
- First picture: slice threads now run in parallel from the first picture on (was serial).
- Standard FFmpeg interface: `get_format` (x360hw_get_format) picks `AV_PIX_FMT_X360`; the frame's textures and
  planes are in `AVFrame.data[3]` (X360HwPicture). Bench and player use only FFmpeg's own calls. The GPU decoder
  opens inside the first decode call, so that call takes about 90 ms (720p) or 180 ms (1080p) longer.

Worst and 99th percentile parse time per picture (bench, 300 pictures, 3 runs):

| Clip | avg | p99 | max |
|---|---|---|---|
| 1080p B 15 Mbit/s | 28.5 | 40.9 | 76.1 |
| 1080p B 25 Mbit/s | 26.9 | 37.7 | 68.1 |
| 1080p P 25 Mbit/s | 18.5 | 31.2 | 66.6 |
| 720p B (b_spatial) | 13.0 | 19.5 | 36.8 |
| 720p P game clip | 11.5 | 18.0 | 35.4 |
| 720p CAVLC High | 10.8 | 15.5 | 31.9 |

The max is always the first picture (IDR plus about 13 ms of one-time table setup in FFmpeg).

## Not done

- Long-term references and explicit weighted B: implemented, not tested (x264 cannot make such clips; needs the
  conformance bitstreams).
- Interlaced (PAFF, MBAFF): not started.
- 1080p60: not real time (the CPU parse is the limit).
- Sub-8x8 motion partitions (4x4, 4x8, 8x4): the GPU path reports them as unsupported.

## Next steps

1. Software fallback inside FFmpeg (today the app reopens a plain decoder on AVERROR_PATCHWELCOME): on an
   unsupported slice header, copy the reference pictures from the GPU planes into FFmpeg's buffers and continue
   in software.
2. Sub-8x8 partitions on the GPU (common in other encoders' streams).
3. Conformance bitstreams (needs the owner's OK to download).
