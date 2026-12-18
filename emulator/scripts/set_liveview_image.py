#!/usr/bin/env python3
"""
Convert any PNG/JPG/HEIC/WebP/TIFF/BMP image into an 864x480 P6 PPM
suitable for QEMU GX9 LiveView (`PVC02V_LV_IMAGE`).

Uses Pillow (PIL.Image + ImageOps.exif_transpose + ImageOps.fit) when
available, and falls back to macOS `/usr/bin/sips -s format bmp` with
zero pip dependencies.
"""

import argparse
import os
import struct
import subprocess
import sys
import tempfile

DEFAULT_WIDTH = 864
DEFAULT_HEIGHT = 480
DEFAULT_OUTPUT = "/tmp/gx9_liveview.ppm"


def write_p6_ppm(path: str, width: int, height: int, rgb_bytes: bytes) -> None:
    expected = width * height * 3
    if len(rgb_bytes) != expected:
        raise ValueError(
            f"RGB buffer size mismatch: got {len(rgb_bytes)}, expected {expected}"
        )
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    header = f"P6\n{width} {height}\n255\n".encode("ascii")
    with open(path, "wb") as f:
        f.write(header)
        f.write(rgb_bytes)


def convert_with_pillow(
    src_path: str, dst_path: str, width: int, height: int
) -> bool:
    try:
        from PIL import Image, ImageOps
    except ImportError:
        return False

    resampling = getattr(Image, "Resampling", Image)
    lanczos = getattr(resampling, "LANCZOS", getattr(Image, "ANTIALIAS", 1))

    with Image.open(src_path) as img:
        img = ImageOps.exif_transpose(img)
        if img.mode != "RGB":
            img = img.convert("RGB")
        fitted = ImageOps.fit(
            img,
            (width, height),
            method=lanczos,
            centering=(0.5, 0.5),
        )
        write_p6_ppm(dst_path, width, height, fitted.tobytes())
    return True


def read_bmp_rgb24(bmp_path: str) -> tuple[int, int, bytes]:
    with open(bmp_path, "rb") as f:
        data = f.read()

    if len(data) < 54 or data[0:2] != b"BM":
        raise ValueError("Not a valid BMP file")

    data_off = struct.unpack_from("<I", data, 10)[0]
    dib_size = struct.unpack_from("<I", data, 14)[0]
    bmp_w = struct.unpack_from("<i", data, 18)[0]
    bmp_h = struct.unpack_from("<i", data, 22)[0]
    planes = struct.unpack_from("<H", data, 26)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    comp = struct.unpack_from("<I", data, 30)[0]

    if dib_size < 40 or planes != 1 or bpp not in (24, 32):
        raise ValueError(
            f"Unsupported BMP format (dib={dib_size}, planes={planes}, bpp={bpp})"
        )
    if comp not in (0, 3) or (comp == 3 and bpp != 32):
        raise ValueError(f"Unsupported BMP compression={comp} for bpp={bpp}")

    top_down = bmp_h < 0
    w = bmp_w
    h = -bmp_h if top_down else bmp_h
    if w <= 0 or h <= 0:
        raise ValueError(f"Invalid BMP dimensions {w}x{h}")

    bytes_per_px = bpp // 8
    row_stride = (w * bytes_per_px + 3) & ~3
    if data_off + row_stride * h > len(data):
        raise ValueError("Truncated BMP pixel data")

    out = bytearray(w * h * 3)
    for y in range(h):
        sy = y if top_down else (h - 1 - y)
        s_off = data_off + sy * row_stride
        d_off = y * w * 3
        row = data[s_off : s_off + w * bytes_per_px]
        if bytes_per_px == 3:
            out[d_off : d_off + w * 3 : 3] = row[2::3]
            out[d_off + 1 : d_off + w * 3 : 3] = row[1::3]
            out[d_off + 2 : d_off + w * 3 : 3] = row[0::3]
        else:
            out[d_off : d_off + w * 3 : 3] = row[2::4]
            out[d_off + 1 : d_off + w * 3 : 3] = row[1::4]
            out[d_off + 2 : d_off + w * 3 : 3] = row[0::4]

    return w, h, bytes(out)


def cover_resize_rgb24(
    src: bytes, src_w: int, src_h: int, dst_w: int, dst_h: int
) -> bytes:
    if src_w == dst_w and src_h == dst_h:
        return src

    if src_w * dst_h > dst_w * src_h:
        crop_h = float(src_h)
        crop_w = float(src_h) * dst_w / dst_h
        off_x = (src_w - crop_w) * 0.5
        off_y = 0.0
    else:
        crop_w = float(src_w)
        crop_h = float(src_w) * dst_h / dst_w
        off_x = 0.0
        off_y = (src_h - crop_h) * 0.5

    out = bytearray(dst_w * dst_h * 3)
    for y in range(dst_h):
        fy = off_y + (y + 0.5) * crop_h / dst_h - 0.5
        fy = max(0.0, min(float(src_h - 1), fy))
        y0 = int(fy)
        y1 = min(y0 + 1, src_h - 1)
        wy = fy - y0
        r0 = y0 * src_w * 3
        r1 = y1 * src_w * 3
        d_row = y * dst_w * 3
        for x in range(dst_w):
            fx = off_x + (x + 0.5) * crop_w / dst_w - 0.5
            fx = max(0.0, min(float(src_w - 1), fx))
            x0 = int(fx)
            x1 = min(x0 + 1, src_w - 1)
            wx = fx - x0

            w00 = (1.0 - wx) * (1.0 - wy)
            w10 = wx * (1.0 - wy)
            w01 = (1.0 - wx) * wy
            w11 = wx * wy

            p00 = r0 + x0 * 3
            p10 = r0 + x1 * 3
            p01 = r1 + x0 * 3
            p11 = r1 + x1 * 3
            d = d_row + x * 3

            for c in range(3):
                val = (
                    src[p00 + c] * w00
                    + src[p10 + c] * w10
                    + src[p01 + c] * w01
                    + src[p11 + c] * w11
                    + 0.5
                )
                out[d + c] = 255 if val > 255 else (0 if val < 0 else int(val))
    return bytes(out)


def convert_with_sips(
    src_path: str, dst_path: str, width: int, height: int
) -> None:
    sips = "/usr/bin/sips"
    if not os.path.exists(sips):
        raise RuntimeError(
            "Pillow is not installed and macOS /usr/bin/sips is unavailable"
        )

    with tempfile.TemporaryDirectory(prefix="gx9_lv_") as tmpdir:
        tmp_bmp = os.path.join(tmpdir, "conv.bmp")
        subprocess.run(
            [sips, "-s", "format", "bmp", src_path, "--out", tmp_bmp],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
        )

        w, h, _ = read_bmp_rgb24(tmp_bmp)
        if w != width or h != height:
            scale = max(width / float(w), height / float(h))
            scaled_w = max(width, int(round(w * scale)))
            scaled_h = max(height, int(round(h * scale)))
            subprocess.run(
                [
                    sips,
                    "--resampleHeightWidth",
                    str(scaled_h),
                    str(scaled_w),
                    "--cropToHeightWidth",
                    str(height),
                    str(width),
                    tmp_bmp,
                ],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )

        w, h, rgb = read_bmp_rgb24(tmp_bmp)
        if w != width or h != height:
            rgb = cover_resize_rgb24(rgb, w, h, width, height)
        write_p6_ppm(dst_path, width, height, rgb)


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Convert any PNG/JPG/HEIC/WebP/TIFF/BMP image to an 864x480 "
            "P6 PPM for QEMU GX9 LiveView (PVC02V_LV_IMAGE)."
        )
    )
    parser.add_argument("input", help="Source image path")
    parser.add_argument(
        "output_pos",
        nargs="?",
        default=None,
        help=f"Optional output PPM path (default: {DEFAULT_OUTPUT})",
    )
    parser.add_argument(
        "-o",
        "--output",
        default=None,
        help=f"Output PPM path (default: {DEFAULT_OUTPUT})",
    )
    parser.add_argument(
        "--width", type=int, default=DEFAULT_WIDTH, help="Target width (default: 864)"
    )
    parser.add_argument(
        "--height", type=int, default=DEFAULT_HEIGHT, help="Target height (default: 480)"
    )
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    src_path = args.input
    dst_path = args.output or args.output_pos or DEFAULT_OUTPUT

    if not os.path.isfile(src_path):
        print(f"Error: input image not found: {src_path}", file=sys.stderr)
        return 1
    if args.width <= 0 or args.height <= 0:
        print("Error: width and height must be positive integers", file=sys.stderr)
        return 1

    if convert_with_pillow(src_path, dst_path, args.width, args.height):
        backend = "Pillow"
    else:
        convert_with_sips(src_path, dst_path, args.width, args.height)
        backend = "sips"

    print(
        f"Wrote {args.width}x{args.height} P6 PPM ({backend}): {dst_path}\n"
        f"Launch with: PVC02V_LV_IMAGE={dst_path}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
