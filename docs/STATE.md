# State

## Done (verified bit-exact against FFmpeg software on the console)

- High profile 8-bit 4:2:0 progressive, CABAC and CAVLC (Baseline, Main, High).
- I, P and B pictures: multiple references, list reordering, direct spatial and temporal, b-pyramid.
- Weighted prediction: explicit in P pictures, implicit in B pictures.
- Any size up to 2560x1440 (160x90 macroblocks). Larger streams fall back to FFmpeg software.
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

## Sizes and frame rates

x264 High, 8 slices, 2 B frames, game footage, 300 pictures. Wall time per picture, ms:

| Clip | Mbit/s | FFmpeg | GPU | needed |
|---|---|---|---|---|
| 854x480 120 fps | 6 | 18.7 | 5.2 | 8.3 |
| 1280x720 60 fps | 10 | 43.4 | 10.7 | 16.7 |
| 1920x1080 30 fps | 15 | 99.5 | 23.5 | 33.3 |
| 1920x1080 60 fps | 20 | 97.8 | 21.3 | 16.7 |
| 2560x1440 30 fps | 25 | 195.6 | 42.0 | 33.3 |
| 3840x2160 30 fps | 40 | 433.3 | software | 33.3 |

2560x1440 is the limit. The exported tiles and jobs must stay below 2^23 elements (memexport index range), and the
shader inputs share one vertex buffer whose float indices are exact only below 2^24. 4K would need separate vertex
buffers for the inputs and more memory than is left (IDCT lists, 20 plane sets of 12.6 MB). Above the limit the
GPU decoder does not open and FFmpeg decodes in software.

## Modes (standard FFmpeg options)

- Default: FFmpeg's reordering, every picture deblocked. `x360hw_frame_hold` keeps up to 4 output pictures
  (their planes are not reused) until `x360hw_frame_release`, so a player can decode ahead.
- `CODEC_FLAG_LOW_DELAY` (`-flags low_delay`): FFmpeg's own handling, no extra queue.
- `skip_loop_filter` (all, nonkey, bidir, nonref): the GPU skips deblocking on the same pictures FFmpeg would.
  Not bit-exact with the default output, but bit-exact with FFmpeg software using the same option.
- `CODEC_FLAG2_FAST` changes nothing on the GPU path.

GPU wait after parse / wall time per picture (ms), overlapped, all bit-exact against FFmpeg with the same
options:

| Clip | default | skip=nonref | skip=bidir | skip=all | low_delay | hold=4 |
|---|---|---|---|---|---|---|
| 720p B (b_spatial) | 5.37 / 12.44 | 4.29 / 12.25 | 3.85 / 12.19 | | 5.38 / 12.38 | |
| 720p P game clip | 5.42 / 12.67 | 5.43 / 12.80 | | 3.06 / 12.14 | 5.42 / 12.62 | 5.39 / 12.81 |

The wall time is bound by the CPU parse (about 12 ms at 720p), so skipping the filter mostly frees GPU time.
skip=nonref, bidir and nonkey are also bit-exact on 15 conformance streams (B pictures, MBAFF, weighted
prediction).

## Conformance (ITU-T H.264.1 bitstreams, AVCv1 and FRExt, 8-bit)

167 streams through bench list mode (one FFmpeg reference run, one GPU check run each): 0 mismatches, 0 errors.
145 decode fully on the GPU. The rest (22) stop at the first picture the GPU path does not build: intra PCM or
other unsupported cases, field or MBAFF slices that do not start a macroblock row, monochrome. Those streams are
tested only up to that picture. The streams are not in the repo.

Field pictures (PAFF): FFmpeg already places a field's macroblocks at frame rows 2 y + parity, so a field picture
runs on the MBAFF path as a frame of field macroblocks whose other field is absent (record intra 2, no filter; its
tiles keep the first field's final pixels, the copy-out writes them back unchanged). Each field is its own GPU
picture. References are fields: MC slot 32 + 2 x index + the field's parity (up to 16 per list); implicit weights
per slot. 39 of the 47 streams with field pictures decode fully on the GPU, all bit-exact; the other 8 stop at
slices that start inside a macroblock row or at unsupported intra. Speed (ms per frame, wall, overlapped): CVPA1
12.0, CAPA1 15.1 (CIF), Sharp_MP_Field_1 22.5 (720x480). No 1080i PAFF clip to bench (x264 encodes MBAFF only).

MR9_BT_B (MBAFF) differed from run to run in its deblocked edges: the MBAFF deblock job list is one buffer, and
the next picture's CPU refilled it while the GPU still read it. The refill now waits for the fence of the picture
that used it last.

Sub-8x8 motion partitions (4x4, 4x8, 8x4, and direct with direct_8x8_inference off) are built on the GPU: a
quadrant with more than one vector gets one luma job per 4x4 block, sorted by fraction class (per-class shaders;
one shader that branches on the class gave wrong luma on Xenos), and four chroma jobs in a row. Slices without such
quadrants use the job builder from before (McJobsOne): the combined builder made progressive clips about 1 ms per
720p picture slower. Against ec638e5: g720 12.65 ms (was 12.45), hd30_15m 25.79 (was 25.67).

Explicit weighted prediction: tested by the conformance streams (CVWP1/2/3/5). FFmpeg keeps use_weight_chroma from
an earlier slice when a P slice has no weights; the GPU applies chroma weights only with use_weight 1, as FFmpeg's
mc_part does.

## Robustness

- Damaged streams: 75 files made from 15 conformance and local clips (bit flips, truncation, dropped NAL units,
  zeroed and random bytes). All 75 finish without a hang or crash. The output differs from FFmpeg's (different
  error concealment), and some switch to software.
- Open/close: the example apps leaked about 430 KB per loaded clip (codec context freed without avcodec_close);
  fixed. FFmpeg's own allocations are back to zero after every close. Free memory still drops by about 120 KB per
  open/close cycle with streams of mixed sizes; the cause is not found (not av_malloc, not the threads), probably
  heap fragmentation in the bench.
- Soak: 120 streams in a row (1080p30, 720p game clip, 1080p game clip, 300 pictures each, about 95 minutes):
  all bit-exact, free memory 471 MB at the start, 456 MB at the end.

## Not done

- Long-term references: implemented, tested only by the conformance streams that decode on the GPU.
- Interlaced on the GPU: MBAFF is done (intra, field MC, B, deblocking), bit-exact on 1080i x264 clips (35% field
  macroblocks, made with tinterlace from a progressive clip): I, P, B without deblocking (one slice) and two clips
  with deblocking (5 slices). Field pictures (PAFF) are done too (see Conformance). MBAFF and field slices that do
  not start a macroblock row are still reported as unsupported (software decode). Off by default (the stream decodes in software, as it is
  faster there): the app turns it on with x360hw_allow_interlaced(1) before the decoder opens; the bench does. PAFF test clips cannot be made locally (x264 encodes MBAFF
  only, Quick Sync does not start on the Dell): needs the conformance streams.
  MBAFF deblocking: FFmpeg's loop filter runs in the parse (it has every MBAFF rule) and records the edges through
  ff_h264_deblock_mbaff with the row stride; slices after the first record their first pair row again at the end.
  The GPU filters them after the intra levels, per pair wave (vertical rows, then the top and the bottom
  macroblock's horizontal edges over a view of 16 rows; the frame top edge under a field pair once per parity).
  MBAFF speed, ms per 1080i picture: with deblocking 105 and 99, I 110, P 73, B 84. That is slower than FFmpeg's
  software decode of the same clips (39 ms for the one-slice I clip, 84 ms for a deblocked 5-slice clip): the
  parse itself (CABAC and job fill, 51 ms on the I clip against 39 ms for a whole software decode; cause not
  found), the job building on the feeder after a one-slice picture (26 ms) and about 900 intra levels per I
  picture (progressive: under 100).
- Progressive clips got 0.4-0.9 ms slower per picture with MBAFF stage 1 (g720 12.27 -> 12.73, hd30_15m 24.91 ->
  25.82; bisected: most of it in stage 1). The CPU parse time is what grew. Not the intra job loop (a template
  without the MBAFF branches: same), not the field byte store in gpujob_fill (moved last: same), not the shaders
  (plain variants made byte-identical to the old ones: same). Stopped after these three tries; cause open.
  Code layout (map files of f2c1718 and now): the hot parse functions have the same size (decode_mb_cabac, the
  residual and cache fill functions; gpujob_fill +48 bytes); only their addresses moved (the loop filter grew 15 KB).
  The same code linked in another order runs 12.72 ms instead of 12.46 on g720: the hot parse code (about 50 KB) is
  larger than the 32 KB instruction cache, so the layout alone moves the time by about 0.25 ms. Packing it into one
  section (#pragma code_seg, also hottest first) gave 12.68 and 12.57: no gain, not kept.
- 1080p60: 21.1 ms per picture (47 fps) on the x264 matrix clip; the CPU parse is the whole time, the GPU is hidden.
  Per picture: slice dispatch 13.5 ms (8 slices on 4 threads, the slowest slice decides), then 6.8 ms on one
  thread (B strengths 2.6, the feeder's last slices 2.8, the frame build 1.4). The feeder now runs on hardware
  thread 5 and the decoder thread feeds too while it waits (21.6 -> 21.1 ms). Tried and dropped: B strengths
  in the slice threads (the slowest slice gets longer: slower) and feeding slices in parts of 256 macroblocks
  (no gain). All six hardware threads are busy, so moving work around gains little; 60 fps needs less CPU work
  (the MC job lists cost about 11 ms per picture over all slices) or frame threading (pictures in parallel; all
  GPU per-picture state is global today).
- CABAC decode speed: 720p P game clip, per picture, summed over the slice threads: macroblock decode 26.8 ms (of
  it the residual 17.6), GPU job fill 6.3; one slice alone takes 7.9 of the 9.8 ms. The bin decoder is already
  branchless and keeps its state in registers; its cost is the chain of dependent table loads per bin. Tried, no
  gain: cntlzw for the renormalisation (slower), 5 slice threads (slower), the greater-than-1 loop's context in
  a register (same). Bitstream prefetch: the stream is a few hundred cache lines per picture, too few to matter.

## Next steps

1. Software fallback inside FFmpeg (today the app reopens a plain decoder on AVERROR_PATCHWELCOME): on an
   unsupported slice header, copy the reference pictures from the GPU planes into FFmpeg's buffers and continue
   in software.
