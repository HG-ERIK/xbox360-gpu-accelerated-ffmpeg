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
- Interlaced on the GPU: MBAFF without deblocking is done; field pictures (PAFF), MBAFF with deblocking and MBAFF
  slices that do not start a macroblock pair row are still reported as unsupported (software decode). PAFF test
  clips cannot be made locally (x264 encodes MBAFF only, Quick Sync does not start on the Dell): needs the
  conformance streams. MBAFF milestones, checked against FFmpeg software on 1080i x264 clips (35% field
  macroblocks, made with tinterlace from a progressive clip, deblocking off):
  1. Intra, tile layout for macroblock pairs: done (I clip bit-exact).
  2. Motion compensation from reference fields: done (P clip bit-exact).
  3. B pictures (field implicit weights): done (B clip bit-exact, all 1088 rows).
  4. MBAFF deblocking: next. Plan: FFmpeg's loop filter computes the edges on the CPU (it has every MBAFF rule)
     and records them through ff_h264_deblock_hook with the row stride; vertical edges as one job per pixel row
     (the mixed left edge changes per row), horizontal edges per macroblock with a field macroblock seen as 16
     rows of its parity, plus the frame macroblock under a field pair whose top edge FFmpeg filters twice in field
     mode. Order per pair diagonal: all vertical edges of the pair, then the top macroblock's horizontal edges,
     then the bottom one's. First as a C model on the GPU output (bit-exact check of the job model), then the
     shaders.
  The MBAFF parse is serial on the local clips (one slice per picture): 70-124 ms per 1080i picture.
- Progressive clips got 0.4-0.9 ms slower per picture with MBAFF stage 1 (g720 12.27 -> 12.73, hd30_15m 24.91 ->
  25.82; bisected: most of it in stage 1). The CPU parse time is what grew. Not the intra job loop (a template
  without the MBAFF branches: same), not the field byte store in gpujob_fill (moved last: same), not the shaders
  (plain variants made byte-identical to the old ones: same). Stopped after these three tries; cause open.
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
