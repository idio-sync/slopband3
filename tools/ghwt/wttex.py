"""Guitar Hero World Tour (Xbox 360) texture dictionaries (.tex.xen) and images (.img.xen).

usage: wttex.py <name.tex.xen | name.img.xen> <out dir>   (decodes to PNGs)

Inside the CHNK container (chnk.py) a .tex.xen is GH3's texture dictionary unchanged
(tools/gh3/tex.py: FACECAA7 011C header, 0x28-byte entries, 360 D3D fetch constants, tiled
DXT1/DXT5/DXN/A8R8G8B8 texels). Entries keep the mip-0 rule GH3's reader uses: mip 0 runs from
the data offset to the mips-1.. offset when that lies after it, else for `size` bytes (GHWT puts
the small textures' mip chains *before* their mip 0). A .img.xen is one entry at 0 with its
texels at 0x1000, as GH3's .img.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
import chnk  # noqa: E402
import tex as gh3tex  # noqa: E402

GPU_DXN = gh3tex.GPU_DXN

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_GLOBAL_TEX = rb_imports.path(r"extract\x_ghwt\DATA\COMPRESSED\PAK"
                                      r"\global_model_tex.pak.xen")


class TexDict(gh3tex.TexDict):
    """GH3's dictionary, keeping entries GH3's reader can't take (cube maps: their fetch
    constant doesn't hold a 2D size; GHWT's shared environment cube 7a3dd394 is one) out of the
    list instead of failing; `skipped` lists them."""

    def __init__(self, buf):
        if buf[:6] != b"\xFA\xCE\xCA\xA7\x01\x1C":
            raise ValueError("not a GH3/GHWT texture dictionary")
        count, table = struct.unpack_from(">HI", buf, 6)
        self.textures, self.skipped = [], []
        for i in range(count):
            p = table + i * 0x28
            try:
                self.textures.append(gh3tex.Texture(buf, p))
            except ValueError as ex:
                self.skipped.append((struct.unpack_from(">I", buf, p + 4)[0], str(ex)))
        self.by_checksum = {t.checksum: t for t in self.textures}


def load(path):
    return TexDict(chnk.load(path))


def load_global(path=DEFAULT_GLOBAL_TEX):
    """PAK/global_model_tex.pak.xen's dictionary: the textures every character shares and the
    talent .tex files leave out (the mouth/teeth set, lash/brow normal and specular maps, the
    eyes' normal and specular maps, the environment cube)."""
    import wtpak
    pk = wtpak.Pak(path)
    return [TexDict(e.data) for e in pk.by_ext(".tex")]


def load_img(path):
    return gh3tex.read_img(chnk.load(path))


def main():
    from PIL import Image
    src, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    if src.lower().endswith(".img.xen"):
        t = load_img(src)
        Image.fromarray(t.decode()).save(os.path.join(out, os.path.basename(src)[:-8] + ".png"))
        print(t)
        return
    for t in load(src).textures:
        try:
            img = t.decode()
        except ValueError as ex:
            print("skip", t, ex)
            continue
        fn = os.path.join(out, f"{t.checksum:08x}_{t.format_name}.png")
        Image.fromarray(img).save(fn)
        print(fn, t)


if __name__ == "__main__":
    main()
