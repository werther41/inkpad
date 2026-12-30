# inkpad case v2

For the Waveshare ESP32-S3-ePaper-3.97. 109.2 x 68.4 x 12.7 mm; the wheel lever sticks out 1.7 mm.

> **Not test-printed yet:** the wheel cap (part 5), which was redrawn for this release, and the front with the built-in support.
> The other parts have been printed and used.

| File | What |
|---|---|
| `print/*.stl` | Ready to slice |
| `inkpad-case-v2.sc` | Editable source for [SolidCraft](https://solidcraft.io) |
| `inkpad-case-v2.step` | The same shapes for any other CAD program |

## You also need

- 4 M2.5 x 5 mm screws, head up to 4.5 mm wide and 1.7 mm tall.
- A battery up to 64 x 41 x 4 mm. Thicker ones don't fit.
- The speaker, about 15 x 11 x 3 mm.

**Check the battery plug's + and - against the board before connecting it.** They differ between sellers, and the wrong way round can destroy the board.

## Print

0.4 mm nozzle, 0.16 to 0.2 mm layers, 3 walls. PETG is best, because the clips bend; PLA clips may snap.

| File | Print it |
|---|---|
| `1-back.stl` | Flat back on the bed |
| `2-front-with-support.stl` | Face down, clips upright. It has a snap-off support under the bar behind the wheel, so turn the slicer's supports off |
| `2-front.stl` | The same part without that support |
| `3-button-ptt.stl`, `4-button-pwr.stl` | Flange on the bed |
| `5-wheel-cap-lever.stl` | As it lies. Print this small part first to try the fit |

## Assembly

1. Speaker in its pocket, battery between the ribs and the two stops, both plugged in.
2. Board in the back, screen up; four screws from behind. Do not overtighten.
3. Buttons into the front from the inside, long one lower.
4. Lower the front straight down and press round the edge until all seven clips click.
5. Push the wheel cap onto the switch disc through the side slot.

To open: pull the wheel cap off first, then lift the front with a thin plastic tool, starting at the USB port.

## How it was designed

1. Rough directions, to see what fits the hardware:

   ![Four directions](images/directions.jpg)

2. Style ideas from an image generator, using [these prompts](image-prompts.md).
3. One direction picked and modelled around the maker's board drawing:

   ![Chosen direction](images/chosen-direction.jpg)

4. Printed, tried, and corrected:

| v1 problem | v2 |
|---|---|
| Battery blocked the wheel | Top battery stop moved 2 mm down |
| Gap below the side block | Side block reaches 0.2 mm further down |
| Wheel hard to reach | Ridge in front of it removed; the wheel cap has a lever |
| Card touched the slot | Slot is 0.6 mm wider on that side |
| Loose clips | Hooks stick out 0.65 mm (was 0.45) and pull the front tight. Longer side clips, and a second clip at the top |
| Rough rounded edge on the back | The lowest 1.8 mm of the curve is now a 45 degree slope, so it prints without supports |

To design your own, use the [design-case skill](../.claude/skills/design-case/SKILL.md).

## Changing it

The source doesn't contain the board, because that model belongs to Waveshare. Download their
[board drawing and 3D model](https://files.waveshare.com/wiki/ESP32-S3-ePaper-3.97/ESP32-S3-EPAPER-3.97.zip) and import the STEP file as a
reference before moving anything that has to line up with it.
