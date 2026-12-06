"""Generate the raster artwork needed by a packaged app."""
import subprocess


def raster_assets(root, rasterizer):
    specs = [(f"staunty/{color}{piece}.svg", size, False)
             for color in "wb" for piece in "PNBRQK" for size in (90, 32, 60, 21)]
    specs += [(f"ui/{name}.svg", 128, False) for name in
              ("success", "promotion", "fire", "mate", "check", "puzzle-success", "puzzle-failure")]
    specs += [(f"ui/{name}.svg", 128, True) for name in ("fire", "puzzle-success", "puzzle-failure")]
    rasters = {}
    for name, size, gray in specs:
        pixels = subprocess.check_output([str(rasterizer.resolve()), str(root / "assets" / name),
                                          str(size), "gray" if gray else "color"])
        if len(pixels) != size * size * 4:
            raise ValueError(f"Invalid generated raster: {name} ({size}px)")
        rasters[f"assets/{name}.{size}" + (".gray.rgba" if gray else ".rgba")] = pixels
    return rasters
