#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Renders every installed size of both logos (16-512 px, the sizes of the
# hicolor theme) from the vector drawings in data/icons/src/ (1.3.4,
# D-ICON-7; earlier: D-ICON-4, -5, -6). Each size is rendered by librsvg
# directly at that size (no reduction of a large image).
#  - 16-48 px: the view box cut close to the drawing (1.5-3 % margin), then
#    more colour and contrast and a light unsharp mask (stronger up to
#    24 px), so lines and pencil stay apart from the page and the panel.
#  - 64 px and up: the drawing as designed.
#  - 22 px: also the 18 px of GNOME Shell's panels, which ask for 18 px, get
#    the 22 px PNG (no theme has 18 px) and let the GPU sample it down
#    bilinearly: least squares over that sampling towards the rendered
#    18 px icon, kept close to the plain 22 px icon (D-ICON-6).
# No scalable icon is installed (D-ICON-5). The output is the same on every
# run. Needs rsvg-convert (librsvg), Pillow and NumPy.
# usage: tools/icons/icon-sizes.py
import io, os, re, subprocess
import numpy as np
from PIL import Image, ImageFilter, ImageEnhance

SMALL = [(16, 0.015), (22, 0.015), (24, 0.015), (32, 0.025), (36, 0.03), (48, 0.03)]
LARGE = [64, 72, 96, 128, 192, 256, 512]

def render(svg_text, size):
    p = subprocess.run(['rsvg-convert', '-w', str(size), '-h', str(size)],
                       input=svg_text.encode(), capture_output=True, check=True)
    return Image.open(io.BytesIO(p.stdout)).convert('RGBA')

def view_box(svg_text):
    m = re.search(r'viewBox="([^"]*)"', svg_text)
    return [float(v) for v in m.group(1).replace(',', ' ').split()]

def cropped(svg_text, margin):
    # the view box around the drawing (alpha > 8 at 2048 px), square
    vx, vy, vw, vh = view_box(svg_text)
    im = render(svg_text, 2048)
    x0, y0, x1, y1 = im.getchannel('A').point(lambda v: 255 if v > 8 else 0).getbbox()
    sx, sy = vw / 2048, vh / 2048
    x0, x1, y0, y1 = vx + x0 * sx, vx + x1 * sx, vy + y0 * sy, vy + y1 * sy
    side = max(x1 - x0, y1 - y0) / (1 - 2 * margin)
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    vb = '%.3f %.3f %.3f %.3f' % (cx - side / 2, cy - side / 2, side, side)
    return re.sub(r'viewBox="[^"]*"', 'viewBox="%s"' % vb, svg_text, count=1)

def enhance(im, size):
    sat, con, sharp = (1.2, 1.12, (0.6, 80, 0)) if size <= 24 else (1.1, 1.08, (0.5, 60, 0))
    rgb = ImageEnhance.Contrast(ImageEnhance.Color(im.convert('RGB')).enhance(sat)).enhance(con)
    rgb = rgb.filter(ImageFilter.UnsharpMask(*sharp))
    r, g, b = rgb.split()
    return Image.merge('RGBA', (r, g, b, im.getchannel('A')))

def small(svg_text, size, margin):
    return enhance(render(cropped(svg_text, margin), size), size)

def bilinear_matrix(n_out, n_in):
    # GPU bilinear sampling at pixel centres (texture edge clamped)
    a = np.zeros((n_out, n_in))
    for j in range(n_out):
        x = (j + 0.5) * n_in / n_out - 0.5
        x0 = int(np.floor(x))
        f = x - x0
        for k, w in ((x0, 1 - f), (x0 + 1, f)):
            a[j, min(max(k, 0), n_in - 1)] += w
    return a

def premul(im):
    a = np.asarray(im.convert('RGBA')).astype(np.float64) / 255
    a[..., :3] *= a[..., 3:]
    return a

def unpremul(a):
    a = a.copy()
    al = np.clip(a[..., 3:], 1e-6, 1)
    a[..., :3] = np.clip(a[..., :3] / al, 0, 1)
    a[..., 3:] = np.clip(a[..., 3:], 0, 1)
    return Image.fromarray(np.round(a * 255).astype(np.uint8), 'RGBA')

def for_display(big, target, lam=0.25, steps=3000, rate=0.5):
    # the icon of big's size that, sampled down bilinearly to target's size,
    # comes closest to target and stays close to big (premultiplied alpha)
    x0 = premul(big)
    t = premul(target)
    A = bilinear_matrix(t.shape[0], x0.shape[0])
    x = x0.copy()
    for _ in range(steps):
        r = np.einsum('ij,jkc,lk->ilc', A, x, A) - t
        x -= rate * (np.einsum('ji,jkc,kl->ilc', A, r, A) + lam * (x - x0))
        x[..., 3] = np.clip(x[..., 3], 0, 1)
        x[..., :3] = np.clip(x[..., :3], 0, x[..., 3:4])
    return unpremul(x)

if __name__ == '__main__':
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'data', 'icons')
    # installed names: -dark logo → org.example.GeditObsidianite-NxN.png,
    # -light logo → org.example.GeditObsidianite-light-NxN.png
    for name, suffix in (('dark', ''), ('light', '-light')):
        svg = open(os.path.join(root, 'src', 'org.example.GeditObsidianite-%s.svg' % name)).read()
        out = lambda s: os.path.join(root, 'org.example.GeditObsidianite%s-%dx%d.png' % (suffix, s, s))
        for s, m in SMALL:
            im = small(svg, s, m)
            if s == 22:
                im = for_display(im, small(svg, 18, m))
            im.save(out(s))
        for s in LARGE:
            render(svg, s).save(out(s))
        print(name, 'done')
