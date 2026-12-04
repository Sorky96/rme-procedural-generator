"""Read the tile stacks of an OTBM floor without loading companion XML files."""

import gzip
import re
import zlib
from dataclasses import dataclass
from pathlib import Path

from tibia_data import BinReader, ParseError


ROOT_TYPES = (0, 1)
MAP_DATA, TILE_AREA, TILE, ITEM, HOUSE_TILE = 2, 4, 5, 6, 14
TILE_FLAGS, INLINE_ITEM, COUNT = 3, 9, 15
NODE_MARKER = re.compile(rb"\xfd[\s\S]|[\xfe\xff]")
ESCAPED_BYTE = re.compile(rb"\xfd([\s\S])")


@dataclass(frozen=True)
class MapItem:
    id: int
    subtype: int = 0


def _properties(data, start, end):
    return ESCAPED_BYTE.sub(rb"\1", data[start:end])


def _nodes(data):
    """Yield (depth, type, property range) before entering each node's children."""
    depth = 0
    start = None
    root_closed = False
    for token in NODE_MARKER.finditer(data, 4):
        if token.end() - token.start() == 2:
            if not depth:
                raise ParseError("OTBM escape outside the root node")
            continue
        end = token.start()
        marker = data[end]
        if start is not None:
            if start == end:
                raise ParseError(f"OTBM node without a type at byte {start}")
            kind = data[start + 1] if data[start] == 0xFD else data[start]
            yield depth, kind, start + (2 if data[start] == 0xFD else 1), end
            start = None
        if marker == 0xFE:
            if root_closed or (not depth and end != 4):
                raise ParseError("unexpected OTBM root node")
            depth += 1
            start = end + 1
        else:
            if not depth:
                raise ParseError(f"unexpected OTBM node end at byte {end}")
            depth -= 1
            if not depth:
                root_closed = True
                if token.end() != len(data):
                    raise ParseError("trailing data after OTBM root node")
    if not root_closed:
        raise ParseError("unterminated OTBM root node")


def _item(reader, version, has_subtype, inline=False):
    item_id = reader.u16()
    subtype = 0
    if version == 0:
        if has_subtype is None:
            raise ParseError("OTBM version 1 requires item subtype metadata")
        if has_subtype(item_id):
            subtype = reader.u8()
    if inline:
        return MapItem(item_id, subtype)

    while reader.pos < reader.size:
        attr = reader.u8()
        if attr in (COUNT, 12):
            subtype = reader.u8()
        elif attr in (6, 7, 19):
            reader.read(reader.u16())
        elif attr in (4, 5, 10, 22):
            reader.read(2)
        elif attr in (14, 17, 41):
            reader.read(1)
        elif attr in (16, 18, 20, 21):
            reader.read(4)
        elif attr == 8:  # Teleport destination
            reader.read(5)
        else:
            break  # Other attributes do not affect the tile stack.
    return MapItem(item_id, subtype)


def read_floor(path, floor, has_subtype=None):
    """Return {(x, y): (MapItem, ...)} in serialized stack order."""
    data = Path(path).read_bytes()
    if data.startswith(b"\x1f\x8b"):
        try:
            data = gzip.decompress(data)
        except (OSError, EOFError, zlib.error) as error:
            raise ParseError(f"invalid gzip OTBM: {error}") from error
    if data[:4] not in (b"OTBM", b"\0" * 4):
        raise ParseError("expected an OTBM or zero file identifier")

    tiles = {}
    version = None
    map_data = False
    has_map_data = False
    area = None
    stack = None
    for depth, kind, start, end in _nodes(data):
        if depth == 1:
            if kind not in ROOT_TYPES:
                raise ParseError(f"unexpected OTBM root type {kind}")
            reader = BinReader(_properties(data, start, end))
            version = reader.u32()
            reader.read(12)  # Dimensions and item definition versions
            if version > 5:
                raise ParseError(f"unsupported OTBM header version {version}")
        elif depth == 2:
            map_data = kind == MAP_DATA
            has_map_data |= map_data
        elif depth == 3:
            area = None
            if map_data and kind == TILE_AREA:
                reader = BinReader(_properties(data, start, end))
                x, y, z = reader.u16(), reader.u16(), reader.u8()
                if z == floor:
                    area = x, y
        elif depth == 4:
            stack = None
            if area is not None and kind in (TILE, HOUSE_TILE):
                reader = BinReader(_properties(data, start, end))
                position = area[0] + reader.u8(), area[1] + reader.u8()
                if kind == HOUSE_TILE:
                    reader.read(4)
                if position in tiles:
                    raise ParseError(f"duplicate OTBM tile at {position}")
                stack = tiles[position] = []
                while reader.pos < reader.size:
                    attr = reader.u8()
                    if attr == TILE_FLAGS:
                        reader.read(4)
                    elif attr == INLINE_ITEM:
                        stack.append(_item(reader, version, has_subtype, inline=True))
                    else:
                        raise ParseError(f"unsupported OTBM tile attribute {attr} at {position}")
        elif depth == 5 and stack is not None and kind == ITEM:
            stack.append(_item(BinReader(_properties(data, start, end)), version, has_subtype))

    if not has_map_data:
        raise ParseError("OTBM root has no map data node")
    return {position: tuple(items) for position, items in tiles.items()}
