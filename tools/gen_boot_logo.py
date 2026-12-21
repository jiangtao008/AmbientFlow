#!/usr/bin/env python3
"""
开机动画文字遮罩生成脚本
- 把主标题“小涛出品”（资源圆体 Resource Han Rounded CN Heavy，圆润加粗）和副标题“AMBIENT FLOW”（Inter Medium）按画布坐标渲染为
  8 位 alpha 位图，裁掉空白后输出 src/assets/boot/boot_logo.h。
- 画布由左右两块 428 宽的屏组成，主标题四个字左右各两个，拼缝落在“涛”“出”之间。
- 4 倍超采样后缩小，保证边缘抗锯齿。
用法：python3 tools/gen_boot_logo.py（依赖 Pillow；Inter 复用 tools/cache/，可先运行 gen_fonts.py 下载；
      资源圆体缺失时自动下载并用 bsdtar 解压 .7z）
"""
import os
import subprocess
import sys
import urllib.request

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(ROOT, "tools", "cache")
DST = os.path.join(ROOT, "src", "assets", "boot", "boot_logo.h")
# 资源圆体（SIL OFL 1.1）：https://github.com/CyanoHao/Resource-Han-Rounded
TITLE_FONT = os.path.join(CACHE, "rhr", "ResourceHanRoundedCN-Heavy.ttf")
TITLE_FONT_URL = "https://github.com/CyanoHao/Resource-Han-Rounded/releases/download/v0.990/RHR-CN-0.990.7z"

W, H = 856, 142
SS = 4                       # 超采样倍数
TITLE = "小涛出品"
TITLE_SIZE = 58
TITLE_CY = 60                # 主标题中心 Y
TITLE_CX = [W / 2 - 114, W / 2 - 38, W / 2 + 38, W / 2 + 114]   # 每个字的中心 X，拼缝在中间
SUB = "AMBIENT FLOW"
SUB_SIZE = 11
SUB_CY = 111
SUB_TRACK = 4.5              # 副标题字距（px）


def ensure_title_font():
    if os.path.exists(TITLE_FONT):
        return
    archive = os.path.join(CACHE, "rhr-cn.7z")
    print("downloading Resource Han Rounded ...")
    urllib.request.urlretrieve(TITLE_FONT_URL, archive)
    os.makedirs(os.path.dirname(TITLE_FONT), exist_ok=True)
    subprocess.check_call(["bsdtar", "-xf", archive, "-C", os.path.dirname(TITLE_FONT)])
    os.remove(archive)


def render(draw_fn):
    img = Image.new("L", (W * SS, H * SS), 0)
    draw_fn(ImageDraw.Draw(img))
    img = img.resize((W, H), Image.LANCZOS)
    x0, y0, x1, y1 = img.getbbox()
    return img.crop((x0, y0, x1, y1)), x0, y0


def draw_title(d):
    font = ImageFont.truetype(TITLE_FONT, TITLE_SIZE * SS)
    for ch, cx in zip(TITLE, TITLE_CX):
        d.text((cx * SS, TITLE_CY * SS), ch, font=font, fill=255, anchor="mm")


def draw_sub(d):
    font = ImageFont.truetype(os.path.join(CACHE, "Inter-Medium.ttf"), SUB_SIZE * SS)
    widths = [font.getlength(c) for c in SUB]
    total = sum(widths) + SUB_TRACK * SS * (len(SUB) - 1)
    x = W / 2 * SS - total / 2
    for c, w in zip(SUB, widths):
        d.text((x, SUB_CY * SS), c, font=font, fill=255, anchor="lm")
        x += w + SUB_TRACK * SS


def c_array(name, img):
    data = img.tobytes()
    lines = []
    for i in range(0, len(data), 24):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in data[i:i + 24]) + ",")
    return f"const uint8_t {name}[] = {{\n" + "\n".join(lines) + "\n};\n"


def main():
    ensure_title_font()
    title, tx, ty = render(draw_title)
    sub, sx, sy = render(draw_sub)
    os.makedirs(os.path.dirname(DST), exist_ok=True)
    with open(DST, "w", encoding="utf-8") as f:
        f.write("/**\n"
                " * @file boot_logo.h\n"
                " * @brief 开机动画文字遮罩（8 位 alpha，画布坐标），由 tools/gen_boot_logo.py 自动生成，请勿手改\n"
                " * 字体：资源圆体 Resource Han Rounded / Inter（SIL OFL 1.1）\n"
                " */\n#pragma once\n#include <stdint.h>\nnamespace af {\nnamespace bootlogo {\n")
        for p, img, x, y in (("kTitle", title, tx, ty), ("kSub", sub, sx, sy)):
            f.write(f"constexpr int {p}X = {x}, {p}Y = {y}, {p}W = {img.width}, {p}H = {img.height};\n")
        f.write(c_array("kTitleMask", title))
        f.write(c_array("kSubMask", sub))
        f.write("}  // namespace bootlogo\n}  // namespace af\n")
    print(f"title {title.size} at ({tx},{ty}), sub {sub.size} at ({sx},{sy}) -> {DST}")


if __name__ == "__main__":
    sys.exit(main())
