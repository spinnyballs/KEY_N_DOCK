#!/usr/bin/env python3
"""Contact sheet of the concept screenshots: preview/concepts/concepts_sheet.png"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

D = Path(__file__).resolve().parent.parent / "preview" / "concepts"
COLS = [("A", "A  Rails + glass (current)", ["A_front", "A_back"]), ("B", "B  Slab, all nylon", ["B_front", "B_back"]),
        ("C", "C  Sleeve, metal tube", ["C_front", "C_back"]), ("D", "D  Swivel guard", ["D_front", "D_open"])]
W, H, PAD, HEAD = 420, 540, 10, 44
try:
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 22)
except OSError:
    font = ImageFont.load_default()
sheet = Image.new("RGB", (len(COLS) * (W + PAD) + PAD, HEAD + 2 * (H + PAD)), (243, 243, 241))
dr = ImageDraw.Draw(sheet)
for i, (_, title, shots) in enumerate(COLS):
    x = PAD + i * (W + PAD)
    dr.text((x + 6, 10), title, fill=(30, 30, 30), font=font)
    for j, s in enumerate(shots):
        sheet.paste(Image.open(D / f"{s}.png").convert("RGB").resize((W, H), Image.LANCZOS), (x, HEAD + j * (H + PAD)))
sheet.save(D / "concepts_sheet.png")
print("wrote", D / "concepts_sheet.png", sheet.size)
