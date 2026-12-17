#!/usr/bin/env python3
"""
HD texture pipeline for C&C Generals / Zero Hour (personal use — the output is a
derivative of EA's assets and must not be redistributed).

    .big archives ─scan─▶ manifest ─extract─▶ raw .dds/.tga ─upscale─▶ PNG ─encode─▶ .dds ─pack─▶ HD .big

Stages are resumable: every stage skips work whose output already exists in --work.

Upscale backends
  shovel      Shovel MCP `asset.upscale_image` (fal Real-ESRGAN by default) — needs a running UE editor with
              the Shovel plugin, Asset Generation enabled and a fal.ai key. Uses the Shovel stdio proxy.
  realesrgan  local `realesrgan-ncnn-vulkan` binary (free, runs on Apple Silicon via MoltenVK).
  lanczos     ImageMagick Lanczos resize — no AI, free; for dry runs and A/B comparisons.

Engine facts this relies on (verified in source, see docs/HD-Texture-Pipeline.md):
  * Texture lookups try the `.dds` twin of a `.tga` name first (DDSFileClass + bgfx readViaFS), so writing
    `<name>.dds` overrides both the retail .dds and .tga. DX8's DDSFileClass only accepts DXT1-5, so
    uncompressed sources (UI TGAs) are written back as `.tga` unless --compress-uncompressed.
  * MappedImages INI `Coords` are divided by the INI's own `TextureWidth/Height` (Image::parseImageCoords),
    so UI atlases keep working at any texture resolution — do NOT edit the INIs.
  * Terrain tiles are cut at a fixed 64 px (TileData.h TILE_PIXEL_EXTENT) → Art/Terrain is excluded.
  * `-mod /abs/path/X.big` loads X.big with overwrite (BIGFileSystem::loadMods) → cleanest deploy;
    loose files in the game dir also beat archives (FileSystem::openFile checks TheLocalFileSystem first).

Requirements: Python 3.10+, ImageMagick 7 (`magick`) on PATH. No pip packages.

Examples
  # list what would be processed, with a credit estimate
  scripts/upscale_textures.py scan --game-dir build_bgfx/GeneralsMD/generalszh.app/Contents/Resources
  # 20-texture trial with the free backend
  scripts/upscale_textures.py all --game-dir <dir> --backend lanczos --limit 20 --out /tmp/HDTest.big
  # the real thing through Shovel (fal Real-ESRGAN), 4 jobs in flight
  scripts/upscale_textures.py all --game-dir <dir> --backend shovel --parallel 4 --out ~/HDTextures.big
  scripts/run-game.sh -- -mod ~/HDTextures.big
"""

from __future__ import annotations

import argparse
import fnmatch
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import threading
import time
from dataclasses import asdict, dataclass, field
from pathlib import Path
from queue import Empty, Queue

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_INCLUDE = ["art/textures/*", "data/*/art/textures/*"]
DEFAULT_EXCLUDE = ["art/terrain/*"]          # fixed 64 px tiles (TILE_PIXEL_EXTENT)
TEXTURE_EXTS = (".dds", ".tga")


# =====================================================================================
# Data model
# =====================================================================================

@dataclass
class Entry:
    path: str                    # archive path, backslash-separated, original casing
    archive: str
    offset: int
    size: int
    width: int = 0
    height: int = 0
    mips: int = 1
    fmt: str = ""                # dxt1 | dxt3 | dxt5 | rgba | rgb | tga32 | tga24 | ?
    has_alpha: bool = False
    scale: int = 0               # effective factor chosen at upscale time (0 = not yet / skipped)
    skipped: str = ""            # reason, if skipped

    @property
    def key(self) -> str:
        return self.path.replace("\\", "/").lower()

    @property
    def rel(self) -> Path:
        return Path(*self.path.replace("\\", "/").split("/"))

    @property
    def uncompressed(self) -> bool:
        return self.fmt in ("rgba", "rgb") or self.fmt.startswith("tga")

    def out_path(self, compress_uncompressed: bool) -> str:
        """Archive path of the override. DXT → the .dds twin (probed before .tga). Uncompressed → .tga at the
        source's own path: DX8's DDSFileClass asserts on non-DXT DDS, bgfx would cope but Windows would not."""
        if self.uncompressed and not compress_uncompressed:
            return self.path[:-4] + ".tga"
        return self.path[:-4] + ".dds"

    def out_rel(self, compress_uncompressed: bool) -> Path:
        return Path(*self.out_path(compress_uncompressed).replace("\\", "/").split("/"))


@dataclass
class Manifest:
    entries: list[Entry] = field(default_factory=list)

    def save(self, p: Path) -> None:
        p.write_text(json.dumps([asdict(e) for e in self.entries], indent=1))

    @staticmethod
    def load(p: Path) -> "Manifest":
        return Manifest([Entry(**d) for d in json.loads(p.read_text())])


# =====================================================================================
# Stages
# =====================================================================================

def stage_scan(args) -> Manifest:
    """Read every .big directory; first archive to provide a path wins (engine load order w/o overwrite)."""
    archives: list[Path] = []
    for d in [args.game_dir, *args.extra_dir]:
        archives += sorted(Path(d).glob("*.big"), key=lambda p: p.name)   # engine: std::set → sorted
    if not archives:
        sys.exit(f"no .big archives in {args.game_dir} {args.extra_dir}")
    seen: dict[str, Entry] = {}
    for arc in archives:
        for path, off, size in read_big_directory(arc):
            low = path.replace("\\", "/").lower()
            if not low.endswith(TEXTURE_EXTS) or low in seen:
                continue
            if not any(fnmatch.fnmatch(low, g) for g in args.include):
                continue
            if any(fnmatch.fnmatch(low, g) for g in args.exclude):
                continue
            seen[low] = Entry(path=path, archive=str(arc.resolve()), offset=off, size=size)
    # A .tga and its .dds twin: the engine loads the .dds, so the .tga is dead weight.
    entries = [e for k, e in seen.items() if not (k.endswith(".tga") and k[:-4] + ".dds" in seen)]
    entries.sort(key=lambda e: e.key)
    if args.only:
        entries = [e for e in entries if any(fnmatch.fnmatch(e.key, g) for g in args.only)]
    if args.limit:
        entries = entries[: args.limit]
    m = Manifest(entries)
    for e in m.entries:
        with open(e.archive, "rb") as f:
            f.seek(e.offset)
            read_texture_header(e, f.read(min(e.size, 128)))
    m.save(args.work / "manifest.json")
    by_fmt: dict[str, int] = {}
    for e in m.entries:
        by_fmt[e.fmt] = by_fmt.get(e.fmt, 0) + 1
    print(f"scan: {len(m.entries)} textures from {len(archives)} archives  {by_fmt}")
    eligible = [e for e in m.entries if plan_scale(e, args) >= 2]
    print(f"      {len(eligible)} eligible at scale ≤{args.scale}, max {args.max_size}px, min {args.min_size}px")
    if args.backend == "shovel":
        print(f"      shovel/{args.model}: ≈{len(eligible) * SHOVEL_CREDITS.get(args.model, 10)} Shovel credits "
              f"(1 ≈ 0.5 ¢, conservative) — raise AssetGenSessionCreditCap if needed")
    return m


def stage_extract(args, m: Manifest) -> None:
    n = 0
    for e in m.entries:
        out = args.work / "raw" / e.rel
        if out.exists():
            continue
        out.parent.mkdir(parents=True, exist_ok=True)
        with open(e.archive, "rb") as f:
            f.seek(e.offset)
            out.write_bytes(f.read(e.size))
        n += 1
    print(f"extract: {n} new files → {args.work / 'raw'}")


def stage_upscale(args, m: Manifest) -> None:
    jobs: list[tuple[Entry, Path, Path]] = []          # (entry, rgb png in, rgb png out)
    for e in m.entries:
        e.scale = plan_scale(e, args)
        if e.scale < 2:
            e.skipped = e.skipped or f"scale<2 ({e.width}x{e.height})"
            continue
        final = args.work / "up" / e.rel.with_suffix(".png")
        if final.exists():
            continue
        src = args.work / "png" / e.rel.with_suffix(".png")
        rgb = args.work / "png" / e.rel.with_suffix(".rgb.png")
        if not rgb.exists():
            src.parent.mkdir(parents=True, exist_ok=True)
            magick(args.work / "raw" / e.rel, f"png32:{src}")      # decode DXT/TGA
            magick(src, "-alpha", "off", f"png24:{rgb}")
        e.has_alpha = not is_opaque(src)                          # pixels, not header: DXT1 may punch through
        jobs.append((e, rgb, args.work / "up_rgb" / e.rel.with_suffix(".png")))
    m.save(args.work / "manifest.json")
    print(f"upscale: {len(jobs)} textures via {args.backend}"
          + (f"/{args.model}" if args.backend == "shovel" else ""))
    if not jobs:
        return
    todo = [(e, i, o) for e, i, o in jobs if not o.exists()]
    for _, _, o in todo:
        o.parent.mkdir(parents=True, exist_ok=True)
    if args.backend == "shovel":
        run_shovel(args, todo)
    else:
        for k, (e, i, o) in enumerate(todo, 1):
            if args.backend == "realesrgan":
                run_realesrgan(args, i, o, e.scale)
            else:
                lanczos(i, o, e.width * e.scale, e.height * e.scale)
            if k % 25 == 0 or k == len(todo):
                print(f"  {k}/{len(todo)}")
    failed = 0
    for e, _, o in jobs:
        if not o.exists():
            failed += 1
            continue
        tw, th = e.width * e.scale, e.height * e.scale
        if png_size(o) != (tw, th):                       # model rounding / fixed-factor models
            lanczos(o, o, tw, th)
        final = args.work / "up" / e.rel.with_suffix(".png")
        final.parent.mkdir(parents=True, exist_ok=True)
        if e.has_alpha:                                   # alpha: Lanczos (masks don't benefit from GAN)
            alpha = args.work / "png" / e.rel.with_suffix(".alpha.png")
            src = args.work / "png" / e.rel.with_suffix(".png")
            magick(src, "-alpha", "extract", "-filter", "Lanczos", "-resize", f"{tw}x{th}!", str(alpha))
            magick(o, alpha, "-alpha", "off", "-compose", "CopyOpacity", "-composite", f"png32:{final}")
        else:
            shutil.copyfile(o, final)
    m.save(args.work / "manifest.json")
    if failed:
        print(f"upscale: {failed} failed — rerun to retry (finished ones are kept)")


def stage_encode(args, m: Manifest) -> None:
    n = 0
    for e in m.entries:
        src = args.work / "up" / e.rel.with_suffix(".png")
        if not src.exists():
            continue
        out = args.work / "out" / e.out_rel(args.compress_uncompressed)
        if out.exists():
            continue
        out.parent.mkdir(parents=True, exist_ok=True)
        if out.suffix.lower() == ".tga":                  # UI art: lossless + uncompressed like the original
            alpha = [] if e.has_alpha else ["-alpha", "off"]
            magick(src, *alpha, "-compress", "None", f"TGA:{out}")
            n += 1
            continue
        w, h = e.width * e.scale, e.height * e.scale
        mips = int(math.log2(max(w, h))) if e.mips > 1 else 0
        if e.fmt == "dxt1" and not e.has_alpha:
            comp = "dxt1"
        else:
            comp = "dxt5"                                 # dxt3/dxt5/alpha'd dxt1 → BC3
        magick(src, "-define", f"dds:compression={comp}", "-define", f"dds:mipmaps={mips}",
               "-define", "dds:cluster-fit=true", f"DDS:{out}")
        n += 1
    print(f"encode: {n} new files → {args.work / 'out'}")


def stage_pack(args, m: Manifest) -> None:
    files: list[tuple[str, Path]] = []
    for e in m.entries:
        p = args.work / "out" / e.out_rel(args.compress_uncompressed)
        if p.exists():
            files.append((e.out_path(args.compress_uncompressed), p))
    if not files:
        sys.exit("pack: nothing encoded yet")
    if args.loose:
        for arc_path, p in files:
            dst = Path(args.loose) / Path(*arc_path.replace("\\", "/").split("/"))
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(p, dst)
        print(f"pack: {len(files)} loose files → {args.loose} (delete them to revert)")
        return
    write_big(Path(args.out), files)
    size = Path(args.out).stat().st_size / 2**20
    print(f"pack: {len(files)} textures → {args.out} ({size:.0f} MiB)\n"
          f"      run: scripts/run-game.sh -- -mod {Path(args.out).resolve()}")


# =====================================================================================
# Shovel MCP backend
# =====================================================================================

SHOVEL_CREDITS = {"esrgan": 1, "aura-sr": 2, "recraft-crisp": 2, "seedvr": 6, "clarity": 10}


class ShovelMcp:
    """Newline-delimited JSON-RPC over the Shovel stdio proxy (same transport Claude Code uses)."""

    def __init__(self, cmd: list[str]):
        self._p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self._q: Queue = Queue()
        threading.Thread(target=self._pump, daemon=True).start()
        self._id = 0
        self._nonce = 0
        self._rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                 "clientInfo": {"name": "generals-upscale", "version": "1.0"}})
        self._send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def tool(self, name: str, args: dict, timeout: float = 120.0) -> dict:
        self._nonce += 1                 # C++ proxy rejects identical calls within ~3 s (polling)
        r = self._rpc("tools/call", {"name": name, "arguments": {**args, "_mcp_nonce": self._nonce}}, timeout)
        res = r.get("result") or {}
        text = next((c.get("text", "") for c in res.get("content", []) if c.get("type") == "text"), "")
        if res.get("isError"):
            raise RuntimeError(text or str(res))
        for chunk in (text, text[text.find("{"):] if "{" in text else ""):
            try:
                return json.loads(chunk)
            except json.JSONDecodeError:
                continue
        return {"_raw": text}

    def close(self) -> None:
        self._p.terminate()

    def _rpc(self, method: str, params: dict, timeout: float = 30.0) -> dict:
        self._id += 1
        rid = self._id
        self._send({"jsonrpc": "2.0", "id": rid, "method": method, "params": params})
        deadline = time.monotonic() + timeout
        while True:
            try:
                msg = self._q.get(timeout=max(0.1, deadline - time.monotonic()))
            except Empty:
                raise TimeoutError(f"{method}: no reply in {timeout:.0f}s (editor running?)")
            if msg.get("id") == rid:
                if "error" in msg:
                    raise RuntimeError(f"{method}: {msg['error']}")
                return msg

    def _send(self, obj: dict) -> None:
        assert self._p.stdin
        self._p.stdin.write(json.dumps(obj) + "\n")
        self._p.stdin.flush()

    def _pump(self) -> None:
        assert self._p.stdout
        for line in self._p.stdout:
            try:
                self._q.put(json.loads(line))
            except json.JSONDecodeError:
                pass


def run_shovel(args, todo: list[tuple[Entry, Path, Path]]) -> None:
    mcp = ShovelMcp(shovel_proxy_cmd(args))
    try:
        pending = list(todo)
        live: dict[str, tuple[Entry, Path, float]] = {}
        done = shown = 0
        while pending or live:
            while pending and len(live) < args.parallel:
                e, i, o = pending.pop(0)
                params = {"action": "upscale_image", "image": str(i), "model": args.model,
                          "scale": e.scale, "output_path": str(o), "import": False}
                try:
                    r = mcp.tool("asset_query", params)
                except RuntimeError as ex:
                    msg = str(ex)
                    if "credit cap" in msg.lower():
                        print(f"  STOP: {msg}")
                        pending.clear()
                        break
                    print(f"  FAIL {e.path}: {msg[:200]}")
                    continue
                jid = r.get("job_id") or r.get("async_job_id")
                if not jid:                               # client-resolved task: already finished
                    done += 1
                    continue
                live[jid] = (e, o, time.monotonic())
            for jid in list(live):
                e, o, t0 = live[jid]
                j = mcp.tool("shovel_get_async_job", {"action": "get_async_job", "job_id": jid})
                st = j.get("status")
                if st == "completed":
                    got = Path((j.get("result") or {}).get("local_image_path", ""))
                    if got.exists() and got != o:         # provider returned jpg/webp → normalise to png
                        magick(got, f"png24:{o}")
                    done += 1
                    del live[jid]
                elif st in ("failed", "canceled") or time.monotonic() - t0 > 900:
                    print(f"  FAIL {e.path}: {j.get('error', st)}")
                    del live[jid]
            if done - shown >= 25:
                shown = done
                print(f"  {done}/{len(todo)}")
            if live:
                time.sleep(2.0)
        print(f"  shovel: {done}/{len(todo)} upscaled")
    finally:
        mcp.close()


def shovel_proxy_cmd(args) -> list[str]:
    if os.environ.get("SHOVEL_PROXY_BIN"):
        return [os.environ["SHOVEL_PROXY_BIN"]]
    root = Path(args.shovel_root or os.environ.get("SHOVEL_ROOT") or REPO_ROOT.parent / "shovel")
    native = root / "Binaries" / ("Mac" if sys.platform == "darwin" else "Linux") / "shovel_proxy"
    if os.name == "nt":
        native = root / "Binaries" / "shovel_proxy.exe"
    if native.exists():
        return [str(native)]
    py = root / "Scripts" / "shovel_proxy.py"
    if not py.exists():
        sys.exit(f"Shovel proxy not found under {root} — pass --shovel-root or set SHOVEL_PROXY_BIN")
    return [sys.executable, str(py)]


# =====================================================================================
# Helpers — archives, headers, image tools
# =====================================================================================

def read_big_directory(path: Path) -> list[tuple[str, int, int]]:
    """BIGF/BIG4: magic, u32 LE archive size, u32 BE count, u32 BE header size; entries u32 BE off, size, name\\0."""
    with open(path, "rb") as f:
        hdr = f.read(16)
        if hdr[:4] not in (b"BIGF", b"BIG4"):
            return []
        count = struct.unpack(">I", hdr[8:12])[0]
        out = []
        for _ in range(count):
            off, size = struct.unpack(">II", f.read(8))
            name = bytearray()
            while (c := f.read(1)) not in (b"\0", b""):
                name += c
            out.append((name.decode("latin-1"), off, size))
        return out


def write_big(path: Path, files: list[tuple[str, Path]]) -> None:
    names = [n.replace("/", "\\").encode("latin-1") + b"\0" for n, _ in files]
    header = 16 + sum(8 + len(n) for n in names)
    sizes = [p.stat().st_size for _, p in files]
    total = header + sum(sizes)
    if total >= 2**31:
        sys.exit("pack: archive would exceed 2 GiB (retail reads the size as signed) — use --limit/--only to split")
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"BIGF" + struct.pack("<I", total) + struct.pack(">II", len(files), header))
        off = header
        for n, s in zip(names, sizes):
            f.write(struct.pack(">II", off, s) + n)
            off += s
        for _, p in files:
            with open(p, "rb") as src:
                shutil.copyfileobj(src, f)


def read_texture_header(e: Entry, b: bytes) -> None:
    if b[:4] == b"DDS ":
        e.height, e.width, e.mips = struct.unpack("<I", b[12:16])[0], struct.unpack("<I", b[16:20])[0], \
            max(1, struct.unpack("<I", b[28:32])[0])
        pf_flags, fourcc, bits = struct.unpack("<I", b[80:84])[0], b[84:88], struct.unpack("<I", b[88:92])[0]
        if pf_flags & 0x4:
            e.fmt = fourcc.decode("latin-1").strip("\0").lower()
            e.has_alpha = e.fmt in ("dxt3", "dxt5")
        else:
            e.has_alpha = bool(pf_flags & 0x1)
            e.fmt = "rgba" if e.has_alpha else "rgb"
            _ = bits
    elif len(b) >= 18:                                    # TGA: no magic; trust the header
        e.width, e.height = struct.unpack("<HH", b[12:16])
        depth, desc = b[16], b[17]
        e.has_alpha = depth == 32 or (desc & 0x0F) > 0
        e.fmt = f"tga{depth}"
        e.mips = 1
    else:
        e.fmt = "?"


def plan_scale(e: Entry, args) -> int:
    """Largest power-of-two factor ≤ --scale that keeps the texture ≤ --max-size (keeps POT sizes POT)."""
    if not e.width or not e.height or e.fmt == "?":
        return 0
    if min(e.width, e.height) < args.min_size:
        return 0
    limit = min(args.scale, args.max_size // max(e.width, e.height))
    return 1 << int(math.log2(limit)) if limit >= 2 else 0


def magick(*argv) -> None:
    r = subprocess.run(["magick", *map(str, argv)], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f"magick {' '.join(map(str, argv))}: {r.stderr.strip()[:400]}")


def is_opaque(png: Path) -> bool:
    r = subprocess.run(["magick", "identify", "-format", "%[opaque]", str(png)], capture_output=True, text=True)
    return r.stdout.strip().lower() == "true"


def lanczos(src: Path, dst: Path, w: int, h: int) -> None:
    magick(src, "-filter", "Lanczos", "-resize", f"{w}x{h}!", f"png24:{dst}")


def png_size(p: Path) -> tuple[int, int]:
    b = p.read_bytes()[:24]
    return (struct.unpack(">I", b[16:20])[0], struct.unpack(">I", b[20:24])[0]) if b[:4] == b"\x89PNG" else (0, 0)


def run_realesrgan(args, src: Path, dst: Path, scale: int) -> None:
    exe = args.realesrgan_bin or shutil.which("realesrgan-ncnn-vulkan")
    if not exe:
        sys.exit("realesrgan-ncnn-vulkan not found (https://github.com/xinntao/Real-ESRGAN/releases) — pass --realesrgan-bin")
    model = "realesrgan-x4plus" if args.model in ("esrgan", "") else args.model
    native = 4 if "x4" in model else scale
    r = subprocess.run([exe, "-i", str(src), "-o", str(dst), "-s", str(native), "-n", model, "-f", "png"],
                       capture_output=True, text=True)
    if r.returncode or not dst.exists():
        raise RuntimeError(f"realesrgan: {r.stderr.strip()[:400]}")
    # x4 models always produce 4x; the caller downsizes to the planned factor.


def parse_args(argv: list[str]):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("stage", choices=["scan", "extract", "upscale", "encode", "pack", "all"])
    p.add_argument("--game-dir", required=True, type=Path, help="dir with *.big (e.g. the .app's Contents/Resources)")
    p.add_argument("--extra-dir", action="append", default=[], type=Path,
                   help="lower-priority dirs (vanilla Generals for ZH); repeatable")
    p.add_argument("--work", type=Path, default=REPO_ROOT / "build_hdtex", help="cache dir (resumable)")
    p.add_argument("--backend", choices=["shovel", "realesrgan", "lanczos"], default="lanczos")
    p.add_argument("--model", default="esrgan",
                   help="shovel: esrgan|aura-sr|seedvr|recraft-crisp|clarity · realesrgan: ncnn model name")
    p.add_argument("--scale", type=int, default=4, choices=[2, 4, 8])
    p.add_argument("--max-size", type=int, default=4096, help="clamp longest edge (bgfx/Metal cap is 16384)")
    p.add_argument("--min-size", type=int, default=16, help="skip textures with a smaller edge (solid fills, ramps)")
    p.add_argument("--include", action="append", default=None, help=f"glob on lowercase path (default {DEFAULT_INCLUDE})")
    p.add_argument("--exclude", action="append", default=None, help=f"glob (default {DEFAULT_EXCLUDE})")
    p.add_argument("--only", action="append", default=[], help="restrict to globs, e.g. '*avbattle*'")
    p.add_argument("--limit", type=int, default=0, help="process only the first N (trial runs)")
    p.add_argument("--parallel", type=int, default=4, help="shovel: jobs in flight")
    p.add_argument("--compress-uncompressed", action="store_true",
                   help="encode uncompressed sources (UI TGAs) as BC1/BC3 too — 4-8x smaller, slight artefacts")
    p.add_argument("--out", default=str(REPO_ROOT / "build_hdtex" / "HDTextures.big"), help="pack: output .big")
    p.add_argument("--loose", default="", help="pack: copy loose files under this game dir instead of a .big")
    p.add_argument("--shovel-root", default="", help="Shovel checkout (default $SHOVEL_ROOT or ../shovel)")
    p.add_argument("--realesrgan-bin", default="")
    a = p.parse_args(argv)
    a.include = a.include or DEFAULT_INCLUDE
    a.exclude = a.exclude or DEFAULT_EXCLUDE
    a.work.mkdir(parents=True, exist_ok=True)
    return a


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    if not shutil.which("magick"):
        sys.exit("ImageMagick 7 (`magick`) is required: brew install imagemagick")
    mf = args.work / "manifest.json"
    if args.stage in ("scan", "all") or not mf.exists():
        m = stage_scan(args)
        if args.stage == "scan":
            return 0
    else:
        m = Manifest.load(mf)
    if args.stage in ("extract", "all"):
        stage_extract(args, m)
    if args.stage in ("upscale", "all"):
        stage_upscale(args, m)
    if args.stage in ("encode", "all"):
        stage_encode(args, m)
    if args.stage in ("pack", "all"):
        stage_pack(args, m)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
