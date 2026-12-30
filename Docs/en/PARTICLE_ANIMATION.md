# Particle links, sources and effects

Choose figure links, alternating figures, numbered text, spin or echo in Particle Output, or use each example separately in the particle expression box.

```text
stamp 0 2 5 1 100 16711680 140 0
```

Arguments are shape, spacing, width, 3D neighbourhood, opacity percent, RGB integer, link distance and border. Shapes 0–5 are circle, square, triangle, pentagon, hexagon and star. The stamp budget is 32,768.

```text
source 6
src1=24
src2=6
figure1=0
figure2=2
```

Source 6 alternates figures and 7 shows a number. Registered sources take precedence. positional 1 passes age, birth time, lifetime, batch, index in batch and seed to a registered source, then the inputs enabled by uses in order of 3 tracks, 8 values, 2 colors, 2 figures and 2 flags.

```text
effect 902
effect 903
range 1 1 20 50
range 2 1 8 30
```

Effects 901, 902 and 903 spin, pulse and echo. range sets effect order, parameter index, minimum and maximum. Read ctx.params in registered callbacks. ctx.draw(dx,dy,dz,scale,alpha) adds up to 16 copies and ctx.replace=true hides the original. refine 1 includes expression offsets in collision and trail sampling. Imported files are parsed as expressions.
