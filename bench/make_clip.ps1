# Makes a synthetic 720p60 test clip in the format the GPU path supports today (High profile, CABAC,
# P pictures only, one reference, no weighted prediction, 8 slices per picture), with FFmpeg and libx264 on a PC.
#   powershell -ExecutionPolicy Bypass -File bench\make_clip.ps1 [-Out clip.h264] [-Seconds 10] [-Bitrate 15M]
param([string]$Out = "clip.h264", [int]$Seconds = 10, [string]$Bitrate = "15M")
ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=1280x720:rate=60" -t $Seconds `
    -c:v libx264 -profile:v high -preset medium -pix_fmt yuv420p -b:v $Bitrate -maxrate $Bitrate -bufsize $Bitrate `
    -x264-params "ref=1:bframes=0:weightp=0:slices=8:keyint=600" -f h264 $Out
