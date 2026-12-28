"""Packs the page of wifiFromPhone() into src/detail/wifi_page.h.

The page may load nothing from anywhere else: a phone on the set-up Wi-Fi has no internet.
Change index.html, then run: python extras/wifi-page/build.py
With --check it only says whether the header still holds this page.
"""
import gzip
import pathlib
import re
import sys

here = pathlib.Path(__file__).resolve().parent
header = here.parent.parent / "src" / "detail" / "wifi_page.h"
page = "\n".join(line.strip() for line in (here / "index.html").read_text(encoding="utf-8").splitlines() if line.strip()).encode("utf-8")

if "--check" in sys.argv:
    held = bytes(int(n) for n in re.findall(r"\d+", header.read_text(encoding="utf-8").split("{", 1)[1]))
    sys.exit(0 if gzip.decompress(held) == page else "src/detail/wifi_page.h is older than index.html: run extras/wifi-page/build.py")

packed = gzip.compress(page, 9, mtime=0)
rows = [", ".join(map(str, packed[i:i + 24])) for i in range(0, len(packed), 24)]
header.write_bytes(("// The page of wifiFromPhone(), packed with gzip. Made by extras/wifi-page/build.py from index.html: do not edit.\n"
                    "#pragma once\n\n#include <stdint.h>\n\nstatic const uint8_t WIFI_PAGE[] = {\n  " + ",\n  ".join(rows) + "};\n").encode())
print(f"{len(page):,} bytes, packed {len(packed):,}")
