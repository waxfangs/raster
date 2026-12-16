RASTER 0.2 - a video processor for the TrimUI Brick Pro (unit 1, stage 1)

Put videos in Apps/RASTER/clips, then open Raster from Apps.

The picture runs through ten processes, left to right:
  TIM  TIME      each part of the picture comes from a different moment (slit-scan)
  PAT  PATTERN   waves, rings, spiral, checker, dots, noise, plasma: mixed in, bending
                 the picture, or a matte for KEY
  GEO  GEO       turn, zoom, pan, tile, pixelate, spin
  MIR  MIRROR    mirror a half or a quarter, or a kaleidoscope (2 to 16 slices)
  BND  BEND      the picture warps itself, by its edges, brightness, color, waves or noise
  KEY  KEY       clip B (the next clip in the folder), an echo, or the pattern, keyed in;
                 blend modes; HOLD B freezes B's frame
  GLT  GLITCH    pixel sort, block shift, mosh smear, dither
  FBK  FEEDBACK  the last frame, turned and zoomed, keyed or mixed back in
  SCN  SCAN      Rutt-Etra scan lines pushed by brightness: across, down, grid or rings
  COL  COLOR     hue, palette, posterize, solarize, RGB split

  D-pad left/right  choose a process        A        on / off
  D-pad up/down     change its mode         B        reset it
  Right stick       its two main settings   X        freeze the clip
  Left stick        its position / drift    Y        nudge (small random change)
  L2 / R2           less / more             MENU     its settings (one list)
  L1 / R1           previous / next clip    SELECT   hide the screen text
  Hold SELECT       its settings (same as MENU)
  START             RESAMPLE: record what you see to clips/rs_001.mp4 (again to stop)
  Hold L2 + R2      quit (hold MENU works too, if your Brick sends MENU)

Pixel sort and mosh smear are made on the graphics chip, so they are close cousins of
the real things: sorting creeps in over a few frames, and the smear follows the motion
it finds between frames rather than breaking the video file.

Recordings are 640x480, 30 fps MPEG-4, no sound. Load one back with L1/R1 and
process it again. A flash limiter keeps feedback from strobing (controls.cfg).

If MENU does nothing: raster-log.txt lists every button you press ("input: ...").
Find the line for MENU and put its number in controls.cfg as raw_menu.

If something goes wrong, raster-log.txt and launch-log.txt in this folder say what.

Uses FFmpeg (LGPL 2.1, licenses/FFmpeg-LGPL-2.1.txt), built from source by
trimui/build-ffmpeg.sh, and DejaVu Sans Mono (licenses/DejaVu.txt).
