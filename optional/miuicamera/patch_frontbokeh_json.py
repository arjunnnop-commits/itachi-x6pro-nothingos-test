#!/usr/bin/env python3
"""
patch_frontbokeh_json.py — Keep only SinkBuffer0 (single bokeh output) in
/odm/etc/camera/xiaomi/frontbokehsnapshot.json on duchamp.

Root cause:
  1. DepthReader is patched to YUV_420_888 (0x23), so MiAlgoEngine does not
     construct a Y16 SinkBuffer2; keeping SinkBuffer2 throws MiaPipeline
     rebuildLinks index out-of-bounds.
  2. Mibokehplugin::processRequest() only handles output_buffer_num == 3
     (ProcessBokehDepthRaw) or output_buffer_num == 1 (ProcessBokehOnly).
     With 2 sinks it returns without writing (producing solid-green frames).
  Removing SinkBuffer1 and SinkBuffer2 leaves 1 sink (SinkBuffer0), routing
  cleanly through ProcessBokehOnly() for crisp full-res Selfie Portrait photos.

Author: @yooitachiijod
"""
import json
import sys

DROP_SINKS = ("SinkBuffer1", "SinkBuffer2")


def main() -> int:
    args = sys.argv[1:]
    check_only = False
    if args and args[0] == "--check":
        check_only = True
        args = args[1:]
    if len(args) not in (1, 2):
        print(f"Usage: {sys.argv[0]} [--check] <in_frontbokehsnapshot.json> [out.json]")
        return 2

    src = args[0]
    dst = args[1] if len(args) == 2 else src
    with open(src, "r", encoding="utf-8") as f:
        data = json.load(f)

    links = data.get("PortLinkages", {}).get("Link", [])
    has_extra = any(
        l.get("DstPort", {}).get("NodeInstance") in DROP_SINKS
        for l in links
    )
    if check_only:
        return 0 if not has_extra else 1

    if not has_extra:
        if dst != src:
            with open(dst, "w", encoding="utf-8") as f:
                json.dump(data, f, indent=4)
        print(f"Already patched: {dst}")
        return 0

    data["PortLinkages"]["Link"] = [
        l for l in links if l.get("DstPort", {}).get("NodeInstance") not in DROP_SINKS
    ]
    with open(dst, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=4)
        f.write("\n")
    print(f"Patched frontbokehsnapshot.json (1-sink ProcessBokehOnly) -> {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
