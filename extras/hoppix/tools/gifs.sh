#!/bin/sh
# Re-record the GIFs in docs/: the game runs headless (the demo bot plays),
# dumps its screen every 3 ticks (20 fps), tools/render.py draws the frames,
# ffmpeg makes a GIF. Needs python3, ffmpeg and the kbd Terminus font.
set -eu
cd "$(dirname "$0")/.."
mkdir -p docs build
gif() { # name, then hoppix args
    name=$1; shift
    ./hoppix --headless "$@" --dump "build/$name.dump" >/dev/null
    python3 tools/render.py "build/$name.dump" |
        ffmpeg -loglevel error -y -f image2pipe -c:v ppm -framerate 20 -i - \
            -filter_complex "scale=iw*2:ih*2:flags=neighbor,split[a][b];[a]palettegen=max_colors=32:stats_mode=full[p];[b][p]paletteuse=dither=none:diff_mode=rectangle" \
            -loop 0 "docs/$name.gif"
    echo "docs/$name.gif $(du -k "docs/$name.gif" | cut -f1) KB"
}
# intro, title, then the attract demo starts
gif intro --ticks 1740 --dump-every 3
# the bot playing (seed 8: a 4-row clear and a level-up inside the window)
gif gameplay --demo --seed 8 --ticks 3900 --dump-from 2700 --dump-every 3
# the bot heals the cell: the last genes, then the win screen
gif win --demo --seed 8 --ticks 8960 --dump-from 8050 --dump-every 3
