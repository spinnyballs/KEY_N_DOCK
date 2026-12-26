# Bench guide for the modular v2 boards

**[bench_guide.pdf](bench_guide.pdf)**: 65 slides, from bare boards to a working Key and Dock. Where each part goes, which way round it sits, what to probe, and what you should read.

| Slides | Part |
| --- | --- |
| 1 to 5 | What is on the bench, the ten rules, the order of work, missing parts |
| 6 to 21 | Assembly: paste, polarity, placement maps, inspection, base plate |
| 22 to 26 | Stage 0, unpowered: probe points, short-circuit and isolation checks |
| 27 to 30 | Stage 1, power |
| 31 to 46 | Stage 2, chip tests: flashing, self-test, clock adapter, secure element, nRF board, Dock, microSD |
| 47 to 48 | Stage 3, sleep |
| 49 to 58 | IR link: printed test rig, levels, error rate, tuning |
| 59 to 65 | Finish: product images, the PIN limit on a spare ATECC608B, when stuck, results |

This is a copy of the deck as of 22 December 2026, written for the firmware on `main` at `b8f6f4b`. None of the steps has run on real boards yet. The test numbers are those of [../bringup_plan.md](../bringup_plan.md) and [../ir_calibration_plan.md](../ir_calibration_plan.md). Where a slide and a plan differ, go by the plan.

## Changing a slide

`source/` holds everything the PDF is made from:

- `tools/slides_a.py` to `slides_g.py`: the text of the slides. `tools/lib.py` holds their order.
- `img/`: the pictures. `maps.py`, `adapter_pics.py`, `rig_pics.py`, `sleep_pic.py` and `spare_pic.py` draw them from the board exports and the printed-part generator in this repo.
- `project/`: the slide files in the format of the online deck (Claude Slides), with the sources in the speaker notes. Pictures appear there as `/_blob/...` addresses, which only work inside that deck. `assets.json` maps them to `img/`.

Rebuild from this folder. It needs Python 3 with Pillow (and NumPy for `rig_pics.py`), Node with Playwright, and a network connection for the fonts:

```sh
python3 source/tools/build.py    # writes source/project/ and a local preview
node source/tools/shot.js        # screenshots, and a warning for text that does not fit
node source/tools/pdf.js         # writes bench_guide.pdf
```

The online deck does not follow this copy by itself, and this copy does not follow the deck.
