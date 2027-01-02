#!/usr/bin/env python3
"""Exercise the epcompress CLI in a disposable directory. No external assets."""
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path


def check(executable):
    with tempfile.TemporaryDirectory(prefix="epcompress-") as directory:
        root = Path(directory)

        def run(*args, reject=False):
            result = subprocess.run([executable, *args], cwd=root,
                                    stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, timeout=60)
            if (result.returncode != 0) != reject:
                raise RuntimeError(f"{args}: {result.returncode}, "
                                   f"{result.stderr[-300:]!r}")

        def compare(name, expected):
            if (root / name).read_bytes() != expected:
                raise RuntimeError(f"Data mismatch in {name}")

        def roundtrip(mode, data, extract=None):
            (root / "input").write_bytes(data)
            run("-raw", *mode, "input", "packed")
            opts = mode if extract is None else extract
            run("-t", "-raw", *opts, "packed")
            run("-x", "-raw", *opts, "packed", "output")
            compare("output", data)
            (root / "output").unlink()
            packed = (root / "packed").read_bytes()
            (root / "packed").unlink()
            return packed

        sample = bytes(range(256)) * 4 + b"\x00" * 512 + b"EP128" * 77
        for n in range(7):
            mode = [f"-m{n}"]
            stream = roundtrip(mode, sample)
            if n == 5 and zlib.decompress(stream) != sample:
                raise RuntimeError("M5 zlib mismatch")
            if n in (1, 4, 5, 6):
                run(*mode, "input", "invalid", reject=True)
            (root / "one.bin").write_bytes(sample)
            (root / "two.bin").write_bytes(sample[::-1])
            run("-a", *mode, "one.bin", "two.bin", "archive")
            (root / "one.bin").unlink()
            (root / "two.bin").unlink()
            run("-t", "-a", *mode, "archive")
            run("-x", "-a", *mode, "archive")
            compare("one.bin", sample)
            compare("two.bin", sample[::-1])
            (root / "archive").unlink()
            print(f"M{n}: {len(sample)} -> {len(stream)} bytes")

        roundtrip(["-mz"], sample, ["-m5"])
        roundtrip([], sample, ["-m2"])
        roundtrip(["-m", "4"], sample)
        encoding = "BG1R,G,,12345678,0123456789ABCDEF"
        roundtrip(["--m6:" + encoding], sample, ["-m6:" + encoding])
        roundtrip(["-m6:" + encoding, "-m6"], sample, ["-m6"])
        for args in (["-m", "garbage"], ["-m7"], ["-m6:"], ["-m6:bad"]):
            run("-raw", *args, "input", "invalid", reject=True)

        for n in (0, 2, 3):
            program = b"\x00\x05" + len(sample).to_bytes(2, "little")
            program += bytes(12) + sample
            (root / "test.com").write_bytes(program)
            run(f"-m{n}", "test.com", "sfx.com")
            run("-t", "sfx.com")
            run("-x", "sfx.com", "restored.com")
            compare("restored.com", program)
            (root / "restored.com").unlink()
            (root / "sfx.com").unlink()
        print("CLI, archives, custom M6, zlib and EXOS program checks passed")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("Usage: python3 test_epcompress.py /path/to/epcompress")
    check(str(Path(sys.argv[1]).resolve(strict=True)))
