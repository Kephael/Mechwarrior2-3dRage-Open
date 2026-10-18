#!/usr/bin/env python3
"""Read-only byte-level reproduction of the ATI PRJ/BWD/WTBO findings."""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import struct


def inspect(path):
    data = path.read_bytes()
    assert data[:4] == b"PROJ"
    assert struct.unpack_from("<I", data, 4)[0] + 8 == len(data)
    counts = collections.Counter()
    chunks = collections.Counter()
    parts = collections.Counter()
    total_vertices = total_faces = 0
    for directory in range(struct.unpack_from("<H", data, 24)[0]):
        category, index, index_size, symbols, symbol_size, _, _ = struct.unpack_from(
            "<4sIIIIHH", data, 26 + directory * 24)
        if category == b"FREE":
            continue
        assert data[index:index + 4] == b"INDX"
        assert data[symbols:symbols + 4] == b"SYMB"
        assert struct.unpack_from("<I", data, index + 4)[0] + 8 == index_size
        assert struct.unpack_from("<I", data, symbols + 4)[0] + 8 == symbol_size
        for resource_id in range(struct.unpack_from("<H", data, index + 18)[0]):
            offset, size = struct.unpack_from("<II", data, index + 22 + resource_id * 8)
            if offset == size == 0:
                continue
            assert data[offset:offset + 4] == b"DATA"
            assert struct.unpack_from("<I", data, offset + 4)[0] + 8 == size
            assert struct.unpack_from("<H", data, offset + 24)[0] == resource_id
            payload = data[offset + 62:offset + size]
            counts[category.rstrip(b"\0").decode()] += 1
            if category == b"BWD\0":
                assert payload[:4] == b"BWD\0"
                length, maximum = struct.unpack_from("<II", payload, 4)
                assert length == len(payload)
                cursor = 12
                while cursor < len(payload):
                    tag, length = struct.unpack_from("<4sI", payload, cursor)
                    assert 8 <= length <= maximum
                    chunks[tag.rstrip(b"\0").decode()] += 1
                    cursor += length
                assert cursor == len(payload)
            if category == b"POLY":
                cursor = meshes = 0
                while cursor < len(payload):
                    assert payload[cursor:cursor + 4] == b"WTBO"
                    vertices, faces, flags = struct.unpack_from("<HHI", payload, cursor + 24)
                    compact = flags == 3
                    cursor += 32 + vertices * (16 if compact else 40)
                    header = 4 if compact else 32
                    total_vertices += vertices
                    total_faces += faces
                    meshes += 1
                    for _ in range(faces):
                        corners = struct.unpack_from("<H", payload, cursor + header - 2)[0]
                        assert corners > 0
                        indices = struct.unpack_from("<" + str(corners) + "H", payload, cursor + header)
                        assert all(i < vertices for i in indices)
                        cursor += header + 2 * max(4, 3 * ((corners + 1) // 3) + 1)
                assert cursor == len(payload)
                parts[meshes] += 1
            if category == b"PAL\0":
                assert len(payload) == 768 and max(payload) <= 63
            if category == b"CEL\0":
                width, height = struct.unpack_from("<HH", payload)
                assert len(payload) == 4 + 2 * width * height
    return {"path": str(path), "sha256": hashlib.sha256(data).hexdigest(),
            "bytes": len(data), "resources": counts, "bwd_chunks": chunks,
            "wtb_object_counts": parts, "vertices": total_vertices, "faces": total_faces}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    print(json.dumps(inspect(parser.parse_args().project), indent=2, sort_keys=True))
