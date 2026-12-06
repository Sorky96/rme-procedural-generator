"""Synthetic OTBM, sprite placement, and terrain metric tests."""

import gzip
import struct
import tempfile
import unittest
from pathlib import Path

from map_compare import Rect, Renderer, learn_footprints, metrics, render_sheet, shore_metrics
from otbm import MapItem, read_floor
from tibia_data import ParseError, Thing


def node(kind, properties=b"", *children):
    escaped = bytearray()
    for byte in bytes([kind]) + properties:
        if byte >= 253:
            escaped.append(253)
        escaped.append(byte)
    return b"\xfe" + escaped + b"".join(children) + b"\xff"


def fixture(version=3):
    nested = node(6, struct.pack("<H", 700))
    ground = b"\x09" + struct.pack("<H", 253)
    item = struct.pack("<H", 510) + (b"\xfd" if version == 0 else b"\x0f\xfd")
    tile = node(14, b"\xfd\x01" + struct.pack("<I", 42) + b"\x03" + b"\xff" * 4 + ground,
                node(6, item, nested), node(6, struct.pack("<H", 520)))
    area = node(4, struct.pack("<HHB", 256, 512, 7), tile, node(5, b"\xfc\x01" + ground))
    other_floor = node(4, struct.pack("<HHB", 256, 512, 8), node(5, b"\xfd\x01" + ground))
    header = struct.pack("<IHHII", version, 0, 0, 3, 57)
    return b"OTBM" + node(0, header, node(2, b"", area, other_floor))


class FixtureAssets:
    def __init__(self):
        self.things = {}
        self.names = {}
        self.borders = set()
        self.add_thing(253, [6, 6, 1, 2, 6, 6, 6, 6], pattern_x=2, pattern_y=2, frames=2)
        self.add_thing(510, [3, 4, 7, 8], width=2, height=2)
        self.add_thing(520, [5], offset=16)

    def add_thing(self, item_id, sprites, width=1, height=1, pattern_x=1, pattern_y=1, frames=1, offset=0):
        thing = self.things[item_id] = Thing("item", item_id)
        thing.values["offsetX"] = offset
        thing.frame_groups.append({
            "width": width, "height": height, "layers": 1, "patternX": pattern_x, "patternY": pattern_y,
            "patternZ": 1, "frames": frames, "spriteIds": sprites,
        })

    def group(self, item_id):
        return "ground" if item_id == 253 else None

    def item_name(self, item_id):
        return self.names.get(item_id, str(item_id))

    def is_border(self, item_id):
        return item_id in self.borders

    def ground_name(self, item_id):
        return "earth" if item_id == 253 else "sand"


class MapCompareTests(unittest.TestCase):
    def test_shore_counts_only_known_wet_to_dry_edges(self):
        grounds = {(x, y): "grass" for x in range(7) for y in range(6)}
        for x in range(1, 5):
            for y in range(1, 4):
                grounds[x, y] = "water" if x < 3 else "shallows"
        grounds[5, 2] = "water"
        grounds[2, 1] = "grass"
        del grounds[0, 3]
        shore = shore_metrics(grounds, Rect(0, 0, 7, 6), {"water", "shallows"}, 4)
        self.assertEqual(shore["water_cells"], 12)
        self.assertEqual(shore["edges"], 17)
        self.assertEqual(shore["spurs"], 2)
        self.assertEqual(shore["notches"], 1)
        self.assertEqual(shore["straight_runs"]["longest_run"], 4)

    def read(self, data, floor=7, has_subtype=None):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "fixture.otbm"
            path.write_bytes(data)
            return read_floor(path, floor, has_subtype)

    def test_reads_escaped_house_tile_flags_inline_and_direct_items(self):
        data = fixture()
        self.assertEqual(self.read(data), {
            (508, 513): (MapItem(253),),
            (509, 513): (MapItem(253), MapItem(510, 253), MapItem(520)),
        })
        self.assertEqual(self.read(gzip.compress(b"\0" * 4 + data[4:]), 8),
                         {(509, 513): (MapItem(253),)})
        self.assertEqual(self.read(fixture(0), has_subtype=lambda item_id: item_id == 510), self.read(data))
        with self.assertRaisesRegex(ParseError, "unterminated"):
            self.read(data[:-1])

    def test_renders_position_patterns_first_frame_and_overlapping_stack(self):
        assets = FixtureAssets()
        colors = {index: bytes((index, 0, 0, 255)) for index in range(1, 9)}
        tiles = self.read(fixture())
        grounds = {point: 253 for point in tiles}
        renderer = Renderer(assets, lambda sprite_id: colors[sprite_id] * 1024, 8)

        ground_only = {point: stack[:1] for point, stack in tiles.items()}
        tiles_window = Rect(508, 513, 2, 1)
        ground = renderer.render(ground_only, grounds, tiles_window, 7)
        self.assertEqual(ground[:4], colors[1])
        self.assertEqual(ground[8 * 4:9 * 4], colors[2])

        pixels = renderer.render(tiles, grounds, tiles_window, 7)
        self.assertEqual(pixels[:4], colors[4])  # Left piece of wide sprite
        self.assertEqual(pixels[4 * 4:5 * 4], colors[5])  # Offset top item
        self.assertEqual(pixels[12 * 4:13 * 4], colors[3])  # Uncovered anchor
        self.assertEqual(renderer.render(tiles, grounds, Rect(508, 513, 1, 1), 7)[:4], colors[4])
        self.assertEqual(renderer.render(tiles, grounds, Rect(508, 512, 1, 1), 7)[:4], colors[8])

        assets.things[510].values["elevation"] = 4
        raised = renderer.render(tiles, grounds, tiles_window, 7)
        self.assertEqual(raised[3 * 4:4 * 4], colors[5])
        sheet = render_sheet(renderer, [tiles, tiles], [grounds, grounds],
                             [((508, 513), (508, 513))], (2, 1), (7, 7))
        self.assertEqual(sheet[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack_from(">II", sheet, 16), (38, 8))

    def test_learns_missing_companion_and_counts_straight_boundary(self):
        assets = FixtureAssets()
        assets.add_thing(510, [3, 4], width=2)
        assets.names.update({510: "ship", 520: "ship"})
        region = Rect(0, 0, 2, 3)
        grounds = {(x, y): (253 if x == 0 else 254) for y in range(3) for x in range(2)}
        source = {
            point: (MapItem(item_id), MapItem(520 if point[0] == 0 else 510))
            for point, item_id in grounds.items()
        }
        rules = learn_footprints(source, grounds, region, assets, 2)
        self.assertEqual(rules, {510: {"source_examples": 3, "required": [(-1, 0, 520)]}})
        generated = dict(source)
        generated[0, 0] = (MapItem(253),)
        del generated[0, 2]
        del grounds[0, 2]
        report = metrics(generated, grounds, region, assets, rules, 2)
        self.assertEqual(report["cells_without_ground"], 1)
        self.assertEqual(report["ground"]["earth"]["decorated_share"], 0.5)
        self.assertEqual(report["footprints"]["partial"], 2)
        self.assertEqual(report["straight_seams"]["long_edges"], 2)
        self.assertEqual(report["straight_seams"]["score"], 1)
        self.assertEqual(report["distinct_item_count"], 4)

    def test_footprint_ignores_borders_and_other_objects_beside_a_large_sprite(self):
        # A tall rim rock always stands below a border piece of the same name, and a wide
        # heap always beside a stone: neither neighbour is a piece of the anchor's object.
        assets = FixtureAssets()
        assets.add_thing(510, [3, 4], height=2)
        assets.add_thing(511, [3, 4, 7, 8], width=2, height=2)
        assets.names.update({510: "mountain", 520: "mountain", 511: "heap of sand", 521: "stone"})
        assets.borders.add(520)
        grounds = {(x, y): 253 for y in range(4) for x in range(4)}
        source = {point: (MapItem(253),) for point in grounds}
        for x in (0, 2):
            source[x, 0] += (MapItem(520),)
            source[x, 1] += (MapItem(510),)
            source[x, 2] += (MapItem(521),)
            source[x + 1, 3] += (MapItem(511),)
        self.assertEqual(learn_footprints(source, grounds, Rect(0, 0, 4, 4), assets, 2), {})


if __name__ == "__main__":
    unittest.main()
