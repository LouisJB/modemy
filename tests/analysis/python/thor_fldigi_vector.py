#!/usr/bin/env python3
"""Generate THOR tone numbers using an existing local fldigi checkout."""

import argparse
from pathlib import Path
import subprocess
import tempfile


HARNESS = r"""
#include "interleave.h"
#include "mfskvaricode.h"
#include "viterbi.h"
#include <iostream>
#include <string>

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    encoder codec(7, 0x6d, 0x4f);
    interleave interleaver(4, 10, INTERLEAVE_FWD);
    unsigned int pending = 0, bitcount = 0, tone = 0;
    const auto symbol = [&](unsigned int value) {
        tone = (tone + 2 + value) % 18;
        std::cout << tone << ' ';
    };
    const auto character = [&](int value) {
        for (const char *code = varienc(value); *code; ++code) {
            unsigned int pair = codec.encode(*code == '1');
            for (int i = 0; i < 2; ++i) {
                pending = (pending << 1) | ((pair >> i) & 1);
                if (++bitcount == 4) {
                    interleaver.bits(&pending);
                    symbol(pending);
                    pending = bitcount = 0;
                }
            }
        }
    };
    for (int i = 0; i < 16; ++i) symbol(0);
    character(0);
    character('\r');
    character(2);
    character('\r');
    for (unsigned char value : std::string(argv[1])) character(value);
    character('\r');
    character(4);
    character('\r');
    for (int i = 0; i < 30; ++i) character(0);
    std::cout << '\n';
}
"""

PARITY = r"""
#pragma once
inline int parity(unsigned int n) {
    int result = 0;
    while (n != 0) { result ^= static_cast<int>(n & 1U); n >>= 1; }
    return result;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fldigi", type=Path, help="path to a local fldigi source checkout")
    parser.add_argument("text", help="printable ASCII text to encode")
    parser.add_argument("--compiler", default="c++")
    args = parser.parse_args()
    if not args.text.isascii() or any(ord(char) < 32 or ord(char) > 126 for char in args.text):
        parser.error("text must contain printable ASCII only")
    root = args.fldigi.resolve()
    sources = [
        root / "src/filters/viterbi.cxx",
        root / "src/mfsk/interleave.cxx",
        root / "src/mfsk/mfskvaricode.cxx",
    ]
    if not (root / "src/include/viterbi.h").is_file() or not all(
        path.is_file() for path in sources
    ):
        parser.error("fldigi source files not found in checkout")
    with tempfile.TemporaryDirectory(prefix="thor-fldigi-") as directory:
        tmp = Path(directory)
        (tmp / "config.h").write_text("#pragma once\n", encoding="ascii")
        (tmp / "misc.h").write_text(PARITY, encoding="ascii")
        (tmp / "reference.cpp").write_text(HARNESS, encoding="ascii")
        subprocess.run(
            [
                args.compiler, "-O2", "-std=gnu++17", "-I", str(tmp),
                "-I", str(root / "src/include"), str(tmp / "reference.cpp"),
                *(str(path) for path in sources), "-o", str(tmp / "reference"),
            ],
            check=True,
        )
        subprocess.run([str(tmp / "reference"), args.text], check=True)


if __name__ == "__main__":
    main()
