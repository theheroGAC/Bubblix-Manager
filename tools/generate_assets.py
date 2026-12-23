import math
import os
import struct
import zlib


def clamp_byte(v):
    if v < 0:
        return 0
    if v > 255:
        return 255
    return int(v)


def png_chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def quantize_palette(rgba, width, height, max_colors=256):
    total = width * height
    hist = {}
    step = 1
    if total > 100000:
        step = 2
    for idx in range(0, total, step):
        off = idx * 4
        r = rgba[off] & 0xF8
        g = rgba[off + 1] & 0xF8
        b = rgba[off + 2] & 0xF8
        a = rgba[off + 3] & 0xF0
        if a < 16:
            key = (0, 0, 0, 0)
        else:
            key = (r, g, b, a)
        hist[key] = hist.get(key, 0) + 1

    items = list(hist.items())
    if len(items) <= max_colors:
        palette = [k for k, _ in items]
    else:
        boxes = [items]
        while len(boxes) < max_colors:
            best_idx = -1
            best_score = -1
            for bi, box in enumerate(boxes):
                if len(box) <= 1:
                    continue
                rmin = min(c[0][0] for c in box)
                rmax = max(c[0][0] for c in box)
                gmin = min(c[0][1] for c in box)
                gmax = max(c[0][1] for c in box)
                bmin = min(c[0][2] for c in box)
                bmax = max(c[0][2] for c in box)
                amin = min(c[0][3] for c in box)
                amax = max(c[0][3] for c in box)
                span = max(rmax - rmin, gmax - gmin, bmax - bmin, amax - amin)
                if span > best_score:
                    best_score = span
                    best_idx = bi
            if best_idx < 0 or best_score == 0:
                break
            box = boxes.pop(best_idx)
            rmin = min(c[0][0] for c in box)
            rmax = max(c[0][0] for c in box)
            gmin = min(c[0][1] for c in box)
            gmax = max(c[0][1] for c in box)
            bmin = min(c[0][2] for c in box)
            bmax = max(c[0][2] for c in box)
            amin = min(c[0][3] for c in box)
            amax = max(c[0][3] for c in box)
            ranges = [rmax - rmin, gmax - gmin, bmax - bmin, amax - amin]
            axis = ranges.index(max(ranges))
            box.sort(key=lambda x: x[0][axis])
            mid = len(box) // 2
            boxes.append(box[:mid])
            boxes.append(box[mid:])
        palette = []
        for box in boxes:
            tw = sum(w for _, w in box)
            sr = sum(c[0] * w for c, w in box)
            sg = sum(c[1] * w for c, w in box)
            sb = sum(c[2] * w for c, w in box)
            sa = sum(c[3] * w for c, w in box)
            palette.append((clamp_byte(sr // tw), clamp_byte(sg // tw), clamp_byte(sb // tw), clamp_byte(sa // tw)))

    while len(palette) < max_colors and len(palette) == 0:
        palette.append((0, 0, 0, 255))

    bayer = (
        (0, 8, 2, 10),
        (12, 4, 14, 6),
        (3, 11, 1, 9),
        (15, 7, 13, 5),
    )
    cache = {}
    indices = bytearray(total)
    for idx in range(total):
        x = idx % width
        y = idx // width
        d_bias = (bayer[y & 3][x & 3] - 7.5) * 1.15
        off = idx * 4
        r = clamp_byte(rgba[off] + d_bias)
        g = clamp_byte(rgba[off + 1] + d_bias)
        b = clamp_byte(rgba[off + 2] + d_bias)
        a = rgba[off + 3]
        key = (r >> 3, g >> 3, b >> 3, a >> 4)
        pi = cache.get(key)
        if pi is None:
            best_d = 0x7FFFFFFF
            best_i = 0
            for i, p in enumerate(palette):
                dr = r - p[0]
                dg = g - p[1]
                db = b - p[2]
                da = a - p[3]
                d = dr * dr + dg * dg + db * db + da * da * 2
                if d < best_d:
                    best_d = d
                    best_i = i
                    if d == 0:
                        break
            pi = best_i
            cache[key] = pi
        indices[idx] = pi

    return palette, indices


def write_png_indexed(path, width, height, rgba):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    palette, indices = quantize_palette(rgba, width, height, 256)
    plte = bytearray()
    trns = bytearray()
    has_alpha = False
    for r, g, b, a in palette:
        plte.extend((r, g, b))
        trns.append(a)
        if a < 255:
            has_alpha = True
    raw = bytearray()
    stride = width
    for y in range(height):
        raw.append(0)
        start = y * stride
        raw.extend(indices[start:start + stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)
    out = bytearray(b"\x89PNG\r\n\x1a\n")
    out.extend(png_chunk(b"IHDR", ihdr))
    out.extend(png_chunk(b"PLTE", bytes(plte)))
    if has_alpha:
        out.extend(png_chunk(b"tRNS", bytes(trns)))
    out.extend(png_chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
    out.extend(png_chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(out)


def blend_pixel(buf, w, h, x, y, r, g, b, a):
    if x < 0 or y < 0 or x >= w or y >= h or a <= 0:
        return
    off = (y * w + x) * 4
    alpha = a / 255.0
    inv = 1.0 - alpha
    buf[off] = clamp_byte(buf[off] * inv + r * alpha)
    buf[off + 1] = clamp_byte(buf[off + 1] * inv + g * alpha)
    buf[off + 2] = clamp_byte(buf[off + 2] * inv + b * alpha)
    buf[off + 3] = clamp_byte(max(buf[off + 3], a))


def fill_bg(w, h, orbs):
    buf = bytearray(w * h * 4)
    for y in range(h):
        ny = y / float(max(1, h - 1))
        for x in range(w):
            nx = x / float(max(1, w - 1))
            r = 14 + 10 * (1.0 - ny) + 8 * nx
            g = 20 + 18 * (1.0 - ny) + 12 * nx
            b = 34 + 34 * (1.0 - ny) + 24 * nx
            dx = nx - 0.5
            dy = ny - 0.5
            vignette = max(0.55, 1.0 - (dx * dx + dy * dy) * 0.75)
            off = (y * w + x) * 4
            buf[off] = clamp_byte(r * vignette)
            buf[off + 1] = clamp_byte(g * vignette)
            buf[off + 2] = clamp_byte(b * vignette)
            buf[off + 3] = 255

    for cx, cy, rad, cr, cg, cb, intensity in orbs:
        x0 = max(0, int(cx - rad - 2))
        x1 = min(w - 1, int(cx + rad + 2))
        y0 = max(0, int(cy - rad - 2))
        y1 = min(h - 1, int(cy + rad + 2))
        for y in range(y0, y1 + 1):
            dy = y - cy
            for x in range(x0, x1 + 1):
                dx = x - cx
                dist = math.sqrt(dx * dx + dy * dy)
                if dist <= rad:
                    t = dist / rad
                    rim = (t ** 3.2) * 0.85
                    core = (1.0 - t) * 0.25
                    spec_dx = (x - (cx - rad * 0.34)) / (rad * 0.36)
                    spec_dy = (y - (cy - rad * 0.34)) / (rad * 0.26)
                    spec = max(0.0, 1.0 - (spec_dx * spec_dx + spec_dy * spec_dy)) ** 2.2
                    edge_aa = min(1.0, max(0.0, (rad - dist) * 0.75))
                    alpha = clamp_byte((rim + core + spec * 0.7) * intensity * edge_aa * 255.0)
                    pr = clamp_byte(cr + spec * (255 - cr))
                    pg = clamp_byte(cg + spec * (255 - cg))
                    pb = clamp_byte(cb + spec * (255 - cb))
                    blend_pixel(buf, w, h, x, y, pr, pg, pb, alpha)
    return buf


def draw_thick_line(buf, w, h, x0, y0, x1, y1, radius, r, g, b, a):
    minx = max(0, int(min(x0, x1) - radius - 2))
    maxx = min(w - 1, int(max(x0, x1) + radius + 2))
    miny = max(0, int(min(y0, y1) - radius - 2))
    maxy = min(h - 1, int(max(y0, y1) + radius + 2))
    vx = x1 - x0
    vy = y1 - y0
    vlen2 = vx * vx + vy * vy
    if vlen2 < 1e-6:
        return
    for y in range(miny, maxy + 1):
        for x in range(minx, maxx + 1):
            wx = x - x0
            wy = y - y0
            t = max(0.0, min(1.0, (wx * vx + wy * vy) / vlen2))
            px = x0 + t * vx
            py = y0 + t * vy
            d = math.sqrt((x - px) ** 2 + (y - py) ** 2)
            if d <= radius + 1.0:
                aa = min(1.0, max(0.0, radius + 0.8 - d))
                blend_pixel(buf, w, h, x, y, r, g, b, clamp_byte(a * aa))


def generate_icon(path, is_fallback=False):
    w = 128
    h = 128
    buf = fill_bg(w, h, [(64, 64, 54, 0, 210, 255, 0.92), (38, 34, 24, 160, 245, 255, 0.35)])
    for y in range(h):
        for x in range(w):
            dx = x - 64.0
            dy = y - 64.0
            d = math.sqrt(dx * dx + dy * dy)
            if 51.0 <= d <= 55.5:
                aa = 1.0 - abs(d - 53.2) / 2.3
                blend_pixel(buf, w, h, x, y, 0, 224, 255, clamp_byte(195 * max(0.0, aa)))
    if not is_fallback:
        draw_thick_line(buf, w, h, 36, 42, 36, 86, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 36, 42, 54, 42, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 54, 42, 58, 52, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 58, 52, 54, 63, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 36, 63, 55, 63, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 55, 63, 60, 74, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 60, 74, 54, 86, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 36, 86, 54, 86, 4.2, 240, 252, 255, 245)
        draw_thick_line(buf, w, h, 68, 42, 92, 86, 4.4, 0, 232, 255, 255)
        draw_thick_line(buf, w, h, 92, 42, 68, 86, 4.4, 0, 232, 255, 255)
    else:
        for y in range(44, 84):
            for x in range(36, 92):
                dx = (x - 64.0) / 28.0
                dy = (y - 64.0) / 14.0
                d = math.sqrt(dx * dx + dy * dy)
                if 0.65 <= d <= 1.0:
                    blend_pixel(buf, w, h, x, y, 220, 248, 255, 210)
                elif d < 0.28:
                    blend_pixel(buf, w, h, x, y, 0, 220, 255, 230)
    write_png_indexed(path, w, h, buf)


def composite_rgba_file(buf, w, h, overlay_path):
    if not os.path.exists(overlay_path):
        return
    data = open(overlay_path, "rb").read()
    if len(data) != w * h * 4:
        return
    for y in range(h):
        row = y * w * 4
        for x in range(w):
            off = row + x * 4
            a = data[off + 3]
            if a > 0:
                blend_pixel(buf, w, h, x, y, data[off], data[off + 1], data[off + 2], a)


def generate_bg(path, overlay_path=None, colorful=False):
    w = 840
    h = 500
    if colorful:
        orbs = [
            (150, 125, 130, 0, 215, 255, 0.55),
            (690, 350, 165, 95, 120, 255, 0.48),
            (460, 110, 95, 0, 240, 195, 0.40),
            (270, 405, 110, 220, 95, 255, 0.36),
            (740, 95, 75, 0, 230, 255, 0.44),
        ]
    else:
        orbs = [
            (165, 155, 115, 0, 210, 255, 0.42),
            (680, 355, 155, 0, 165, 255, 0.36),
            (460, 150, 78, 85, 230, 255, 0.28),
            (280, 410, 92, 0, 195, 240, 0.25),
            (740, 120, 60, 0, 230, 255, 0.30),
        ]
    buf = fill_bg(w, h, orbs)
    for x in range(w):
        if x % 60 == 0:
            for y in range(0, h, 3):
                blend_pixel(buf, w, h, x, y, 0, 210, 255, 14)
    for y in range(h):
        if y % 60 == 0:
            for x in range(0, w, 3):
                blend_pixel(buf, w, h, x, y, 0, 210, 255, 14)
    if overlay_path:
        composite_rgba_file(buf, w, h, overlay_path)
    write_png_indexed(path, w, h, buf)


def generate_startup(path, w=280, h=158, overlay_path=None):
    has_overlay = overlay_path is not None and os.path.exists(overlay_path)
    cx = int(w * (0.19 if has_overlay else 0.5))
    cy = int(h * 0.5)
    rad = int(h * (0.34 if has_overlay else 0.40))
    orbs = [(cx, cy, rad, 0, 210, 255, 0.85)]
    if not has_overlay:
        orbs.append((int(w * 0.18), int(h * 0.24), int(h * 0.24), 120, 95, 255, 0.45))
        orbs.append((int(w * 0.82), int(h * 0.76), int(h * 0.26), 0, 235, 195, 0.40))
    buf = fill_bg(w, h, orbs)
    for y in range(h):
        for x in range(w):
            if x < 3 or x >= w - 3 or y < 3 or y >= h - 3:
                blend_pixel(buf, w, h, x, y, 0, 215, 255, 180)
    r = int(h * 0.18)
    draw_thick_line(buf, w, h, cx - r * 0.45, cy - r * 0.45, cx + r * 0.45, cy + r * 0.45, 2.8, 235, 250, 255, 240)
    draw_thick_line(buf, w, h, cx + r * 0.45, cy - r * 0.45, cx - r * 0.45, cy + r * 0.45, 2.8, 0, 235, 255, 240)
    if has_overlay:
        composite_rgba_file(buf, w, h, overlay_path)
    write_png_indexed(path, w, h, buf)


def write_rgba_master_if_exists(master_path, out_png_path, w, h):
    if not master_path or not os.path.exists(master_path):
        return False
    raw = open(master_path, "rb").read()
    if len(raw) != w * h * 4:
        return False
    write_png_indexed(out_png_path, w, h, bytearray(raw))
    return True


def main():
    base = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    overlay_dir = os.environ.get("BUBBLIX_OVERLAY_DIR", "")
    bg_ov = os.path.join(overlay_dir, "bg_overlay.rgba") if overlay_dir else None
    st_ov = os.path.join(overlay_dir, "startup_overlay.rgba") if overlay_dir else None
    hq_ico = os.path.join(overlay_dir, "hq_icon0.rgba") if overlay_dir else None
    hq_bg = os.path.join(overlay_dir, "hq_bg.rgba") if overlay_dir else None
    hq_st = os.path.join(overlay_dir, "hq_startup.rgba") if overlay_dir else None

    if not write_rgba_master_if_exists(hq_ico, os.path.join(base, "sce_sys", "icon0.png"), 128, 128):
        generate_icon(os.path.join(base, "sce_sys", "icon0.png"), False)
    if not write_rgba_master_if_exists(hq_bg, os.path.join(base, "sce_sys", "livearea", "contents", "bg.png"), 840, 500):
        generate_bg(os.path.join(base, "sce_sys", "livearea", "contents", "bg.png"), bg_ov, False)
    if not write_rgba_master_if_exists(hq_st, os.path.join(base, "sce_sys", "livearea", "contents", "startup.png"), 280, 158):
        generate_startup(os.path.join(base, "sce_sys", "livearea", "contents", "startup.png"), 280, 158, st_ov)
    generate_icon(os.path.join(base, "assets", "fallback_icon0.png"), True)
    generate_bg(os.path.join(base, "assets", "fallback_bg.png"), None, True)
    generate_startup(os.path.join(base, "assets", "fallback_startup.png"), 280, 158, None)
    generate_startup(os.path.join(base, "assets", "fallback_bootlogo.png"), 480, 272, None)


if __name__ == "__main__":
    main()
