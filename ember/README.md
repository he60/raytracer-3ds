# Ember

The start of a small game in [Ray Forest](../forest): a campfire in an endless night. For now there is
only the fire, to look at and to measure. The plan is in [STORY.md](STORY.md) (it tells the whole story).

Made for the New 3DS. The forest and its tracer are those of Ray Forest, built with `EMBER` defined;
`source/fire.h` has the light, the shadows and the flames.

- **Shadows** are traced from every point to the flames. For each of 256 directions around the fire there is a list
  of the trees and rocks that stand there, so a ray only tests a few of them.
- **The light moves** with the flames, and so do all shadows. They get softer with the distance.
- **The mist** glows around the fire, with dark beams behind the trunks.
- **Fine patterns** (`source/skin.cpp`: leaves, needles, bark, stone, snow) are painted at the start and laid over every pixel.
  The tracer still finds light and shadow for fewer points, and notes where each one lies on its pattern.

```
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD'"
```

A turns the fire on and off, B only its shadows, X changes the quality, L and R the season.
`make AUTOTEST=1` saves pictures and timings to `/ember/`, `AUTOTEST=2` walks around the fire and checks the
shadows and the sound.
