# Design

The CPU only parses; the GPU builds the picture. Pixels never go back to the CPU.

## Data flow

```
access unit -> FFmpeg parse (slice threads) -> job records --> GPU passes             -> Y, U, V planes
                                                                1 IDCT        coefficients -> residual
                                                                2 Inter       reference planes + residual -> tiles
                                                                3 Intra       per dependency level, tiles -> tiles
                                                                4 Deblock     edges from the records, filtered in waves
                                                                5 Detile      tiles -> planes
```

The planes of picture N are the reference of picture N+1 and what the display draws. The CPU parses N+1 while
the GPU builds N. Each slice's IDCT and motion compensation are queued as soon as the slice is parsed.

## FFmpeg changes (ffmpeg/libavcodec)

- `h264.c`: in GPU mode (`ff_h264_gpujob_mode`) `decode_slice` calls the entropy decoder but not
  `ff_h264_hl_decode_mb`. Per macroblock it writes a 80-byte record (type, partitions, motion vectors, intra modes,
  QPs, coded-block bits) and the dequantized coefficients into lists the GPU reads. Luma and chroma DC transforms
  stay on the CPU. Edge drawing, error concealment and border backups are skipped.
- Features the GPU path does not build are flagged in `ff_h264_gpujob_bad` (intra PCM, monochrome,
  interlaced slices that start inside a macroblock row, references without a plane set). `avcodec_decode_video2`
  returns `AVERROR_PATCHWELCOME` and the caller continues with plain FFmpeg.
- `get_format`: the 4:2:0 list offers `AV_PIX_FMT_X360` first. `x360hw_get_format` takes it when the GPU decoder
  opens (h264.c sets the coded size before calling get_format) and installs the hooks `ff_h264_gpujob_begin` and
  `ff_h264_gpujob_end` around each access unit's parse. `frame_start` puts the plane set's `X360HwPicture` in
  `AVFrame.data[3]`. FFmpeg's default `get_format` skips the format (hardware flag).
- `pixdesc.c`: the port's descriptor table did not follow the enum order; it does now, and `AV_PIX_FMT_X360` is in it.
- `h264_loopfilter.c`: the boundary strength tables are exported so the GPU computes the same edges.
- `h264.c`: more slice contexts than threads (`ff_h264_slice_contexts`), so all slices of a picture are
  dispatched at once.
- `h264_refs.c`: a missing reference marks the picture as damaged. `xb_thread.c`: dispatch counters (diagnostics).

## GPU passes (src/)

Vertex shaders with memexport; one work item is one block or four pixels. Integer arithmetic is done in floats
with exact rules: 8-bit values are read as `floor(t * 255 + 0.5)`, a shift as `floor(v / 2^k)`, results written as
`n / 255`. Every shader stays under 30 fetches.

1. IDCT (`gpu_idct.cpp`, `dec_idct4/8`): coefficients to an int residual buffer, `(idct + 32) >> 6` unclipped.
2. Inter (`dec_mc_luma0..5`, `dec_mc_chroma`): one shader per quarter-pel class. Reference planes are read as
   clamped L8 textures, which equals FFmpeg's edge emulation.
3. Intra (`dec_i16_*`, `dec_i8_*`, `dec_i4_*`, `dec_c8_*`): every intra block gets a level, 1 + the highest level
   of the intra blocks it reads; each level is one export step.
4. Deblock (`db_*`): macroblocks are stored in tiles by wave (x + y). Each wave is one vertical-edge and one
   horizontal-edge step; 720p takes 248 steps.
5. Detile (`gd_detile_*`): tiles to planes with a 256-byte aligned pitch, read through LIN_L8 texture headers.

20 plane sets: 16 for the decoder (references and pictures waiting for output) and 4 the app may hold.

## Checking

`bench/bench.cpp` hashes every picture of the GPU path and compares it with FFmpeg's software output (deblocking
on, C loop filter; the VMX loop filter is not bit-exact and is never used for the reference).
