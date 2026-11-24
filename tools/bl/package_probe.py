"""Read Brütal Legend's PC package records and unpack selected resources."""
from dataclasses import dataclass
from struct import unpack_from
import zlib

from bl_paths import STEAM_PACKS, WORK


@dataclass(frozen=True)
class Resource:
    path: str
    kind: str
    offset: int
    packed_size: int
    content_size: int
    compression: int


def index(header):
    data = header.read_bytes()
    if data[:5] != b"dfpf\x05":
        raise ValueError(f"Unsupported package header: {header}")
    type_start, name_start, type_count, _, count = unpack_from(">QQIII", data, 8)
    table_start, = unpack_from(">Q", data, 56)
    kinds = []
    for _ in range(type_count):
        length, = unpack_from(">I", data, type_start)
        kinds.append(data[type_start + 4:type_start + 4 + length].rstrip(b"\0").decode("ascii"))
        type_start += 16 + length
    for index in range(count):
        start = table_start + 16 * index
        record = int.from_bytes(data[start:start + 16], "big")
        name_offset = name_start + ((record >> 83) & 0x1fffff)
        path = data[name_offset:data.index(0, name_offset)].decode("ascii")
        yield Resource(path, kinds[(record >> 5) & 127],
                       (record >> 35) & 0x1fffffff, (record >> 12) & 0x7fffff,
                       record >> 104, record & 15)


def unpack(stream, resource):
    stream.seek(resource.offset)
    payload = stream.read(resource.packed_size)
    if len(payload) != resource.packed_size:
        raise ValueError(f"Truncated resource: {resource.path}")
    if resource.compression == 8:
        payload = zlib.decompress(payload)
    elif resource.compression != 4:
        raise ValueError(f"Unsupported compression: {resource.compression}")
    if len(payload) < resource.content_size:
        raise ValueError(f"Invalid content size: {resource.path}")
    return payload


if __name__ == "__main__":
    WORK.mkdir(parents=True, exist_ok=True)
    name = "characters/bipeds/a20_lita/rig/a20_lita"
    for pack, kind in (("RgS_Ctsn", "Mesh"), ("RgB_Ctsn", "Rig"), ("Man_Trivial", "MeshSet")):
        header = STEAM_PACKS / f"{pack}.~h"
        matches = [resource for resource in index(header)
                   if resource.kind == kind and (resource.path == name or
                                                   resource.path.startswith(name + "_lod"))]
        if not matches:
            raise ValueError(f"{kind} for {name} was not found in {header.name}")
        with header.with_suffix(".~p").open("rb") as stream:
            for resource in matches:
                payload = unpack(stream, resource)
                output = WORK / f"{resource.path.rsplit('/', 1)[-1]}.{kind.lower()}"
                output.write_bytes(payload)
                print(f"{output.name}: {len(payload):,} bytes ({resource.content_size:,} content)")
