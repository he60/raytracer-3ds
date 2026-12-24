# Ray Forest

Walk through an endless ray-traced forest on the Nintendo 3DS, in glasses-free 3D. As in the
[demo](../README.md) next to it, the processor computes every ray and the graphics chip is not used.
It is meant for the New 3DS; it should start on an old one, but slowly.

## Controls

| Control | Action |
|---|---|
| Circle Pad | Walk |
| Touch + drag, D-Pad, C-Stick | Look around |
| L / R (hold) | Move the sun: back in time / forward |
| A | Next season: autumn, summer, winter |
| B | Automatic walk along the river on / off |
| X | Quality: automatic, then five fixed levels |
| Y | Show the rays: bright points are traced, dark ones are interpolated |
| ZL / ZR (New 3DS) | Paler / stronger colors |
| SELECT | Gyro on / off |
| 3D slider | Depth; off is faster |
| START | Exit |

## Sound

Wind, the river, birds, crickets, an owl, your steps,
and music: three pieces for piano, flute and strings, written for this forest. The sounds change with the season, the time of day and
the place: turn your head and they stay where they are. The console needs its own sound program in
`/3ds/dspfirm.cdc`, as for most homebrew with sound; without it the forest is silent.

Touch "Sound settings" to set the volume of the wind and steps, the river, the animals and the music.
The volumes are kept in `/3ds/ray-forest.txt`.

## How it works

- **Trees** are exact cones and spheres, not triangles. The edges of branches and the gaps between
  leaves are cut out when a ray hits them. 64 m of forest repeat without a visible seam.
- **Finding trees:** each strip of 16 columns lists the trees it can see, nearest first. The height at
  which each level of branches appears on screen tells which 16 x 16 tiles have to test it.
- **Fewer rays:** the screen starts as large squares, split where their corners differ and blended where
  they agree. Sharp splits down to single pixels.
- **Cores** take the strips that were slowest in the last frame first, so that they finish together.
- **Shadows:** one ray to the sun per point within 9 m; farther, the map of sunbeams is used. Leaves take away light by the length of the way through
  them, which gives soft edges. Each cell of the ground lists the trees that can shade it.
- **River:** ripples only tilt reflections up and down, so a reflected ray stays in its strip and can
  use the same list. Rays from the mirror ball go anywhere, and walk through the forest cell by cell.
- **Sunbeams:** a map of where the sun gets through is traced a few rows per frame. The haze along
  each ray adds up the light from it.
- **Fireflies, leaves, snow and stars** are drawn last, each with one ray to see if a tree hides it.
- **Sounds** are made by the program at the start, without recordings. The sound chip plays and mixes them,
  so the processor stays free for the rays.

`source/forest.cpp` grows the forest and sets the light, `source/render.cpp` is the ray tracer,
`source/sparks.cpp` has the small lights, `source/sound.cpp` the sounds, and `source/main.cpp` the program. Threads and screen come
from `../source/engine.cpp`.

## Build and test

Run these from this folder (devkitPro is needed):

```
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD'"
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD' AUTOTEST=1"
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD' AUTOTEST=2"
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD' AUTOTEST=3"
tests/run-emulator.sh out
```

The first makes `ray-forest.3dsx`; copy it to `/3ds/` on the SD card. The tests save
pictures, timings and the sounds as WAV files. On a New 3DS, the
emulator's timings were close to the real speed (Balanced and Sharp, measured on 2026-12-24).
