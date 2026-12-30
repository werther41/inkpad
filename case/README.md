# inkpad case v2

For the Waveshare ESP32-S3-ePaper-3.97. 109.2 x 68.4 x 12.7 mm; the wheel lever sticks out 1.7 mm.

![The printed case](../docs/photos/inkpad.jpg)

*The photo shows an earlier wheel cap. The one here has the same kind of lever, but was redrawn.*

> **Not test-printed yet:** the front with the built-in support. The other parts have been printed and fit.

| File | What |
|---|---|
| `print/*.stl` | Ready to slice |
| `inkpad-case-v2.sc` | Editable source for [SolidCraft](https://solidcraft.io) |
| `inkpad-case-v2.step` | The same shapes for any other CAD program |

## You also need

- 4 M2.5 x 5 mm screws, head up to 4.5 mm wide and 1.7 mm tall.
- The battery and speaker. I used the ones that came with the board from
  [Waveshare](https://www.waveshare.com/esp32-s3-epaper-3.97.htm), which sells it with or without the battery. They fit this case. I couldn't find a model name for either.
- If you buy your own battery: 3.7 V lithium, MX1.25 2-pin plug, at most 64 x 41 x 4 mm. Thicker ones don't fit.
- If you buy your own speaker: 8 ohm, 1 W, MX1.25 plug, about 15 x 11 x 3 mm.

**Check the battery plug's + and - against the board before connecting it.** They differ between sellers, and the wrong way round can destroy the board.

## Print

0.4 mm nozzle, 0.16 to 0.2 mm layers, 3 walls. PETG is best, because the clips bend; PLA clips may snap.

| File | Print it |
|---|---|
| `1-back.stl` | Flat back on the bed |
| `2-front-with-support.stl` | Face down, clips upright. It has a snap-off support under the bar behind the wheel, so turn the slicer's supports off |
| `2-front.stl` | The same part without that support |
| `3-button-ptt.stl`, `4-button-pwr.stl` | Flange on the bed |
| `5-wheel-cap-lever.stl` | As it lies |

## Assembly

1. Speaker in its pocket, battery between the ribs and the two stops, both plugged in.
2. Board in the back, screen up; four screws from behind. Do not overtighten.
3. Buttons into the front from the inside, long one lower.
4. Lower the front straight down and press round the edge until all seven clips click.
5. Push the wheel cap onto the switch disc through the side slot.

To open: pull the wheel cap off first, then lift the front with a thin plastic tool, starting at the USB port.

## How it was designed

1. Gemini drew four directions for the style:

   ![Four directions: tactical, retro, minimalist and EDC journal](images/concept-1-four-directions.jpg)

2. The two I liked best, 01 and 04, in more detail and with the real controls:

   ![Two directions in more detail](images/concept-2-two-expanded.jpg)

3. 04, "EDC Journal", was the pick. One more picture, with all sides and details:

   ![The chosen direction](images/concept-3-chosen.jpg)

4. An AI agent modelled it in SolidCraft around Waveshare's board drawing. Sizes came from the drawing, only the style from the pictures.
   The pen loop and the fabric were left out:

   ![Render of the CAD model in three colour schemes](images/cad-render.jpg)

5. Printed, tried, and corrected:

| v1 problem | v2 |
|---|---|
| Battery blocked the wheel | Top battery stop moved 2 mm down |
| Gap below the side block | Side block reaches 0.2 mm further down |
| Wheel hard to reach | Ridge in front of it removed; the wheel cap has a lever |
| Card touched the slot | Slot is 0.6 mm wider on that side |
| Loose clips | Hooks stick out 0.65 mm (was 0.45) and pull the front tight. Longer side clips, and a second clip at the top |
| Rough rounded edge on the back | The lowest 1.8 mm of the curve is now a 45 degree slope, so it prints without supports |

The concept pictures are AI-generated. FolloUp, the name in some of them, is another project for this board; this case isn't connected with it.

To design your own, use the [design-case skill](../.claude/skills/design-case/SKILL.md).

## Changing it

The source doesn't contain the board, because that model belongs to Waveshare. Download their
[board drawing and 3D model](https://files.waveshare.com/wiki/ESP32-S3-ePaper-3.97/ESP32-S3-EPAPER-3.97.zip) and import the STEP file as a
reference before moving anything that has to line up with it.
