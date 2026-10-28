"""Command line entry point; inspection works without a graphical display."""

import argparse
import json
import os
from pathlib import Path
import sys

from .parser import DecodeError, load


def main():
    parser = argparse.ArgumentParser(description="Explore saved Packet Tracer networks in Pygame.")
    parser.add_argument("file", nargs="?", help="PKT, PKA or plain XML document")
    parser.add_argument("--inspect", action="store_true", help="Print document inventory as JSON and exit without opening a window")
    parser.add_argument("--frames", type=int, help="Exit after N frames (useful for smoke tests)")
    parser.add_argument("--screenshot", type=Path, help="Save the last frame as PNG; implies --frames 3")
    args = parser.parse_args()
    if args.frames is not None and args.frames < 1:
        parser.error("--frames must be positive")
    if args.screenshot and args.file and args.screenshot.resolve() == Path(args.file).resolve():
        parser.error("--screenshot must not overwrite the input document")
    if args.inspect:
        if not args.file:
            parser.error("--inspect requires a file")
        try:
            doc = load(args.file)
        except (OSError, DecodeError) as exc:
            print(f"Cannot open document: {exc}", file=sys.stderr)
            return 1
        print(json.dumps({
            "source": doc.source, "profile": doc.profile, "authenticated": doc.authenticated,
            "root": doc.root.tag, "version": doc.version, "payload_bytes": len(doc.payload), "sha256": doc.sha256,
            "diagnostics": doc.diagnostics,
            "snapshots": [{"role": s.role, "devices": len(s.devices), "links": len(s.links),
                           "resolved_links": sum(link.resolved for link in s.links), "diagnostics": s.diagnostics,
                           "physical_nodes": len(s.physical.nodes),
                           "resolved_physical_placements": sum(p.node_index is not None for p in s.physical.placements.values()),
                           "physical_diagnostics": s.physical.diagnostics,
                           "inventory": [{"name": d.name, "type": d.kind, "model": d.model,
                                          "position": d.position, "ref_id": d.ref_id} for d in s.devices]}
                          for s in doc.snapshots],
        }, indent=2))
        return 0
    os.environ.setdefault("PYGAME_HIDE_SUPPORT_PROMPT", "1")
    try:
        from .app import App
    except ModuleNotFoundError as exc:
        if exc.name == "pygame":
            print("Pygame is missing. Install it with: python3 -m pip install -r requirements.txt", file=sys.stderr)
            return 1
        raise
    app = App(args.file)
    app.run(args.frames or (3 if args.screenshot else None), args.screenshot)
    return 1 if app.error else 0


if __name__ == "__main__":
    raise SystemExit(main())
