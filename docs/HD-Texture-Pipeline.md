# HD texture pipeline (`scripts/upscale_textures.py`)

For personal use only. The output is a derivative of EA's game data and must not be redistributed.

## Flow

```
*.big ─scan─▶ manifest.json ─extract─▶ raw/ ─upscale─▶ up/*.png ─encode─▶ out/*.dds|.tga ─pack─▶ HDTextures.big
                                              │
                          backend: shovel (MCP asset.upscale_image → fal Real-ESRGAN, default model)
                                   realesrgan (local realesrgan-ncnn-vulkan)
                                   lanczos (ImageMagick, free; trials and A/B)
```

Every stage is resumable: a stage skips files whose output already exists in `--work` (default
`build_hdtex/`, gitignored). Requirements: Python 3.10+ and ImageMagick 7 (`magick`). No pip packages.

## Usage

```sh
R=build_bgfx/GeneralsMD/generalszh.app/Contents/Resources
scripts/upscale_textures.py scan --game-dir $R --backend shovel              # counts + credit estimate
scripts/upscale_textures.py all  --game-dir $R --limit 20 --out /tmp/Try.big # free trial (lanczos)
scripts/upscale_textures.py all  --game-dir $R --backend shovel --parallel 4 --out ~/HDTextures.big
scripts/run-game.sh -- -mod ~/HDTextures.big
```

Useful flags:
- `--only '*avbattle*'`: restrict the run to matching files.
- `--scale 2|4|8`: upscale factor.
- `--max-size 4096`: clamps the factor per texture so the result stays power-of-two.
- `--min-size 16`: skips tiny fills and ramps.
- `--compress-uncompressed`: encodes UI TGAs as BC1/BC3, 4–8x smaller with slight artefacts.
- `--loose <game dir>`: copies loose files instead of packing a `.big`.
- `--extra-dir <vanilla Generals>`: adds a lower-priority archive source.

### Shovel backend
- **Requirements:** a running UE editor with the Shovel plugin, Asset Generation enabled and a fal.ai
  key set.
- **Proxy:** the script launches the Shovel stdio proxy (native binary or `Scripts/shovel_proxy.py`)
  from `--shovel-root`, `$SHOVEL_ROOT` or `../shovel`, in that order.
- **Jobs:** each texture becomes one `asset_query upscale_image` job with `import:false` and
  `output_path`, so no UE asset is created. Up to `--parallel` jobs run at a time.
- **Budget:** at 1 credit per image (esrgan), the whole of ZH costs about 3,600 credits. Raise
  `AssetGenSessionCreditCap` first, or run the job in batches with `--only` or `--limit`.

## Engine rules the script relies on (verified in source)

| Rule | Source | Handling |
|---|---|---|
| `.tga` names probe the `.dds` twin first | `DDSFileClass` ctor (DX8), `readViaFS` in `W3DDisplay.cpp` (bgfx) | DXT sources → `<name>.dds` |
| DX8 accepts DXT1–5 DDS only (`WWASSERT`) | `WW3D2/ddsfile.cpp` | uncompressed sources → `.tga` at the original path |
| MappedImages `Coords` ÷ the INI's `TextureWidth/Height` | `Image::parseImageCoords` | **leave INIs alone**; atlases scale transparently |
| Terrain tiles fixed at 64 px | `TileData.h` `TILE_PIXEL_EXTENT` | `art/terrain/*` excluded by default |
| `-mod /abs/x.big` → `loadIntoDirectoryTree(…, overwrite=TRUE)` | `BIGFileSystem::loadMods` | preferred deploy, reversible |
| Local files beat archives | `FileSystem::openFile` | `--loose` deploy |
| First archive wins without overwrite (sorted names) | `loadArchiveFilesFromDirectory` | scan keeps the first entry per path |
| `.big` header: `BIGF`, size LE, count BE, header size BE; entries off/size BE + name\0 | `BIGFileSystem.cpp` | reader and writer in the script |

Encoding rules:
- DXT1 sources with no alpha in the decoded pixels → BC1.
- DXT1 sources with punch-through alpha, and all DXT3/DXT5 sources → BC3.
- Mip chains are regenerated in full when the source had any. UI art had no mips and stays that way.
- Alpha is split off and upscaled with Lanczos, because GAN models drop or smear alpha. It is then
  recombined.

## Verified (2026-12-16, ZH, bgfx/Metal)
- **Scan:** 3,612 textures from 16 archives (1,975 DXT1, 1,515 DXT5, 6 DXT3, 99 TGA32, 17 TGA24).
- **Trial:** a Lanczos x4 run on 4 textures (2 unit DXT5, 1 aircraft DXT5, the ZH logo atlas TGA)
  produced a 19 MiB `.big`. It loaded via `-mod`, and the 2048² logo atlas rendered pixel-aligned.
  A red-tinted copy proved the override is the texture actually loaded.

## Not verified yet / caveats
- **Shovel backend:** not run end-to-end here (it needs an editor and a fal key). The MCP action itself
  has a live test: phase 11 of `shovel/Tests/test_asset_gen_fal_extras.py`.
- **Windows DX8 path:** not run. The `.dds`/`.tga` choice follows its loader, but VRAM use at 4x is
  ~16x higher. Use `--scale 2` or `--max-size 2048` on older GPUs.
- **Atlases and tiling textures:** GAN upscalers bleed across atlas cells and tile seams. If seams
  appear, upscale those files with `--backend lanczos` via `--only`.
- **Hard-coded size assumptions:** other textures may assume a fixed size (shroud, water noise,
  radar). Exclude them with `--exclude` if something looks wrong.
