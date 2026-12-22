#!/usr/bin/env python3
"""Generate PSK125R coded symbols using an existing local fldigi checkout."""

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
    interleave interleaver(2, 40, INTERLEAVE_FWD);
    const auto bit = [&](int input) {
        unsigned int pair = codec.encode(input);
        interleaver.bits(&pair);
        std::cout << (pair & 1U) << ((pair >> 1U) & 1U);
    };
    const auto character = [&](int value) {
        for (const char *code = varienc(value); *code; ++code)
            bit(*code == '1');
    };
    for (int i = 0; i < 128; ++i) bit(i % 2 == 0 ? 1 : 0);
    character(0);
    for (unsigned char value : std::string(argv[1])) character(value);
    for (int i = 0; i < 128; ++i) bit(1);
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
    parser.add_argument("text", help="ASCII text to encode")
    parser.add_argument("--compiler", default="c++", help="C++ compiler (default: c++)")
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
    with tempfile.TemporaryDirectory(prefix="psk125r-fldigi-") as directory:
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
