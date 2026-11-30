"""
PlatformIO pre-script：把 web/index.html 以 gzip 压缩后生成 C 数组头文件
src/assets/web/index_html_gz.h（接口说明 1. 部署约定：固件内置 gzip 页面）。

也可以单独运行：python3 tools/embed_web.py
"""
import gzip
import os

try:
    Import("env")  # noqa: F821  PlatformIO 注入
    ROOT = env["PROJECT_DIR"]  # noqa: F821
except Exception:  # 单独运行
    ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SRC = os.path.join(ROOT, "web", "index.html")
DST = os.path.join(ROOT, "src", "assets", "web", "index_html_gz.h")


def generate():
    data = open(SRC, "rb").read()
    gz = gzip.compress(data, compresslevel=9, mtime=0)
    os.makedirs(os.path.dirname(DST), exist_ok=True)
    lines = [
        "/**",
        " * @file index_html_gz.h",
        " * @brief Web 配置页面（web/index.html 的 gzip 数据），由 tools/embed_web.py 自动生成，请勿手改",
        " */",
        "#pragma once",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        f"static const size_t kIndexHtmlGzLen = {len(gz)};",
        "static const uint8_t kIndexHtmlGz[] = {",
    ]
    for i in range(0, len(gz), 20):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in gz[i:i + 20]) + ",")
    lines.append("};")
    content = "\n".join(lines) + "\n"
    old = open(DST, encoding="utf-8").read() if os.path.exists(DST) else ""
    if old != content:
        open(DST, "w", encoding="utf-8").write(content)
        print(f"embed_web: {len(data)} -> {len(gz)} bytes")


generate()
