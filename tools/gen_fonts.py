#!/usr/bin/env python3
"""
流境字库生成脚本（需求 4.2.2）

- 西文与数字：Inter（SIL OFL 1.1），中文：Noto Sans SC（SIL OFL 1.1），作为 LVGL fallback 字体。
- 大字号字库只包含实际用到的字符；中文字库只包含 src/ui/I18n.cpp 中出现的汉字。
- 生成后对数字做等宽处理（tabular figures）：所有 0~9 的 advance 统一为最宽数字，字形居中。

用法：python3 tools/gen_fonts.py
依赖：node / npx（自动下载 lv_font_conv@1.5.3）；字体文件放在 tools/cache/（脚本会尝试自动下载）。
"""
import os
import re
import subprocess
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(ROOT, "tools", "cache")
OUT = os.path.join(ROOT, "src", "assets", "fonts")
I18N = os.path.join(ROOT, "src", "ui", "I18n.cpp")

FONT_URLS = {
    "NotoSansSC-Regular.otf": "https://github.com/notofonts/noto-cjk/raw/main/Sans/SubsetOTF/SC/NotoSansSC-Regular.otf",
    "NotoSansSC-Medium.otf": "https://github.com/notofonts/noto-cjk/raw/main/Sans/SubsetOTF/SC/NotoSansSC-Medium.otf",
}
INTER_ZIP = "https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip"

ASCII = "0x20-0x7E"  # 注意：make_tabular 按 "a-b" 解析
EXTRA = "·°−"


def ensure_fonts():
    os.makedirs(CACHE, exist_ok=True)
    need_inter = any(not os.path.exists(os.path.join(CACHE, f"Inter-{w}.ttf")) for w in ("Bold", "Regular", "Medium"))
    if need_inter:
        import zipfile, io
        print("downloading Inter ...")
        data = urllib.request.urlopen(INTER_ZIP).read()
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for w in ("Bold", "Regular", "Medium"):
                with open(os.path.join(CACHE, f"Inter-{w}.ttf"), "wb") as f:
                    f.write(z.read(f"extras/ttf/Inter-{w}.ttf"))
    for name, url in FONT_URLS.items():
        path = os.path.join(CACHE, name)
        if not os.path.exists(path):
            print(f"downloading {name} ...")
            urllib.request.urlretrieve(url, path)


def cjk_chars():
    text = open(I18N, encoding="utf-8").read()
    # 只取字符串字面量里的汉字，忽略注释
    literal = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', text))
    chars = sorted({c for c in literal if "\u2e80" <= c <= "\u9fff" or "\uff00" <= c <= "\uffef"})
    return "".join(chars)


def conv(name, font, size, *, rng=None, symbols=None, fallback=None, kerning=True):
    out = os.path.join(OUT, f"{name}.c")
    cmd = ["npx", "-y", "lv_font_conv@1.5.3", "--format", "lvgl", "--bpp", "4", "--size", str(size),
           "--no-compress", "--lv-include", "lvgl.h", "--lv-font-name", name, "-o", out,
           "--font", os.path.join(CACHE, font)]
    if rng:
        cmd += ["-r", rng]
    if symbols:
        cmd += ["--symbols", symbols]
    if fallback:
        cmd += ["--lv-fallback", fallback]
    if not kerning:
        cmd += ["--no-kerning"]
    print(" ".join(cmd[3:8]), name)
    subprocess.check_call(cmd)
    return out


GLYPH_RE = re.compile(
    r"\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}")


def codepoints(rng, symbols):
    cps = set()
    if rng:
        a, b = (int(x, 0) for x in rng.split("-"))
        cps.update(range(a, b + 1))
    if symbols:
        cps.update(ord(c) for c in symbols)
    return sorted(cps)


def make_tabular(path, rng=None, symbols=None):
    """把 0~9 的 advance 统一为最宽数字（adv_w 单位为 1/16 px），并把字形水平居中。

    lv_font_conv 按码位升序分配 glyph id（id 0 保留），据此定位数字对应的 glyph_dsc 行。
    """
    cps = codepoints(rng, symbols)
    digit_ids = {cps.index(c) + 1 for c in range(0x30, 0x3A) if c in cps}
    src = open(path, encoding="utf-8").read()
    head, sep, rest = src.partition("glyph_dsc[] = {")
    body, sep2, tail = rest.partition("};")
    rows = body.split("\n")
    entries = [(i, GLYPH_RE.search(r)) for i, r in enumerate(rows)]
    entries = [(i, m) for i, m in entries if m]
    digits = {i: m for gid, (i, m) in enumerate(entries) if gid in digit_ids}
    if len(digits) != 10:
        raise RuntimeError(f"tabular: digits not found in {path}")
    max_adv = max(int(m.group(2)) for m in digits.values())
    for i, m in digits.items():
        adv = int(m.group(2))
        ofs_x = int(m.group(5)) + round((max_adv - adv) / 32)
        new = (f"{{.bitmap_index = {m.group(1)}, .adv_w = {max_adv}, .box_w = {m.group(3)}, .box_h = {m.group(4)}, "
               f".ofs_x = {ofs_x}, .ofs_y = {m.group(6)}}}")
        rows[i] = rows[i][:m.start()] + new + rows[i][m.end():]
    open(path, "w", encoding="utf-8").write(head + sep + "\n".join(rows) + sep2 + tail)


def main():
    ensure_fonts()
    os.makedirs(OUT, exist_ok=True)
    zh = cjk_chars()
    print(f"CJK chars ({len(zh)}): {zh}")

    # 中文 fallback 字库
    conv("af_cjk_20", "NotoSansSC-Regular.otf", 20, symbols=zh)
    conv("af_cjk_16", "NotoSansSC-Regular.otf", 16, symbols=zh)
    conv("af_cjk_14", "NotoSansSC-Medium.otf", 14, symbols=zh)

    # Inter 字库
    # 数字等宽：主数值、正文和信息页数值；标签字库保留字距调整
    specs = [
        ("af_hero_96", "Inter-Bold.ttf", 96, None, "0123456789:-", None, False, True),
        ("af_display_44", "Inter-Bold.ttf", 44, None, "0123456789.-°%", None, False, True),
        ("af_body_20", "Inter-Regular.ttf", 20, ASCII, EXTRA, "af_cjk_20", False, True),
        ("af_small_16", "Inter-Regular.ttf", 16, ASCII, EXTRA, "af_cjk_16", False, True),
        ("af_label_13", "Inter-Medium.ttf", 13, ASCII, EXTRA, None, True, False),
        ("af_label_14", "Inter-Medium.ttf", 14, ASCII, EXTRA, "af_cjk_14", True, False),
    ]
    for name, font, size, rng, sym, fb, kern, tab in specs:
        path = conv(name, font, size, rng=rng, symbols=sym, fallback=fb, kerning=kern)
        if tab:
            make_tabular(path, rng, sym)
    print("done")


if __name__ == "__main__":
    sys.exit(main())
