#!/bin/bash
# Lock the screen: swaylock over your wallpaper (or the background colour) with
# the lock-text line drawn on it (~/.config/hopparch/lock-text; an empty file
# draws nothing). SUPER+SHIFT+Escape, the power menu's Lock, and hypridle before
# any sleep. Colours: ~/.config/swaylock/config (from the palette).
# 15 minutes into a lock the screen goes dark; any key or mouse move wakes it.
# The picture is cached in $XDG_RUNTIME_DIR and redrawn when the text, the
# wallpaper, the colours or the screen size change. If drawing fails for any
# reason, it still locks, on the plain colour.
pidof swaylock >/dev/null && exit 0

conf=$HOME/.config/swaylock/config
text_file=$HOME/.config/hopparch/lock-text
wall=$HOME/.config/hopparch/wallpaper
dir=${XDG_RUNTIME_DIR:-/tmp}/hopparch-lock
mkdir -p "$dir" && chmod 700 "$dir"

# "# hopparch-colours: <bg> <text>" in the rendered swaylock config
read -r bg fg < <(sed -n 's/^# hopparch-colours: //p' "$conf" 2>/dev/null)
bg=${bg:-000000} fg=${fg:-e8e4dc}
size=$(hyprctl monitors -j 2>/dev/null | jq -r 'max_by(.width * .height) | "\(.width)x\(.height)"' 2>/dev/null)
[[ $size =~ ^[0-9]+x[0-9]+$ ]] || size=1920x1080
height=${size#*x}

img=""
if command -v magick >/dev/null; then
  key=$( { cat "$text_file" 2>/dev/null; stat -c %Y "$wall" 2>/dev/null; echo "$bg $fg $size"; } | md5sum | cut -c1-12)
  img=$dir/lock-$key.png
  if [[ ! -s $img ]]; then
    rm -f "$dir"/lock-*.png
    text=$(head -n1 "$text_file" 2>/dev/null)
    # pango markup: & < > are markup characters
    text=${text//&/&amp;}; text=${text//</&lt;}; text=${text//>/&gt;}
    if [[ -f $wall ]]; then base=("$wall" -resize "$size^" -gravity center -extent "$size")
    else base=(-size "$size" "xc:#$bg"); fi
    # the text sits above swaylock's ring, scaled with the screen (26 pt at 1440p)
    # on a band of the background colour, so it reads on any wallpaper
    pt=$(( height * 26 / 1440 )); up=$(( height * 130 / 1440 )); pad="$(( pt ))x$(( pt / 2 ))"
    if [[ -n $text ]]; then
      magick "${base[@]}" \
        \( -background none -fill "#$fg" -font "JetBrainsMono Nerd Font" -pointsize "$pt" "pango:$text" \
           -bordercolor none -border "$pad" -background "#${bg}b3" -flatten \) \
        -gravity center -geometry "+0-$up" -composite "$img" 2>/dev/null || img=""
    else
      magick "${base[@]}" "$img" 2>/dev/null || img=""
    fi
  fi
fi

if [[ -n $img ]]; then
  swaylock -f -i "$img"
else
  swaylock -f
fi
# dark after 15 minutes, only if this same lock is still up (an unlock and a new
# lock in between starts its own timer)
pid=$(pidof -s swaylock) || exit 0
setsid -f sh -c "sleep ${LOCK_DARK_AFTER:-900}; kill -0 $pid 2>/dev/null && hyprctl dispatch 'hl.dsp.dpms(\"off\")'" >/dev/null 2>&1
