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

- CPU end stage: the B pictures' motion vector edge masks are cheaper (one block for a uniform macroblock) and
  run while the feeder sends the last slices; the job fill reads FFmpeg's caches, not the tables just written.

Decode call time per access unit and wall time per picture, ms (bench, 300 pictures, 3 runs):

| Clip | avg | p99 | max | wall |
|---|---|---|---|---|
| 1080p B 15 Mbit/s | 24.8 | 40.6 | 180 | 24.8 |
| 1080p B 25 Mbit/s | 23.1 | 37.2 | 171 | 23.2 |
| 1080p P 25 Mbit/s | 19.4 | 31.1 | 171 | 21.0 |
| 720p B (b_spatial) | 11.8 | 19.3 | 87 | 11.8 |
| 720p P game clip | 12.1 | 18.0 | 85 | 12.2 |
| 720p CAVLC High | 9.4 | 14.3 | 82 | 10.3 |

The max is always the first picture: the GPU decoder opens inside that call.

## Not done

- Long-term references and explicit weighted B: implemented, not tested (x264 cannot make such clips; needs the
  conformance bitstreams).
- Interlaced on the GPU: not done. Interlaced streams (frame_mbs_only_flag 0) decode in software: get_format
  does not offer AV_PIX_FMT_X360 (checked with a 1080i MBAFF clip). PAFF test clips cannot be made locally (x264
  encodes MBAFF only, Quick Sync does not start on the Dell): needs the conformance streams. MBAFF on the GPU is a
  large job: in the local 1080i x264 clip 35% of the macroblocks are field macroblocks, mixed with frame pairs in
  the same picture, so every GPU stage changes. Milestones, each checked against FFmpeg software:
  1. Job and tile layout for macroblock pairs (a field macroblock covers every second row of the pair), IDCT
     into that layout.
  2. Motion compensation from reference fields (parity from the reference index, field vector units, chroma
     offset for the opposite parity).
  3. Intra prediction with the MBAFF neighbour rules (pair decode order, frame/field neighbour pairs) and the
     dependency levels for it.
  4. MBAFF deblocking: mixed frame/field edges, the 8-segment left edge, field rows inside field macroblocks,
     and the vector masks per field.
  Only the whole set gives a picture to compare, so the first bit-exact result comes after step 4; the GPU MC
  check mode (gpu_deblock_test bit 2) can check steps 1-2 on their own.
- 1080p60: not real time (the CPU parse is the limit).
- CABAC decode speed: 720p P game clip, per picture, summed over the slice threads: macroblock decode 26.8 ms (of
  it the residual 17.6), GPU job fill 6.3; one slice alone takes 7.9 of the 9.8 ms. The bin decoder is already
  branchless and keeps its state in registers; its cost is the chain of dependent table loads per bin. Tried, no
  gain: cntlzw for the renormalisation (slower), 5 slice threads (slower), the greater-than-1 loop's context in
  a register (same). Bitstream prefetch: the stream is a few hundred cache lines per picture, too few to matter.
- Sub-8x8 motion partitions (4x4, 4x8, 8x4): the GPU path reports them as unsupported.

## Next steps

1. Software fallback inside FFmpeg (today the app reopens a plain decoder on AVERROR_PATCHWELCOME): on an
   unsupported slice header, copy the reference pictures from the GPU planes into FFmpeg's buffers and continue
   in software.
2. Sub-8x8 partitions on the GPU (common in other encoders' streams).
3. Conformance bitstreams (needs the owner's OK to download).
