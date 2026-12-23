#!/usr/bin/env python3
"""Generate SCAMP frames using a local RFBitBanger Golay implementation."""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "golay.h"

uint8_t hamming_weight_16(uint16_t value) {
    uint8_t count = 0;
    while (value) { value &= value - 1; ++count; }
    return count;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        uint32_t word = golay_encode((uint16_t)strtoul(argv[i], 0, 0));
        uint32_t frame = 0;
        for (int n = 0; n < 6; ++n) {
            uint32_t nibble = (word >> (20 - n * 4)) & 15;
            frame = (frame << 5) | (((nibble ^ 8) & 8) << 1) | nibble;
        }
        printf("%03lx %08x\n", strtoul(argv[i], 0, 0), frame);
    }
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path, help="local RFBitBanger checkout")
    parser.add_argument("words", nargs="+", type=lambda value: int(value, 0),
                        help="12-bit data words, decimal or 0x-prefixed")
    parser.add_argument("--compiler", default="cc")
    args = parser.parse_args()
    if any(value < 0 or value > 0xFFF for value in args.words):
        parser.error("data words must be between 0 and 0xfff")
    source = args.checkout / "Code/RFBitBanger/golay.c"
    if not source.is_file():
        parser.error("RFBitBanger Golay source not found")
    with tempfile.TemporaryDirectory(prefix="scamp-reference-") as directory:
        tmp = Path(directory)
        shutil.copyfile(source, tmp / "golay.c")
        (tmp / "NonArduino.h").write_text(
            "#include <stdint.h>\n#define PROGMEM\n"
            "#define pgm_read_word_near(p) (*(p))\n", encoding="ascii")
        (tmp / "dspint.h").write_text("#pragma once\n", encoding="ascii")
        (tmp / "golay.h").write_text(
            "#include <stdint.h>\nuint8_t hamming_weight_16(uint16_t);\n"
            "uint32_t golay_encode(uint16_t);\n", encoding="ascii")
        (tmp / "reference.c").write_text(HARNESS, encoding="ascii")
        executable = tmp / "reference"
        subprocess.run(
            [args.compiler, "-std=gnu11", str(tmp / "golay.c"),
             str(tmp / "reference.c"), "-o", str(executable)], check=True)
        subprocess.run([str(executable), *(hex(value) for value in args.words)],
                       check=True)


if __name__ == "__main__":
    main()
