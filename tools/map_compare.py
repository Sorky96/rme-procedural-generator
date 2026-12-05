#!/usr/bin/env python3
"""Compare two OTBM floors using DAT/SPR sprites and terrain metrics."""

import argparse
import json
import random
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path

from otbm import read_floor
from tibia_data import Context, OTB_GROUPS, OtbFile, ParseError, encode_png


TILE_PIXELS = 32
BACKGROUND = b"\x20\x20\x20\xff"
SHEET_GUTTER = 6
MAX_SHEET_PIXELS = 4_000_000
REPO = Path(__file__).resolve().parents[1]


@dataclass(frozen=True)
class Rect:
    x: int
    y: int
    width: int
    height: int

    def contains(self, point):
        x, y = point
        return self.x <= x < self.x + self.width and self.y <= y < self.y + self.height


class Assets:
    def __init__(self, otb, items_xml=None, brushes_xml=None, borders_xml=None):
        self.items = {item.server_id: item for item in OtbFile(otb).parse() if item.server_id}
        self.names = {}
        self.brushes = {}
        self.borders = set()
        self.things = {}
        if items_xml:
            for item in ET.parse(items_xml).getroot().findall("item"):
                name = item.get("name")
                if name and item.get("id"):
                    self.names[int(item.get("id"))] = name
                elif name and item.get("fromid") and item.get("toid"):
                    for item_id in range(int(item.get("fromid")), int(item.get("toid")) + 1):
                        self.names[item_id] = name
        if brushes_xml:
            for brush in ET.parse(brushes_xml).getroot().findall("brush"):
                if brush.get("type") == "ground" and brush.get("name"):
                    for item in brush.findall("item"):
                        self.brushes[int(item.attrib["id"])] = brush.attrib["name"]
        if borders_xml:
            self.borders = {int(item.attrib["item"]) for item in ET.parse(borders_xml).getroot().iter("borderitem")}

    def group(self, item_id):
        item = self.items.get(item_id)
        return OTB_GROUPS.get(item.group_raw) if item else None

    def has_subtype(self, item_id):
        item = self.items.get(item_id)
        if item is None:
            raise ParseError(f"unknown OTBM version 1 item {item_id}, cannot determine subtype size")
        return item.model_flags.get("stackable") or self.group(item_id) in ("splash", "fluid")

    def load_things(self, context, item_ids):
        dat = context.load_dat()
        max_id = dat.header()["items"]
        keys = {
            ("item", item.client_id)
            for item_id in item_ids
            if (item := self.items.get(item_id)) and 100 <= (item.client_id or 0) <= max_id
        }
        things = context.collect_dat_things(keys)
        self.things = {
            item_id: things["item", item.client_id]
            for item_id in item_ids
            if (item := self.items.get(item_id)) and ("item", item.client_id) in things
        }

    def ground_id(self, stack):
        for item in stack:
            thing = self.things.get(item.id)
            if self.group(item.id) == "ground" or (thing and thing.flags["isGround"]):
                return item.id
        return None

    def item_name(self, item_id):
        thing = self.things.get(item_id)
        item = self.items.get(item_id)
        return (
            self.names.get(item_id) or (item and item.attributes.get("name"))
            or (thing and thing.market_name) or f"item {item_id}"
        )

    def ground_name(self, item_id):
        return self.brushes.get(item_id) or self.item_name(item_id)

    def is_border(self, item_id):
        thing = self.things.get(item_id)
        return item_id in self.borders or bool(thing and thing.flags["isGroundBorder"])


def floor_bounds(tiles):
    if not tiles:
        raise ValueError("the requested floor has no tiles; supply an explicit region to inspect it")
    xs, ys = zip(*tiles)
    return Rect(min(xs), min(ys), max(xs) - min(xs) + 1, max(ys) - min(ys) + 1)


def choose_windows(points, region, size, count, rng):
    width, height = size
    origins = {
        (
            max(region.x, min(x - width // 2, region.x + region.width - width)),
            max(region.y, min(y - height // 2, region.y + region.height - height)),
        )
        for x, y in points if region.contains((x, y))
    }
    if not origins:
        origins.add((region.x, region.y))
    origins = sorted(origins)
    chosen = rng.sample(origins, min(count, len(origins)))
    # A small map may have fewer distinct origins than the other map.
    chosen.extend(rng.choices(origins, k=count - len(chosen)))
    return chosen


def _pattern(group, thing, group_name, subtype, position):
    px, py, pz = (group[f"pattern{axis}"] for axis in "XYZ")
    x, y, z = (coord % span for coord, span in zip(position, (px, py, pz)))
    if group_name in ("fluid", "splash"):
        x, y = subtype % px, subtype // px % py
    elif thing.flags["hangable"]:
        x = 0
    elif thing.flags["stackable"]:
        variant = sum(subtype >= threshold for threshold in (2, 3, 4, 5, 10, 25, 50))
        x, y = variant % px, variant // px % py
    return x + px * (y + py * z)


def _blit(canvas, width, height, pixels, sprite_size, left, top):
    start = max(0, -left)
    stop = min(sprite_size, width - left)
    if start >= stop:
        return
    for y in range(max(0, -top), min(sprite_size, height - top)):
        src = (y * sprite_size + start) * 4
        dst = ((top + y) * width + left + start) * 4
        for _ in range(start, stop):
            alpha = pixels[src + 3]
            if alpha == 255:
                canvas[dst:dst + 4] = pixels[src:src + 4]
            elif alpha:
                for channel in range(3):
                    canvas[dst + channel] = (
                        pixels[src + channel] * alpha + canvas[dst + channel] * (255 - alpha) + 127
                    ) // 255
            src += 4
            dst += 4


class Renderer:
    def __init__(self, assets, sprite_pixels, pixels_per_tile):
        self.assets = assets
        self.size = pixels_per_tile
        self.sprite_pixels = lru_cache(maxsize=2048)(sprite_pixels)

    @lru_cache(maxsize=2048)
    def scaled_sprite(self, sprite_id, phase_x, phase_y):
        pixels = self.sprite_pixels(sprite_id)
        if pixels is None:
            return None
        step = TILE_PIXELS // self.size
        rgba = bytearray()
        for y in range(phase_y, TILE_PIXELS, step):
            for x in range(phase_x, TILE_PIXELS, step):
                src = (y * TILE_PIXELS + x) * 4
                rgba.extend(pixels[src:src + 4])
        return rgba

    def padding(self, tiles):
        left = top = right = bottom = max_elevation = 0
        for thing in self.assets.things.values():
            group = thing.frame_groups[0]
            x, y = thing.values["offsetX"], thing.values["offsetY"]
            left = max(left, -x)
            top = max(top, -y)
            right = max(right, x + (group["width"] - 1) * TILE_PIXELS)
            bottom = max(bottom, y + (group["height"] - 1) * TILE_PIXELS)
            max_elevation = max(max_elevation, thing.values["elevation"])
        stack_size = max(map(len, tiles.values()), default=0)
        elevation = max(0, stack_size - 1) * max_elevation
        return tuple((pixels + TILE_PIXELS - 1) // TILE_PIXELS
                     for pixels in (left, top, right + elevation, bottom + elevation))

    def render(self, tiles, grounds, window, floor, padding=None):
        width, height = window.width * self.size, window.height * self.size
        canvas = bytearray(BACKGROUND * (width * height))
        step = TILE_PIXELS // self.size
        # Anchors outside the crop can project into it via offsets and elevation.
        left, top, right, bottom = padding if padding is not None else self.padding(tiles)
        nearby = Rect(window.x - left, window.y - top,
                      window.width + left + right, window.height + top + bottom)
        if nearby.width * nearby.height <= len(tiles):
            points = ((x, y) for y in range(nearby.y, nearby.y + nearby.height)
                      for x in range(nearby.x, nearby.x + nearby.width) if (x, y) in tiles)
        else:
            points = (point for point in tiles if nearby.contains(point))
        for x, y in sorted(points, key=lambda point: (sum(point), point[1])):
            stack = tiles[x, y]
            ground = grounds.get((x, y))
            draw_order = sorted(stack, key=lambda item: item.id != ground)
            elevation = 0
            for item in draw_order:
                thing = self.assets.things.get(item.id)
                if thing is None:
                    continue
                group = thing.frame_groups[0]
                base_x = (x - window.x) * TILE_PIXELS - elevation - thing.values["offsetX"]
                base_y = (y - window.y) * TILE_PIXELS - elevation - thing.values["offsetY"]
                elevation += thing.values["elevation"]
                w, h = group["width"], group["height"]
                if (base_x + TILE_PIXELS <= 0 or base_y + TILE_PIXELS <= 0
                        or base_x - (w - 1) * TILE_PIXELS >= window.width * TILE_PIXELS
                        or base_y - (h - 1) * TILE_PIXELS >= window.height * TILE_PIXELS):
                    continue
                pattern = _pattern(group, thing, self.assets.group(item.id), item.subtype, (x, y, floor))
                for layer in range(group["layers"]):
                    start = (pattern * group["layers"] + layer) * w * h
                    for row in range(h):
                        for col in range(w):
                            sprite = group["spriteIds"][start + row * w + col]
                            if not sprite:
                                continue
                            left = base_x - col * TILE_PIXELS
                            top = base_y - row * TILE_PIXELS
                            pixels = self.scaled_sprite(sprite, -left % step, -top % step)
                            if pixels is not None:
                                _blit(canvas, width, height, pixels, self.size, -(-left // step), -(-top // step))
        return canvas


def render_sheet(renderer, maps, ground_maps, windows, size, floors):
    width, height = (side * renderer.size for side in size)
    sheet_width = 2 * width + SHEET_GUTTER
    sheet_height = len(windows) * (height + SHEET_GUTTER) - SHEET_GUTTER
    sheet = bytearray(BACKGROUND * (sheet_width * sheet_height))
    padding = [renderer.padding(tiles) for tiles in maps]
    for row, pair in enumerate(windows):
        for col, origin in enumerate(pair):
            pixels = renderer.render(maps[col], ground_maps[col], Rect(*origin, *size), floors[col], padding[col])
            left = col * (width + SHEET_GUTTER)
            top = row * (height + SHEET_GUTTER)
            for y in range(height):
                start = ((top + y) * sheet_width + left) * 4
                sheet[start:start + width * 4] = pixels[y * width * 4:(y + 1) * width * 4]
    return encode_png(sheet_width, sheet_height, sheet)


def _footprints(tiles, grounds, region, assets, anchor_ids=None):
    """Yield anchor ID, position, and observed (dx, dy, companion ID) tuples."""
    for (x, y), stack in tiles.items():
        if not region.contains((x, y)):
            continue
        for item_id in {item.id for item in stack} - {grounds.get((x, y))}:
            if anchor_ids is not None and item_id not in anchor_ids:
                continue
            thing = assets.things.get(item_id)
            if thing is None:
                continue
            group = thing.frame_groups[0]
            width, height = group["width"], group["height"]
            if width == height == 1 or not region.contains((x - width + 1, y - height + 1)):
                continue
            companions = set()
            for dy in range(1 - height, 1):
                for dx in range(1 - width, 1):
                    if dx == dy == 0:
                        continue
                    point = (x + dx, y + dy)
                    ground_id = grounds.get(point)
                    companions.update((dx, dy, item.id) for item in tiles.get(point, ()) if item.id != ground_id)
            yield item_id, (x, y), companions


def _object_part(assets, anchor_id, companion_id):
    """A piece of the anchor's object shares its name; borders and other objects are only neighbours."""
    return not assets.is_border(companion_id) and assets.item_name(companion_id) == assets.item_name(anchor_id)


def learn_footprints(tiles, grounds, region, assets, min_examples):
    common = {}
    support = Counter()
    for item_id, _, companions in _footprints(tiles, grounds, region, assets):
        support[item_id] += 1
        if item_id in common:
            common[item_id].intersection_update(companions)
        else:
            common[item_id] = companions
    parts = {
        item_id: sorted(companion for companion in companions if _object_part(assets, item_id, companion[2]))
        for item_id, companions in common.items()
    }
    return {
        item_id: {"source_examples": support[item_id], "required": required}
        for item_id, required in sorted(parts.items())
        if required and support[item_id] >= min_examples
    }


def footprint_metrics(tiles, grounds, region, assets, rules):
    counts = {
        item_id: {"item": assets.item_name(item_id), **rule, "checked": 0, "partial": 0, "examples": []}
        for item_id, rule in rules.items()
    }
    for item_id, point, companions in _footprints(tiles, grounds, region, assets, rules):
        result = counts[item_id]
        result["checked"] += 1
        missing = sorted(set(result["required"]) - companions)
        if missing:
            result["partial"] += 1
            if len(result["examples"]) < 5:
                result["examples"].append({"anchor": point, "missing": missing})
    checked = sum(result["checked"] for result in counts.values())
    partial = sum(result["partial"] for result in counts.values())
    return {"checked": checked, "partial": partial, "share": _ratio(partial, checked), "by_item_id": counts}


def terrain_edges(ground_names, region, seam_length):
    adjacency = Counter()
    lines = defaultdict(list)
    for (x, y), first in ground_names.items():
        if not region.contains((x, y)):
            continue
        for orientation, point, line, along in (
            ("vertical", (x + 1, y), x, y),
            ("horizontal", (x, y + 1), y, x),
        ):
            second = ground_names.get(point)
            if second is None or not region.contains(point):
                continue
            adjacency[tuple(sorted((first, second)))] += 1
            if first != second:
                lines[orientation, line, first, second].append(along)

    runs = Counter()
    for offsets in lines.values():
        previous = None
        length = 0
        for offset in sorted(offsets):
            if previous is not None and offset != previous + 1:
                runs[length] += 1
                length = 0
            length += 1
            previous = offset
        runs[length] += 1
    boundary_edges = sum(length * count for length, count in runs.items())
    long_edges = sum(length * count for length, count in runs.items() if length >= seam_length)
    pairs = sum(adjacency.values())
    return (
        [{"grounds": pair, "edges": count, "share": _ratio(count, pairs)}
         for pair, count in sorted(adjacency.items())],
        {
            "minimum_run": seam_length, "boundary_edges": boundary_edges, "long_edges": long_edges,
            "score": _ratio(long_edges, boundary_edges), "longest_run": max(runs, default=0),
        },
    )


def _ratio(count, total):
    return count / total if total else None


def shore_metrics(ground_names, region, water_names, seam_length):
    water_mask = {point: name in water_names for point, name in ground_names.items() if region.contains(point)}
    _, runs = terrain_edges(water_mask, region, seam_length)
    water = {point for point, wet in water_mask.items() if wet}
    water_cells = len(water)

    def adjacent(point):
        x, y = point
        return (x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)

    spurs = notches = 0
    for point, wet in water_mask.items():
        neighbours = [water_mask.get(other) for other in adjacent(point)]
        if None not in neighbours and neighbours.count(wet) <= 1:
            spurs += wet
            notches += not wet
    small_pools = 0
    while water:
        component = [water.pop()]
        enclosed = True
        for point in component:
            for other in adjacent(point):
                if other in water:
                    water.remove(other)
                    component.append(other)
                enclosed &= other in water_mask
        small_pools += enclosed and len(component) <= 4
    edges = runs["boundary_edges"]
    return {
        "water_cells": water_cells, "edges": edges, "edges_per_water_cell": _ratio(edges, water_cells),
        "spurs": spurs, "notches": notches, "tips_per_100_edges": _ratio(100 * (spurs + notches), edges),
        "small_enclosed_pools": small_pools, "straight_runs": runs,
    }


def metrics(tiles, grounds, region, assets, rules, seam_length, water_names=()):
    ground_counts, decorated = Counter(), Counter()
    ground_ids = defaultdict(Counter)
    item_ids, decor_ids = set(), set()
    names = {item_id: assets.ground_name(item_id) for item_id in set(grounds.values())}
    ground_names = {point: names[item_id] for point, item_id in grounds.items() if region.contains(point)}
    occupied = 0
    for point, stack in tiles.items():
        if not region.contains(point):
            continue
        occupied += 1
        ids = {item.id for item in stack}
        item_ids.update(ids)
        ground_id = grounds.get(point)
        decor = ids - {ground_id}
        decor_ids.update(decor)
        if ground_id is not None:
            name = ground_names[point]
            ground_counts[name] += 1
            ground_ids[name][ground_id] += 1
            decorated[name] += bool(decor)
    grounded = sum(ground_counts.values())
    cells = region.width * region.height
    adjacency, seams = terrain_edges(ground_names, region, seam_length)
    result = {
        "region": vars(region), "cells": cells, "tiles_present": occupied,
        "cells_without_ground": cells - grounded, "present_tiles_without_ground": occupied - grounded,
        "ground": {
            name: {
                "count": count, "share": _ratio(count, grounded), "decorated": decorated[name],
                "decorated_share": _ratio(decorated[name], count),
                "items": {
                    item_id: {"name": assets.item_name(item_id), "count": variants, "share": _ratio(variants, grounded)}
                    for item_id, variants in sorted(ground_ids[name].items())
                },
            }
            for name, count in sorted(ground_counts.items(), key=lambda entry: (-entry[1], entry[0]))
        },
        "distinct_item_count": len(item_ids), "distinct_decoration_count": len(decor_ids),
        "unresolved_sprite_ids": sorted(item_ids - assets.things.keys()),
        "adjacency": adjacency, "straight_seams": seams,
        "footprints": footprint_metrics(tiles, grounds, region, assets, rules),
    }
    if water_names:
        result["shore"] = shore_metrics(ground_names, region, water_names, seam_length)
    return result


def _percent(share):
    return "n/a" if share is None else f"{share:.2%}"


def text_report(report):
    lines = [f"Client assets {report['asset_version']}", *report["warnings"], ""]
    for label in ("source", "generated"):
        data = report[label]
        region = data["region"]
        lines += [
            f"{label.title()} {data['path']} at z={data['floor']}",
            f"  Region {region['x']},{region['y']}  {region['width']} x {region['height']}",
            f"  Cells without ground {data['cells_without_ground']}/{data['cells']} "
            f"({data['present_tiles_without_ground']} on stored tiles)",
            f"  Distinct item IDs {data['distinct_item_count']} "
            f"({data['distinct_decoration_count']} non-ground)",
            "  Ground share among grounded cells, then decorated share for each ground",
        ]
        for name, value in data["ground"].items():
            lines.append(f"    {name}  {value['count']} ({_percent(value['share'])}), "
                         f"{value['decorated']} decorated ({_percent(value['decorated_share'])})")
            variants = ", ".join(
                f"{item_id} {item['name']} {item['count']} ({_percent(item['share'])})"
                for item_id, item in value["items"].items()
            )
            lines.append(f"      Items {variants}")
        lines.append("  Ground adjacency (unordered pairs)")
        for row in sorted(data["adjacency"], key=lambda row: -row["edges"]):
            lines.append(f"    {' / '.join(row['grounds'])}  {row['edges']} ({_percent(row['share'])})")
        seams = data["straight_seams"]
        lines.append(f"  Straight seams  {_percent(seams['score'])} ({seams['long_edges']}/{seams['boundary_edges']} "
                     f"edges in runs of {seams['minimum_run']} or more, longest {seams['longest_run']})")
        if "shore" in data:
            shore = data["shore"]
            lines.append(f"  Shore  {shore['edges']} edges / {shore['water_cells']} water cells "
                         f"({_percent(shore['edges_per_water_cell'])}), {shore['spurs']} water tips, "
                         f"{shore['notches']} land tips, {shore['small_enclosed_pools']} small pools")
            runs = shore["straight_runs"]
            lines.append(f"  Straight shore  {_percent(runs['score'])} of edges in runs of "
                         f"{runs['minimum_run']} or more (longest {runs['longest_run']})")
        footprints = data["footprints"]
        lines.append(f"  Partial footprints  {footprints['partial']}/{footprints['checked']} "
                     f"({_percent(footprints['share'])}, {len(footprints['by_item_id'])} source rules)")
        for item_id, value in footprints["by_item_id"].items():
            lines.append(f"    {item_id} {value['item']}  {value['partial']}/{value['checked']} partial, "
                         f"{value['source_examples']} source anchors")
        if data["unresolved_sprite_ids"]:
            lines.append("  Item IDs without DAT sprites  " + ", ".join(map(str, data["unresolved_sprite_ids"])))
        lines.append("")
    delta = report["straight_seam_delta"]
    lines.append("Straight seam score change  " + ("n/a" if delta is None else f"{delta * 100:+.2f} percentage points"))
    lines.append("Sheet rows (source origin on left, generated origin on right)")
    for row, (source, generated) in enumerate(report["windows"], start=1):
        lines.append(f"  {row}  {source[0]},{source[1]} | {generated[0]},{generated[1]}")
    return "\n".join(lines) + "\n"


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("generated", type=Path)
    parser.add_argument("--dat", type=Path, required=True)
    parser.add_argument("--spr", type=Path, required=True)
    parser.add_argument("--otb", type=Path, default=REPO / "data/1098/items.otb")
    parser.add_argument("--items-xml", type=Path, help="Defaults to items/items.xml next to the OTB if present")
    parser.add_argument("--brushes-xml", type=Path, help="Defaults to brushes/brushes.xml next to the OTB if present")
    parser.add_argument("--borders-xml", type=Path, help="Defaults to borders/borders.xml next to the OTB if present")
    parser.add_argument("--force-version", help="Override DAT/SPR version detection, e.g. 10.98")
    parser.add_argument("--floor", type=int, choices=range(16), default=7)
    parser.add_argument("--generated-floor", type=int, choices=range(16), help="Defaults to --floor")
    for label in ("source", "generated"):
        parser.add_argument(f"--{label}-region", type=int, nargs=4, metavar=("X", "Y", "WIDTH", "HEIGHT"))
    parser.add_argument("--window-size", type=int, nargs=2, metavar=("WIDTH", "HEIGHT"), default=(24, 18))
    parser.add_argument("--window-pair", type=int, nargs=4, action="append",
                        metavar=("SOURCE_X", "SOURCE_Y", "GENERATED_X", "GENERATED_Y"),
                        help="Use explicit window origins. Repeat for more rows.")
    parser.add_argument("--windows", type=int, default=4, help="Number of randomly sampled window pairs")
    parser.add_argument("--seed", type=int, default=1729, help="Window sampling seed")
    parser.add_argument("--tile-pixels", type=int, default=16, choices=(4, 8, 16, 32))
    parser.add_argument("--seam-length", type=int, default=8)
    parser.add_argument("--water-ground", action="append", default=[], metavar="NAME",
                        help="Ground name to include in the shore mask. Repeat for multiple water grounds.")
    parser.add_argument("--footprint-min-examples", type=int, default=2)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.set_defaults(extended=None, improved_animations=None, frame_groups=None, transparency=None)
    return parser


def compare(args):
    items_xml = args.items_xml or args.otb.parent / "items/items.xml"
    brushes_xml = args.brushes_xml or args.otb.parent / "brushes/brushes.xml"
    borders_xml = args.borders_xml or args.otb.parent / "borders/borders.xml"
    paths = (args.source, args.generated)
    outputs = [args.out_dir / name for name in ("sheet.png", "metrics.json", "metrics.txt")]
    inputs = [*paths, args.dat, args.spr, args.otb, items_xml, brushes_xml, borders_xml]
    for path in outputs:
        if any(path.resolve() == source.resolve() or
               (path.exists() and source.exists() and path.samefile(source)) for source in inputs):
            raise ValueError("an output path would overwrite an input file")
    assets = Assets(args.otb, items_xml if args.items_xml or items_xml.is_file() else None,
                    brushes_xml if args.brushes_xml or brushes_xml.is_file() else None,
                    borders_xml if args.borders_xml or borders_xml.is_file() else None)
    floors = (args.floor, args.floor if args.generated_floor is None else args.generated_floor)
    maps = [read_floor(path, floor, assets.has_subtype) for path, floor in zip(paths, floors)]
    regions = [
        Rect(*value) if value else floor_bounds(tiles)
        for value, tiles in zip((args.source_region, args.generated_region), maps)
    ]

    context = Context(args)
    try:
        assets.load_things(context, {item.id for tiles in maps for stack in tiles.values() for item in stack})
        grounds = [
            {point: ground_id for point, stack in tiles.items() if (ground_id := assets.ground_id(stack)) is not None}
            for tiles in maps
        ]
        rules = learn_footprints(maps[0], grounds[0], regions[0], assets, args.footprint_min_examples)
        report = {
            "asset_version": context.version_label, "warnings": context.warnings,
            "assets": {"dat": str(args.dat), "spr": str(args.spr), "otb": str(args.otb)},
        }
        water_names = frozenset(args.water_ground)
        for label, tiles, ground_map, region, path, floor in zip(
                ("source", "generated"), maps, grounds, regions, paths, floors):
            report[label] = metrics(tiles, ground_map, region, assets, rules, args.seam_length, water_names)
            report[label].update(path=str(path), floor=floor)
        source_score, generated_score = (
            report[label]["straight_seams"]["score"] for label in ("source", "generated")
        )
        report["straight_seam_delta"] = (
            generated_score - source_score if source_score is not None and generated_score is not None else None
        )
        if args.window_pair:
            windows = [(pair[:2], pair[2:]) for pair in args.window_pair]
        else:
            rng = random.Random(args.seed)
            windows = list(zip(*(
                choose_windows(ground_map or tiles, region, args.window_size, args.windows, rng)
                for ground_map, tiles, region in zip(grounds, maps, regions)
            )))
        report.update(windows=windows, window_size=args.window_size, tile_pixels=args.tile_pixels, seed=args.seed)
        spr = context.load_spr()
        transparent = context.resolve_transparency()

        def sprite_pixels(sprite_id):
            compressed = spr.read_compressed(sprite_id)
            return spr.decode(compressed[0], transparent)[0] if compressed else None

        image = render_sheet(Renderer(assets, sprite_pixels, args.tile_pixels), maps, grounds, windows,
                             args.window_size, floors)
    finally:
        if context.spr is not None:
            context.spr.close()

    args.out_dir.mkdir(parents=True, exist_ok=True)
    outputs[0].write_bytes(image)
    outputs[1].write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    summary = text_report(report)
    outputs[2].write_text(summary, encoding="utf-8")
    print(summary, end="")
    print("Wrote " + ", ".join(map(str, outputs)))


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    if min(*args.window_size, args.windows, args.seam_length, args.footprint_min_examples) < 1:
        parser.error("window dimensions and metric thresholds must be positive")
    width, height = (side * args.tile_pixels for side in args.window_size)
    count = len(args.window_pair) if args.window_pair else args.windows
    if (2 * width + SHEET_GUTTER) * (count * (height + SHEET_GUTTER) - SHEET_GUTTER) > MAX_SHEET_PIXELS:
        parser.error("sheet exceeds 4 million pixels; reduce window size, count or scale")
    for region in (args.source_region, args.generated_region):
        if region and (min(region[:2]) < 0 or min(region[2:]) < 1
                       or any(origin + size > 65536 for origin, size in zip(region[:2], region[2:]))):
            parser.error("regions must have positive dimensions and fit within OTBM coordinates")
    try:
        compare(args)
    except (OSError, EOFError, ParseError, ValueError, ET.ParseError) as error:
        parser.exit(1, f"map_compare: {error}\n")


if __name__ == "__main__":
    main()
