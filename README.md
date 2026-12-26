# Ray Tracer 3D

Real-time ray tracing on the Nintendo 3DS, in glasses-free 3D. The processor computes every ray; the
graphics chip is not used. Six scenes show mirrors, refracting glass, soft shadows, reflective floors and rippling water.

![Six scenes: mirror balls, glass, reflective floors and water](images/raytracer.png)

**Download:** the [latest release](https://github.com/he60/raytracer-3ds/releases/latest) has Ember, Ray Forest
and this demo, ready to copy to the `3ds` folder of an SD card.

## Ember

![Four pictures of Ember: a campfire at night, three standing stones, ice in the snow, and the fire up close](images/ember.png)

A small, slightly eerie story game, in [`ember/`](ember/README.md). You wake beside a dead fire in an endless night,
and a light shines in the river that is not there above it. It has five parts and two endings, and takes about
15 minutes. Nobody dies. The fire, the torch and the moon all cast traced shadows, and the story needs them.
It is made for the New 3DS.

## Ray Forest

![A ray-traced forest at dawn, with a mirror ball over a river, in summer and in winter](images/ray-forest.png)

An endless walk, in [`forest/`](forest/README.md): follow a river through a ray-traced forest,
in autumn, summer or winter and at any time of day. It has sunbeams, soft shadows, reflections in the water
and fireflies at night. On a New 3DS it runs at about 27 frames per second in Balanced and 13 in Sharp, at
dawn with 3D off.

The rest of this page is about the first program, Ray Tracer 3D.

## Controls

| Control | Action |
|---|---|
| Circle Pad | Turn the camera |
| Up / Down | Move closer / away |
| Touch + drag | Move the big sphere |
| 3D slider | Depth; off draws one view instead of two, so it is faster |
| A / B | Next scene / pause |
| X | Quality: automatic, then five fixed levels |
| Y | Show the rays: bright points are traced, dark ones are interpolated |
| L / R | Fewer / more reflections |
| SELECT | Gyro on / off: turn the console to look around the scene |
| START | Exit |

## How it works

- The screen is split into squares. If the four corners hit the same thing and look alike, the
  inside is interpolated; otherwise the square is split again. "Every pixel" turns this off.
- Columns are shared between the main core, the system core (up to 80% of its time) and, on New 3DS,
  the extra cores the console allows. The bottom screen shows how many are in use.
- Each strip of columns first lists the spheres it can see, reflect or be shaded by, and tests only those.
- Three pictures per eye take turns, so drawing does not wait for the screen.
- `source/tracer.cpp` holds the ray tracer and scenes, `source/room.cpp` draws rooms with boxes and laser
  beams, `source/engine.cpp` has the threads and screen, and `source/main.cpp` the demo.

## Build and test

Run these from this folder (devkitPro is needed):

```
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD'"
/c/devkitPro/msys2/usr/bin/bash -lc "make -C '$PWD' AUTOTEST=1"
tests/run-emulator.sh out
```

The first makes `raytracer.3dsx`; copy it to `/3ds/` on the SD card. The test saves images of each
scene and compares each quality level with the fully traced picture. Emulator timings only help
to compare versions: they do not predict the speed of a real console.

## License

Copyright (C) 2026 he60

This project is free software: you can use, change and share it under the terms of the
[GNU General Public License](LICENSE), version 3 or, at your option, any later version. If you share a
program based on it, share its source code under the same license too. It comes without any warranty.
