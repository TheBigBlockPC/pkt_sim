#!/usr/bin/env python3
"""Validate editable device sources and build reproducible .ptdev ZIP archives."""

import argparse
import json
import math
import os
from pathlib import Path, PurePosixPath
import re
import struct
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[1]
ID = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*\Z")
VERSION = re.compile(r"[0-9]+\.[0-9]+\.[0-9]+\Z")


class DescriptorError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise DescriptorError(message)


def object_value(value, label):
    require(isinstance(value, dict), f"{label}: expected an object")
    return value


def text_value(value, label):
    require(isinstance(value, str) and bool(value.strip()), f"{label}: expected nonempty text")
    return value


def number(value, label, low=0, high=float("inf")):
    require(type(value) in (int, float) and math.isfinite(value) and low <= value <= high,
            f"{label}: expected a finite number in [{low}, {high}]")


def unique_keys(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, f"duplicate JSON key: {key}")
        result[key] = value
    return result


def safe_path(name):
    text_value(name, "path")
    require(not any(c in name for c in "\\:\x00") and not any(ord(c) < 32 for c in name),
            f"unsafe path: {name!r}")
    path = PurePosixPath(name)
    require(not path.is_absolute() and all(p not in ("", ".", "..") for p in name.split("/")),
            f"unsafe path: {name!r}")
    return name


def read_descriptor(directory):
    """Return validated archive members as bytes; never execute bundled Lua."""
    require(directory.is_dir() and not directory.is_symlink(), f"not a source directory: {directory}")
    files = {}
    folded = set()
    for path in sorted(directory.rglob("*")):
        require(not path.is_symlink(), f"symlinks are unsupported: {path}")
        name = safe_path(path.relative_to(directory).as_posix())
        require(not any(p.startswith(".") for p in PurePosixPath(name).parts), f"hidden source path: {name}")
        require(name.casefold() not in folded, f"case-insensitive path collision: {name}")
        folded.add(name.casefold())
        if path.is_dir():
            continue
        require(path.is_file(), f"not a regular file: {path}")
        require(path.stat().st_size <= 16 * 1024 * 1024, f"source file exceeds 16 MiB: {name}")
        require(path.suffix in (".json", ".lua", ".svg", ".webp", ".png", ".md", ".glb", ".obj", ".ply", ".mtl", ".jpg", ".jpeg"),
                f"unsupported source file: {name}")
        files[name] = path.read_bytes()
        if path.suffix in (".json", ".lua"):
            require(len(files[name]) <= 1024 * 1024, f"source exceeds 1 MiB: {name}")

    def reference(name, suffix=None):
        safe_path(name)
        require(name in files, f"missing referenced file: {name}")
        require(suffix is None or name.endswith(suffix), f"{name}: expected {suffix}")
        return name

    documents = {}
    def json_value(value, depth=0):
        require(depth <= 32, "JSON nesting limit")
        if isinstance(value, float):
            require(math.isfinite(value), "nonfinite JSON number")
        if isinstance(value, dict):
            for child in value.values():
                json_value(child, depth + 1)
        elif isinstance(value, list):
            for child in value:
                json_value(child, depth + 1)

    for name, data in files.items():
        if name.endswith(".json"):
            try:
                documents[name] = object_value(json.loads(data.decode("utf-8"), object_pairs_hook=unique_keys,
                    parse_constant=lambda value: (_ for _ in ()).throw(DescriptorError(f"invalid JSON number: {value}"))), name)
                json_value(documents[name])
            except (UnicodeError, json.JSONDecodeError) as error:
                raise DescriptorError(f"{name}: {error}") from error

    def document(name):
        reference(name, ".json")
        return documents[name]

    manifest = document("manifest.json")
    require(manifest.get("format") == "ptdev" and type(manifest.get("format_version")) is int
            and manifest["format_version"] == 1, "manifest.json: unsupported format/version")
    identifier = text_value(manifest.get("id"), "manifest.id")
    require(ID.fullmatch(identifier) is not None and identifier == directory.name,
            "manifest.id must be a lowercase slug matching the source directory")
    require(VERSION.fullmatch(text_value(manifest.get("version"), "manifest.version")) is not None,
            "manifest.version must have major.minor.patch form")
    require(manifest.get("device") == "device.json" and manifest.get("hardware") == "hardware.json",
            "manifest must reference device.json and hardware.json")
    device, hardware = document("device.json"), document("hardware.json")
    require(device.get("id") == identifier, "device.id must match manifest.id")
    for field in ("manufacturer", "model", "description"):
        text_value(device.get(field), f"device.{field}")
    require(device.get("kind") in ("switch", "router", "modem"), "unsupported device.kind")
    assets = object_value(device.get("assets"), "device.assets")
    reference(assets.get("icon"))
    scripts = object_value(device.get("scripts"), "device.scripts")
    for key in ("startup", "cli"):
        reference(scripts.get(key), ".lua")
    ui = object_value(device.get("ui"), "device.ui")
    reference(ui.get("interactions"), ".lua")
    layout = document(ui.get("layout"))
    sources = device.get("sources")
    require(isinstance(sources, list) and bool(sources), "device.sources: expected manufacturer references")
    for source in sources:
        object_value(source, "source")
        text_value(source.get("title"), "source.title")
        require(text_value(source.get("url"), "source.url").startswith("https://"), "source.url must use HTTPS")
        text_value(source.get("sections"), "source.sections")

    physical = object_value(hardware.get("physical"), "hardware.physical")
    require(physical.get("mount") in ("rack", "desktop"), "physical.mount must be rack or desktop")
    dimensions = object_value(physical.get("dimensions_mm"), "physical.dimensions_mm")
    for axis in ("width", "height", "depth"):
        number(dimensions.get(axis), f"dimensions_mm.{axis}", low=0.001, high=10000)
    rack_units = physical.get("rack_units")
    require(type(rack_units) is int and 0 <= rack_units <= 42, "physical.rack_units must be an integer from 0 to 42")
    require((physical["mount"] == "rack") == (rack_units > 0), "rack mount and rack_units disagree")
    if "model" in physical:
        model = reference(physical["model"])
        require(PurePosixPath(model).suffix in (".glb", ".obj", ".ply"), "physical.model must reference GLB, OBJ or PLY")
        def dependency(source, relative):
            safe_path(relative)
            require("%" not in relative, "encoded model paths are unsupported")
            return reference((PurePosixPath(source).parent / relative).as_posix())

        if model.endswith(".obj"):
            try:
                for line in files[model].decode("utf-8").splitlines():
                    fields = line.split("#", 1)[0].split()
                    if fields and fields[0] == "mtllib":
                        for library in fields[1:]:
                            member = dependency(model, library)
                            for entry in files[member].decode("utf-8").splitlines():
                                tokens = entry.split("#", 1)[0].split(None, 1)
                                if tokens and tokens[0] == "map_Kd" and len(tokens) == 2:
                                    require(not tokens[1].startswith("-"), "MTL map options are unsupported")
                                    dependency(member, tokens[1].strip())
            except UnicodeError as error:
                raise DescriptorError("OBJ/MTL must be UTF-8 text") from error
        elif model.endswith(".ply"):
            data = files[model]
            header = []
            offset = 0
            while offset < len(data):
                end = data.find(b"\n", offset)
                require(end >= 0 and end < 1024 * 1024, "truncated or oversized PLY header")
                line = data[offset:end]
                offset = end + 1
                header.append(line.rstrip(b"\r"))
                if header[-1] == b"end_header":
                    break
            require(header and header[0] == b"ply" and header[-1] == b"end_header", "invalid PLY header")
            require(len(header) > 1 and header[1] in (b"format ascii 1.0", b"format binary_little_endian 1.0",
                                                    b"format binary_big_endian 1.0"), "invalid PLY format")
            for line in header:
                tokens = line.split(None, 2)
                if tokens[:2] == [b"comment", b"TextureFile"]:
                    require(len(tokens) == 3, "missing PLY texture filename")
                    try:
                        dependency(model, tokens[2].decode("utf-8").strip())
                    except UnicodeError as error:
                        raise DescriptorError("PLY texture paths must be UTF-8") from error
        else:
            data = files[model]
            require(len(data) >= 20, "truncated GLB")
            magic, version, length, json_length, json_type = struct.unpack_from("<5I", data)
            require(magic == 0x46546C67 and version == 2 and length == len(data)
                    and json_type == 0x4E4F534A and json_length <= len(data) - 20,
                    "invalid GLB header or JSON chunk")
            try:
                gltf = json.loads(data[20:20 + json_length].decode("utf-8"), object_pairs_hook=unique_keys)
                object_value(gltf, "GLB JSON")
                json_value(gltf)
                require(isinstance(gltf.get("images", []), list), "GLB images must be an array")
                for image in gltf.get("images", []):
                    object_value(image, "GLB image")
                    if "uri" in image:
                        dependency(model, image["uri"])
            except (UnicodeError, json.JSONDecodeError) as error:
                raise DescriptorError(f"invalid GLB JSON: {error}") from error
    panels = object_value(physical.get("panels"), "physical.panels")
    require("front" in panels and "rear" in panels, "front and rear panels are required")
    for panel, asset in panels.items():
        require(panel in ("front", "rear", "left", "right", "top", "bottom"), f"unknown panel: {panel}")
        reference(asset)
    text_value(physical.get("geometry_notes"), "physical.geometry_notes")
    object_value(hardware.get("specifications"), "hardware.specifications")
    ports = hardware.get("ports")
    require(isinstance(ports, list) and 0 < len(ports) < 1000, "hardware.ports must contain 1 to 999 ports")
    port_ids = set()
    for port in ports:
        object_value(port, "port")
        port_id = text_value(port.get("id"), "port.id")
        require(port_id not in port_ids, f"duplicate port id: {port_id}")
        port_ids.add(port_id)
        require(port.get("medium") in ("ethernet", "fiber", "coax", "wifi", "serial", "usb"), f"{port_id}: unknown medium")
        text_value(port.get("connector"), f"{port_id}.connector")
        require(port.get("role") in ("lan", "wan", "uplink", "routed", "console", "auxiliary"), f"{port_id}: unknown role")
        capabilities = object_value(port.get("capabilities"), f"{port_id}.capabilities")
        if port["medium"] in ("ethernet", "fiber"):
            speeds = capabilities.get("speeds_mbps")
            require(isinstance(speeds, list) and bool(speeds), f"{port_id}: missing speeds_mbps")
            for speed in speeds:
                number(speed, f"{port_id}.speeds_mbps", low=0.001)
        position = object_value(port.get("position"), f"{port_id}.position")
        require(position.get("panel") in panels, f"{port_id}: unknown panel")
        for axis in ("u", "v"):
            number(position.get(axis), f"{port_id}.position.{axis}", high=1)

    views = layout.get("views")
    require(isinstance(views, list) and bool(views), "layout.views must be a nonempty array")
    shown_ports = []
    actions = layout.get("actions")
    require(isinstance(actions, list) and bool(actions) and all(isinstance(a, str) and a for a in actions), "layout.actions must be nonempty IDs")
    require(len(set(actions)) == len(actions), "duplicate action ID")

    def interaction(value):
        object_value(value, "interaction")
        require(value.get("action") in actions, "undeclared UI action")
        text_value(value.get("description"), "interaction.description")
        require(value.get("enabled_when", "always") in ("always", "powered"), "unknown enable condition")

    for view in views:
        object_value(view, "view")
        text_value(view.get("label"), "view.label")
        require(view.get("panel") in panels, "view references an unknown panel")
        reference(view.get("background"))
        view_ports = view.get("ports")
        require(isinstance(view_ports, list) and all(isinstance(p, str) for p in view_ports), "view.ports must be an array of IDs")
        require(all(p in port_ids for p in view_ports), "view references an unknown port")
        require(all(next(p for p in ports if p["id"] == pid)["position"]["panel"] == view["panel"]
                    for pid in view_ports), "view port is on a different panel")
        shown_ports.extend(view_ports)
        if "port_interaction" in view:
            interaction(view["port_interaction"])
    require(len(shown_ports) == len(port_ids) and set(shown_ports) == port_ids, "layout must show each port exactly once")
    controls = layout.get("controls")
    require(isinstance(controls, list) and len(controls) <= 64, "layout.controls must be an array of at most 64 controls")
    control_ids = set()
    for control in controls:
        object_value(control, "control")
        identifier = text_value(control.get("id"), "control.id")
        require(identifier not in control_ids, "duplicate control ID")
        control_ids.add(identifier)
        text_value(control.get("label"), "control.label")
        text_value(control.get("description"), "control.description")
        kind = control.get("type")
        if kind == "button":
            interaction(control)
        elif kind == "terminal":
            require(control.get("handler") == "cli", "unknown terminal handler")
            text_value(control.get("placeholder"), "control.placeholder")
        elif kind == "indicator":
            require(text_value(control.get("bind"), "control.bind").startswith("/"), "binding must be a JSON pointer")
            for label in ("on_text", "off_text"):
                text_value(control.get(label), "control." + label)
        else:
            require(False, "unknown UI control type")
    require(len(files) <= 128 and sum(map(len, files.values())) <= 16 * 1024 * 1024, "device package exceeds limits")
    return files


def write_package(files, destination):
    """Write atomically with stable order, timestamp and permissions."""
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=destination.parent, suffix=".tmp", delete=False) as stream:
            temporary = Path(stream.name)
            with zipfile.ZipFile(stream, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
                for name, data in sorted(files.items()):
                    entry = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
                    entry.create_system = 3
                    entry.external_attr = 0o100644 << 16
                    entry.compress_type = zipfile.ZIP_DEFLATED
                    archive.writestr(entry, data, compresslevel=9)
        os.replace(temporary, destination)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("devices", nargs="*", help="source directory names (default: all)")
    parser.add_argument("--source", type=Path, default=ROOT / "devices", help="source catalog root")
    parser.add_argument("--output", type=Path, default=ROOT / "build/devices", help="archive output directory")
    parser.add_argument("--check", action="store_true", help="validate without writing packages")
    parser.add_argument("--prune", action="store_true", help="remove stale .ptdev outputs when packaging the whole catalog")
    args = parser.parse_args(argv)
    try:
        require(args.source.is_dir(), f"missing source root: {args.source}")
        names = args.devices or sorted(p.name for p in args.source.iterdir() if p.is_dir())
        require(bool(names), "no device sources found")
        require(len(names) == len(set(names)), "duplicate device selection")
        for name in names:
            require(ID.fullmatch(name) is not None, f"invalid device selection: {name!r}")
        # Validate the entire selection before creating any outputs.
        catalog = [(name, read_descriptor(args.source / name)) for name in names]
        output = args.output.resolve()
        source = args.source.resolve()
        require(args.check or not output.is_relative_to(source), "output must be outside the source catalog")
        require(not args.prune or not args.devices, "--prune requires the full catalog")
        for name, files in catalog:
            if args.check:
                print(f"OK {name} ({len(files)} files)")
            else:
                destination = output / f"{name}.ptdev"
                write_package(files, destination)
                print(destination)
        if args.prune and not args.check:
            for path in output.glob("*.ptdev"):
                if path.stem not in names:
                    path.unlink()
    except (DescriptorError, OSError, ValueError) as error:
        parser.exit(1, f"error: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
