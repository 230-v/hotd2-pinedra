#!/usr/bin/env python3
"""frame_match.py REF_DIR OUR_DIR [TOLERANCE]: the port's screenshots against reference pictures of the same game.

REF_DIR holds tadump_N.ppm (Flycast's frames, 640x480, N its render number), OUR_DIR fNNNNNN.ppm (the port's
--screenshot-every pictures, any size: scaled to the reference's). The two do not count frames alike (the reference's
count starts in the BIOS, and each runs at its own speed), so for every reference picture the port's best picture is
looked for: the one with the largest share of pixels whose three channels are all within TOLERANCE (default 24 of
255) of the reference's. Prints, per reference picture: its number, the port's best frame, that share, and the mean
absolute difference. Needs numpy and Pillow."""
import glob
import os
import re
import sys

import numpy as np
from PIL import Image


def main():
    ref_dir, our_dir = sys.argv[1], sys.argv[2]
    tol = int(sys.argv[3]) if len(sys.argv) > 3 else 24
    refs = sorted((int(re.search(r'_(\d+)\.ppm$', f).group(1)), f) for f in glob.glob(os.path.join(ref_dir, 'tadump_*.ppm')))
    ours = sorted((int(re.search(r'f(\d+)\.ppm$', f).group(1)), f) for f in glob.glob(os.path.join(our_dir, 'f*.ppm')))
    small = {}
    for n, f in ours:                                   # a quarter-size copy of each for the search
        small[n] = np.asarray(Image.open(f).convert('RGB').resize((160, 120), Image.BILINEAR), dtype=np.int16)
    for rn, rf in refs:
        ref = Image.open(rf).convert('RGB')
        rs = np.asarray(ref.resize((160, 120), Image.BILINEAR), dtype=np.int16)
        best = max(small, key=lambda n: (np.abs(small[n] - rs).max(axis=2) <= tol).mean())
        full = np.asarray(Image.open(dict(ours)[best]).convert('RGB').resize(ref.size, Image.BILINEAR), dtype=np.int16)
        d = np.abs(full - np.asarray(ref, dtype=np.int16))
        print('reference %5d: our frame %5d, %5.1f %% of the pixels within %d, mean difference %.1f' %
              (rn, best, 100.0 * (d.max(axis=2) <= tol).mean(), tol, d.mean()))


if __name__ == '__main__':
    main()
