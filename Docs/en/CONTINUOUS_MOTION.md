# Continuous motion and matched cuts

## Follow a target at uneven intervals

Use these points on one camera control object with linear position and target tracks. Add **Spatial Curve Camera**. Select **Continuous speed and acceleration** and **Use waypoint times**. Set Path Blend to 100%, enable Smooth Target Too and disable Separate XYZ.

| Seconds | X | Y | Z | Target X | Target Y | Target Z |
| --- | --- | --- | --- | --- | --- | --- |
| 0 | −480 | 100 | −1250 | −210 | 32 | 0 |
| 0.45 | −340 | 16 | −1040 | −68 | 0 | 45 |
| 1.60 | 160 | −84 | −760 | 148 | −36 | 90 |
| 2.10 | 360 | 42 | −920 | 185 | 0 | 0 |

With Target look-ahead at 120 ms, the camera aims at the target track 120 ms ahead. Set it to zero to follow the current target exactly. A fixed target stays fixed. Adjacent segments share velocity, with the relevant axis braking on holds or reversals. Axis easing, delays, blending or distance retiming can alter continuity in time.

## Roll through zero

On Roll Rotation, select **Multi-segment Bézier** and set Waypoint role to **Shortest rotation (degrees)**. The keys 350° → 10° → 35° interpolate as 350° → 370° → 395°. Choose **Continuous speed and acceleration** to keep full revolutions or to animate position and scale.

## Push into one tile

1. Start with a 2×2 mosaic. Use the top right tile at full size in the next shot. In **Advanced Transitions**, select **Match focal points**.
2. Choose **Top right tile**, incoming X and Y at 50%, zoom 2, roll 0°, overlap 20% and shutter 180°. The dissolve takes place in the last fifth of the move.
3. For different compositions, select **Custom position**. Measure both points from the top left (0%, 0%) to the bottom right (100%, 100%). Try (36%, 42%) → (61%, 68%). Both anchors follow the same screen trajectory as the shots blend midway through the move.

A positive shutter angle samples six transforms within one exposure. Fast moves leave longer trails. Zero uses one sample. The shutter integrates transition motion only, using the current source frames.
