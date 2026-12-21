#!/usr/bin/env python3
"""產生 SmartLedger App 圖示（AppIcon.icns）。

純 Python 實作（無第三方套件），僅用 macOS 內建的 sips 與 iconutil
把點陣圖轉成 .icns。設計：漸層綠圓角背景＋白色筆記本＋金色 ¥ 硬幣。

用法（在專案根目錄執行）：
    python3 tools/make_icon.py
"""
import math
import os
import struct
import subprocess
import sys
import zlib

SIZE = 1024
APP_RES = os.path.join(os.path.dirname(__file__), "..",
                       "SmartLedger.app", "Contents", "Resources")


def clamp(v):
    return 0.0 if v < 0 else (1.0 if v > 1 else v)


class Canvas:
    """RGBA 點陣圖，以 source-over 方式疊圖。"""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.buf = bytearray(w * h * 4)

    def blend(self, x, y, rgba, a):
        if a <= 0 or x < 0 or y < 0 or x >= self.w or y >= self.h:
            return
        i = (y * self.w + x) * 4
        r, g, b = rgba
        da = self.buf[i + 3] / 255.0
        na = a + da * (1 - a)
        if na <= 0:
            return
        self.buf[i] = int((r * a + self.buf[i] * da * (1 - a)) / na)
        self.buf[i + 1] = int((g * a + self.buf[i + 1] * da * (1 - a)) / na)
        self.buf[i + 2] = int((b * a + self.buf[i + 2] * da * (1 - a)) / na)
        self.buf[i + 3] = int(na * 255)

    def fill_rounded_rect(self, x0, y0, x1, y1, radius, color):
        for py in range(max(0, int(y0) - 1), min(self.h, int(y1) + 2)):
            for px in range(max(0, int(x0) - 1), min(self.w, int(x1) + 2)):
                cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
                hx, hy = (x1 - x0) / 2 - radius, (y1 - y0) / 2 - radius
                dx = abs(px + 0.5 - cx) - hx
                dy = abs(py + 0.5 - cy) - hy
                dist = (math.hypot(max(dx, 0), max(dy, 0))
                        + min(max(dx, dy), 0) - radius)
                self.blend(px, py, color, clamp(0.5 - dist))

    def fill_circle(self, cx, cy, r, color):
        for py in range(max(0, int(cy - r) - 1), min(self.h, int(cy + r) + 2)):
            for px in range(max(0, int(cx - r) - 1), min(self.w, int(cx + r) + 2)):
                d = math.hypot(px + 0.5 - cx, py + 0.5 - cy)
                self.blend(px, py, color, clamp(r - d + 0.5))

    def thick_line(self, x1, y1, x2, y2, width, color):
        r = width / 2
        n = max(1, int(math.hypot(x2 - x1, y2 - y1) * 2))
        for i in range(n + 1):
            t = i / n
            self.fill_circle(x1 + (x2 - x1) * t, y1 + (y2 - y1) * t, r, color)

    def write_png(self, path):
        raw = bytearray()
        stride = self.w * 4
        for y in range(self.h):
            raw.append(0)  # filter: none
            raw += self.buf[y * stride:(y + 1) * stride]

        def chunk(tag, data):
            return (struct.pack(">I", len(data)) + tag + data
                    + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

        png = b"\x89PNG\r\n\x1a\n"
        png += chunk(b"IHDR", struct.pack(">IIBBBBB",
                                          self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        png += chunk(b"IEND", b"")
        with open(path, "wb") as f:
            f.write(png)


def main():
    c = Canvas(SIZE, SIZE)

    # 背景：漸層綠圓角方形
    top, bottom = (16, 185, 129), (4, 120, 87)  # #10B981 -> #047857
    m, rad = 64, 210
    for py in range(m, SIZE - m):
        t = (py - m) / (SIZE - 2 * m)
        color = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        c.fill_rounded_rect(m, py, SIZE - m, py + 1, rad, color)

    # 白色筆記本
    c.fill_rounded_rect(232, 184, 792, 840, 56, (255, 255, 255))
    # 筆記本橫線（綠）
    for y, x1, x2 in ((330, 312, 712), (450, 312, 712),
                      (570, 312, 712), (690, 312, 552)):
        c.fill_rounded_rect(x1, y, x2, y + 44, 22, (16, 185, 129))

    # 金色硬幣＋¥ 符號
    coin = (748, 776)
    c.fill_circle(coin[0], coin[1], 158, (180, 83, 9))     # 外圈陰影
    c.fill_circle(coin[0], coin[1] - 6, 150, (245, 158, 11))
    c.fill_circle(coin[0], coin[1] - 6, 122, (251, 191, 36))
    ink = (120, 53, 15)
    cx, cy = coin[0], coin[1] - 6
    c.thick_line(cx - 52, cy - 66, cx, cy - 8, 26, ink)    # ¥ 上 V 左
    c.thick_line(cx + 52, cy - 66, cx, cy - 8, 26, ink)    # ¥ 上 V 右
    c.thick_line(cx, cy - 8, cx, cy + 74, 26, ink)         # ¥ 豎線
    c.thick_line(cx - 46, cy + 16, cx + 46, cy + 16, 20, ink)  # ¥ 橫線 1
    c.thick_line(cx - 46, cy + 48, cx + 46, cy + 48, 20, ink)  # ¥ 橫線 2

    # 輸出 master.png 並轉成 .icns
    root = os.path.normpath(os.path.join(os.path.dirname(__file__), ".."))
    master = os.path.join(root, "AppIcon.master.png")
    c.write_png(master)

    iconset = os.path.join(root, "AppIcon.iconset")
    os.makedirs(iconset, exist_ok=True)
    for s in (16, 32, 128, 256, 512):
        for scale, name in ((1, f"icon_{s}x{s}.png"), (2, f"icon_{s}x{s}@2x.png")):
            subprocess.run(["sips", "-z", str(s * scale), str(s * scale),
                            master, "--out", os.path.join(iconset, name)],
                           check=True, capture_output=True)

    res = os.path.normpath(APP_RES)
    os.makedirs(res, exist_ok=True)
    subprocess.run(["iconutil", "-c", "icns", iconset,
                    "-o", os.path.join(res, "AppIcon.icns")], check=True)

    # 清理暫存
    os.remove(master)
    subprocess.run(["rm", "-rf", iconset], check=True)
    print("AppIcon.icns 已產生於", res)


if __name__ == "__main__":
    sys.exit(main())