RASTER 0.11 - a video processor for the TrimUI Brick Pro (unit 1)

INSTALLING: merge the Apps folder onto the SD card. If your computer or iPad asks to
"Replace" the Apps folder, don't: that would delete your other apps and clips. Open
Apps on the card and copy just the RASTER folder's files in instead.

Put videos in Apps/RASTER/clips, then open Raster from Apps. 720p or 1080p at 30 fps
(H.264) works best. 4K is too big for the Brick and is refused.

The picture runs through these processes, left to right:
  CLP  CLIP      how the clip plays: forward, reverse or bounce, an eighth to double speed
  TIM  TIME      each part of the picture comes from a different moment (slit-scan)
  PAT  PATTERN   waves, rings, spiral, checker, dots, noise, plasma: mixed in, bending
                 the picture, or a matte for KEY
  GEO  GEO       turn, zoom, pan, tile, pixelate, spin
  MIR  MIRROR    mirror a half or a quarter, or a kaleidoscope (2 to 16 slices)
  BND  BEND      the picture warps itself, by its edges, brightness, color, waves or noise
  KEY  KEY       clip B (chosen in CLIPS, or the next one), an echo, or the pattern, keyed in;
                 blend modes; HOLD B freezes B's frame. B FROM: B LOOP / B BOUNCE (see below)
  GLT  GLITCH    pixel sort, block shift, mosh smear, dither, tape
  FBK  FEEDBACK  the last frame, turned and zoomed, keyed or mixed back in
  SCN  SCAN      Rutt-Etra scan lines pushed by brightness: across, down, grid or rings
  COL  COLOR     hue, palette, posterize, solarize, RGB split

  D-pad left/right  choose a process        A        on / off
  D-pad up/down     change its mode         B        reset it
  Right stick       its two main settings   X        freeze the clip (hold: LOOKS)
  Left stick        its position / drift    Y        nudge (small random change; hold: undo)
  L2 / R2           less / more             MENU     its settings (one list)
  L1 / R1           previous / next clip    SELECT   hide the screen text
  Hold SELECT       its settings (same as MENU)
  START             RESAMPLE: record the picture to recordings/rs_001.mp4 (again to stop)
  Click right stick SNAPSHOT: save the picture to snapshots/snap_001.png (SELECT + X too)
  SELECT + A        LOOP: learn your stick moves, then play them back (see below)
  SELECT + B        end a MORPH
  SELECT + Y        SURPRISE: a whole new set-up (hold Y to undo, save it in LOOKS)
  SELECT + R1       TAP: tap a beat for WOBBLE: TAP and LOOP (see below)
  Hold START        CLIPS: choose another clip
  Hold L2 + R2      quit (hold MENU works too, if your Brick sends MENU)

UNDO: hold Y to take back your last change, and keep holding to go further back (40 steps).

SLOW MOTION is smoothest with clips filmed at 60, 120 or 240 fps. Reverse can pause for a
moment when it starts, while the Brick reads that part of the clip.

SCREEN BRIGHTNESS: click the left stick in for bright, brightest, and back to normal. It's
only for the Brick's screen: recordings come out the same.

WHERE YOU LEFT OFF: RASTER opens on the clip you had, with every process as you left it
  (and clip B). Kept in session.cfg, on quitting and every 20 seconds. If that clip is
  gone, or it was the camera, CLIPS opens, still with your set-up. A fresh start: LOOKS,
  1 CLEAN SLATE.

CLIPS: up / down picks, A opens, B goes back, Y makes a clip the second one (B) for KEY.
  X deletes a clip or recording from the card: press X twice on the same one. (Not the
  one playing, or clip B.) From the visuals, hold START.

CAMERA: live video from a USB camera.
  1. Plug it into the USB-C port. On the camera's own menu choose PC Camera (not saved
     files). RASTER can be open already: it keeps looking.
  2. CAMERA appears at the top of CLIPS, with its live picture. A opens it, like a clip.
     Every process, LOOKS, MORPH, LOOP, SNAPSHOT and recording work on it.
  3. As clip B: press Y on CAMERA, and open a clip with A. Or the other way round: open
     CAMERA with A, and press Y on a clip to blend in a loop of it.
  SELECT + left/right   mirror          X   FREEZE: hold this picture, press again: live
  SELECT + up/down      flip            (mirror and flip are remembered)
  Speed and reverse are off for live video. If the camera is unplugged, its last picture
  stays; plug it in, choose PC Camera again, and it carries on by itself. With the camera,
  a recording follows the clock, so if the Brick falls behind some frames are doubled.
  With the camera as clip B, L1/R1 go through your clips and leave the mix alone.
  RASTER picks 640x480 or 320x240, whichever is smoother, MJPEG or YUYV. If the camera
  doesn't show up: quit RASTER, then look in raster-log.txt, the "camera:" lines.

B LOOP: two videos blended, without the Brick working twice as hard. KEY plays the first
  4 seconds of clip B round and round from memory (a whole clip, if it's shorter), so
  only one video is ever being read from the card. It plays live the first time through
  while it learns those seconds; then LOOP shows next to B's name at the top. Choosing a
  clip B with Y in CLIPS turns it on. In KEY's settings, B FROM picks: B LOOP (round and
  round), B BOUNCE (there and back, so it never jumps), or CLIP B (the whole clip, live,
  like before). B is kept at half size, a little softer than the main clip; it's mixed in,
  so that suits it. BLEND picks how the two mix, KEY BY whether B's light or dark parts
  show, L2 / R2 how much of B, the left stick where B sits.

LOOKS (hold X): whole set-ups to start from. 100 places: 1-25 start as looks that come
  with RASTER, 26-100 are empty for yours. A uses a look. Y saves what you have now into
  the highlighted place (press twice to replace, any place, even 1-25). START puts the
  original back in places 1-25. LEFT / RIGHT jump 10, L1 goes to the top, R1 to the first
  empty place. Everything you save is kept in looks.cfg (older saves move to 26 onward).

MORPH: in LOOKS, press SELECT on a look. Now the left stick slides from the picture you
  had (left) to that look (right), and stays where you leave it. MORPH and how far shows
  at the top. Processes that are on in only one of the two fade in or out. Other changes
  you make are kept until you slide again. SELECT + B ends it, right where it is.

LOOP: press SELECT + A and move the sticks and triggers (up to 20 seconds; LEARN shows at
  the top). Press SELECT + A again and Raster plays those moves back, over and over, so
  your hands are free. Only what you moved is looped, and the end glides back into the
  start with no jump. The right-stick box draws the path of your moves. Move a setting
  the loop is moving and it's yours again. SELECT + A a third time stops it. A loop can
  slide a MORPH too: start the morph first, then learn the loop with the left stick.
  A loop plays at the same speed in a recording as on the screen.

TAP: SELECT + R1, in time, two or more times: it shows the speed (from your last 4 taps). WOBBLE: TAP waves once a beat and starts on your tap, so tap once more any time
  to put it back on the beat. A LOOP learned after tapping is cut to whole beats. Until
  you tap, TAP is 120 a minute.

BATTERY: shown at the top, next to FPS ("+" while charging, red when it's low).

SNAPSHOT: click the right stick, any time, even while recording. 640x480 PNG, none of
  the screen text. If the click does nothing, see raw_r3 in controls.cfg.

WOBBLE (in every process's settings) moves a setting by itself: SLOW, MEDIUM, FAST, or TAP
(one wave a beat, to the beat you tap with SELECT + R1). WOBBLE MOVES picks
which one. WOBBLE FROM picks what drives it: its own CLOCK, the CHAIN (the wobble of
the process before it pushes this one around) or the PICTURE's changing brightness.

If the picture goes black or stuck, a line on the screen says which process did it.

Pixel sort and mosh smear are made on the graphics chip, so they are close cousins of
the real things: sorting creeps in over a few frames, and the smear follows the motion
it finds between frames rather than breaking the video file.

While recording, the screen shows only the picture and a red dot. SELECT brings the
settings up and hides them again. None of the text is ever in the recording.

Recordings are 640x480, 30 fps MPEG-4, no sound. Load one back with L1/R1 and
process it again. A flash limiter keeps feedback from strobing (controls.cfg).

If MENU does nothing: raster-log.txt lists every button you press ("input: ...").
Find the line for MENU and put its number in controls.cfg as raw_menu.

If something goes wrong, raster-log.txt and launch-log.txt in this folder say what. The
ones from the time before are kept as raster-log-last-time.txt and launch-log-last-time.txt.

Uses FFmpeg (LGPL 2.1, licenses/FFmpeg-LGPL-2.1.txt), built from source by
trimui/build-ffmpeg.sh, and DejaVu Sans Mono (licenses/DejaVu.txt).
