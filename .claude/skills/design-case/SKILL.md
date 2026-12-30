---
name: design-case
description: Design a 3D-printable case for an electronics board, from style ideas to STL files. Use when someone wants a new or restyled inkpad case, a case for another board or battery, or wants to repeat inkpad's process of concept images, a hardware drawing and parametric CAD.
---

# Design a case

The process: concept images, the person picks one, exact hardware drawing, CAD, checks, test print, corrections. inkpad's own case is the example in `case/`.

## 1. Collect facts

- The maker's 3D model (STEP) of the board, or a dimensioned drawing. Without either, ask the person to measure with calipers. Never guess a dimension from a photo.
- Battery and speaker: length, width, **thickness at the thickest point**, and where the cables leave.
- Buttons, wheel, ports, card slot, microphone, antenna: position and which way they face.
- Printer, nozzle, material, screws they have.
- How it is used: pocket, desk, strap, one hand.

## 2. Concept images

Write prompts for an image generator. We used Gemini's image model (Nano Banana); any will do. Narrow it down in three rounds, as in `case/images/concept-*.jpg`:

1. Four clearly different directions in one picture.
2. The best two, larger, with the real buttons and wheel in their real places.
3. The pick alone: front, back, both sides, the port edge, colours and materials.


- Start every prompt with the same **shared facts**: real size, screen size, and the position of every control and port. Otherwise the pictures can't be built.
- From round 2 on, attach the last picture and a photo of the board, so the style and the layout stay.
- Expect misspelled labels, controls in wrong places and materials that can't be printed. Tell the person which details can't be built.
- If you can't make images yourself, give the person the prompts to paste.

Let the person pick after each round: one direction, or parts of several. Ask what they like about it. The image is for style only; dimensions always come from the hardware.

## 3. Model it

We used [SolidCraft](https://solidcraft.io), a parametric CAD app that an agent can drive through its MCP server. FreeCAD, build123d, CadQuery or OpenSCAD work too.

1. Import the board model and use it only as a reference.
2. Write down the checks and their numbers first (below).
3. Build in this order: outer shape, cavity, screen window, board mounts, battery and speaker pockets, openings, buttons, clips or screws, then details.
4. Name every feature, and use parameters for wall, gaps and battery size, so that a correction is one number.

Starting values that worked for us with a 0.4 mm nozzle:

| | |
|---|---|
| Between printed parts | 0.2 mm |
| Around a cap on a switch | 0.1 mm |
| Snap hook overlap | 0.65 mm. 0.45 mm was loose |
| Screws | M2.5 x 5 mm into the board's own standoffs |
| Rounded edge on the bed | Make the lowest part a 45 degree slope, so it prints without supports |

## 4. Check with numbers

A picture is not a check. Measure in the CAD program:

- No overlap between case, board, battery and speaker. Buttons and wheel are clear through their **whole** travel.
- Every port opening is lined up with its port, and a plug's housing fits.
- Walls at least 1.2 mm; the battery isn't pressed by anything sharp.
- The order of assembly is possible, and it can be opened again.
- Every body is closed, and the STL has no open edges.

Report what passes and what doesn't.

## 5. Print, then correct

Print small parts first (buttons, wheel cap), then the front and back. Ask the person what is loose, tight, hard to reach or rough, and change one thing at a time.
Our first print needed six corrections; they are listed in `case/README.md`. Expect a second round.

A lithium battery can burn. Check the plug's + and - against the board before connecting, since they differ between sellers.

## Other people's models

Cases on MakerWorld, Printables and similar sites are good for studying. Before a part or a mesh of one goes into the design, read its license: many forbid sharing changed
versions. Board models from the maker often have no license either, so remove them from the files you publish and link to them instead. Measure the hardware and
draw your own part when in doubt.
