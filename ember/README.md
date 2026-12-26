# Ember

A small game in [Ray Forest](../forest): an endless night, a dead fire, and a light that is only there in the river.
It has five parts and two endings, and can be played from start to end. The plan is in [STORY.md](STORY.md) (it tells the whole story).

Made for the New 3DS. The forest and its tracer are those of Ray Forest, built with `EMBER` defined;
`source/fire.h` has the light, the shadows and the flames.

- **Shadows** are traced from every point to the flames. For each of 256 directions around the fire there is a list
  of the trees and rocks that stand there, so a ray only tests a few of them.
- **The light moves** with the flames, and so do all shadows. They get softer with the distance.
- **The torch** in the hand is a second light with shadows of its own.
- **Footprints** tilt the snow, so each has a dark and a bright wall. **Ice** mirrors the sky and shows the ember inside it.
- **The Wisp in the dark** carries the second traced light: each time it rings, it throws the shadows of the trees for a moment.
- **The morning** moves the sun, melts the snow in patches and lets the seasons pass, all while the shadows are traced.
- **Far shadows** come from a map that takes several pictures to trace. While the sun or the moon moves, they slide along by the
  height of what casts them, and a new map fades in over the old one, so they never jump back.
- **The mist** glows around the fire, with dark beams behind the trunks.
- **Fine patterns** (`source/skin.cpp`: leaves, needles, bark, stone, snow) are painted at the start and laid over every pixel.
  The tracer still finds light and shadow for fewer points, and notes where each one lies on its pattern.

```
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD'"
```

Circle pad to walk, C-stick, directional buttons or touch screen to look, A to act, START to leave. X changes the
quality (it adapts by itself until then), L and R move the moon at the stones and at the ice, SELECT shows the speed. The game saves at the fire, in `/3ds/ember/`.

- `source/story.cpp` has the steps of the story and the Wisp; its light is traced like that of the fire.
- `source/stones.cpp` has the three stones, the moon that moves, the Shadow and the notes.
- `source/winter.cpp` has the footprints in the snow, the ice and the pines around it.
- `source/text.cpp` draws the texts with the letters of the console.

`make AUTOTEST=1` saves pictures and timings of the fire to `/ember/`, `AUTOTEST=2` walks around it and checks the
shadows and the sound, `AUTOTEST=3` plays part one to its end, `AUTOTEST=4` does so the other way along the river, `5` and `6` do the same for part two, `7` and `8` for part three, `9` and `10` for part four. `11` and `12` play the two endings, `13` the whole game in one go. `14` to `16` check that shadows move evenly while the moon or the sun moves.
