"""Decode unencrypted .mogg files (Harmonix's Ogg Vorbis with a header) to WAV with ffmpeg.

usage: mogg2wav.py <out dir> <file.mogg>... [--ffmpeg PATH]
A .mogg starts with u32 version (10 = unencrypted) and u32 offset of the Ogg data.
"""
import os
import struct
import subprocess
import sys
import tempfile


def main():
    args = sys.argv[1:]
    ffmpeg = r"C:\ffmpeg\bin\ffmpeg.exe"
    if "--ffmpeg" in args:
        i = args.index("--ffmpeg")
        ffmpeg = args[i + 1]
        del args[i:i + 2]
    out, files = args[0], args[1:]
    os.makedirs(out, exist_ok=True)
    for f in files:
        b = open(f, "rb").read()
        ver, off = struct.unpack_from("<II", b, 0)
        if ver != 10:
            print(f"{f}: version {ver}, encrypted? skipped")
            continue
        with tempfile.NamedTemporaryFile(suffix=".ogg", delete=False) as t:
            t.write(b[off:])
            tmp = t.name
        dst = os.path.join(out, os.path.basename(f)[:-5] + ".wav")
        p = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", tmp, dst],
                           capture_output=True, text=True)
        os.remove(tmp)
        print(dst if p.returncode == 0 else f"{f}: FAILED {p.stderr[:200]}")


if __name__ == "__main__":
    main()
