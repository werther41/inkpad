#!/usr/bin/env python3
"""Join the screen pictures made by the tests into one image: contact_sheet.py build-host out.png"""
import glob, re, sys
from PIL import Image
files = sorted(glob.glob(sys.argv[1] + "/*.pgm"), key=lambda p: int(re.search(r"/(\d+)-[^/]*$", p)[1]))
cols = 5
rows = -(-len(files) // cols)
sheet = Image.new("L", (cols * 500 + 20, rows * 820 + 20), 190)
for i, p in enumerate(files):
    sheet.paste(Image.open(p), (20 + i % cols * 500, 20 + i // cols * 820))
sheet.save(sys.argv[2])
