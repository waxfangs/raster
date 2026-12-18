RASTER 0.1 - a video processor for the TrimUI Brick Pro (proof 1)

Put videos in Apps/RASTER/clips, then open Raster from Apps.

Big phone videos (4K, or 60 fps) may play in slow motion: the Brick decodes them
in software. For full speed, shrink them on a computer first, for example:
  ffmpeg -i in.mov -vf "scale=-2:720,fps=30" -c:v libx264 -crf 20 -an out.mp4

The picture runs through four processes, left to right:
  TIM  TIME      each part of the picture comes from a different moment (slit-scan)
  BND  BEND      the picture warps itself, by its edges, brightness, color, waves or noise
  FBK  FEEDBACK  the last frame, turned and zoomed, keyed or mixed back in
  COL  COLOR     hue, palette, posterize, solarize, RGB split

  D-pad left/right  choose a process        A        on / off
  D-pad up/down     change its mode         B        reset it
  Right stick       its two main settings   X        freeze the clip
  Left stick        its position / drift    Y        nudge (small random change)
  L2 / R2           less / more             MENU     its settings (one list)
  L1 / R1           previous / next clip    SELECT   hide the screen text
  START             RESAMPLE: record what you see to clips/rs_001.mp4 (again to stop)
  Hold MENU         quit

Recordings are 640x480, 30 fps MPEG-4, no sound. Load one back with L1/R1 and
process it again. A flash limiter keeps feedback from strobing (controls.cfg).

If something goes wrong, raster-log.txt and launch-log.txt in this folder say what.

Uses FFmpeg (LGPL 2.1, licenses/FFmpeg-LGPL-2.1.txt), built from source by
trimui/build-ffmpeg.sh, and DejaVu Sans Mono (licenses/DejaVu.txt).
