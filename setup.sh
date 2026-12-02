#!/bin/bash
# hopparch setup -- installs the packages, copies config/ into one user's
# ~/.config and system/ into /.
#   first install:  install.sh runs it inside the new system
#   any time later: cd ~/hopparch && git pull && sudo ./setup.sh
#   config only, no sudo: ~/.config/scripts/sync.sh
#   switch profile: sudo ./setup.sh --profile=minimal   (or full; remembered
#                   in ~/.config/hopparch/profile)
# A config file you changed yourself is kept as <file>.bak-<date> before being
# replaced; files you never touched are just updated.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

say() { printf '\e[1m==> %s\e[0m\n' "$*"; }
warn() { printf '\e[33m!!  %s\e[0m\n' "$*"; }
die() { printf '\e[31mxx  %s\e[0m\n' "$*"; exit 1; }

[[ $EUID -eq 0 ]] || die "run it with sudo: sudo ./setup.sh"

# A booted system, not install.sh's chroot. systemd running isn't enough:
# arch-chroot passes the ISO's /run through, and anything "started now" from
# the chroot (like the firewall) would hit the ISO's own kernel instead.
booted() { [[ -d /run/systemd/system ]] && ! systemd-detect-virt --quiet --chroot; }

PROFILE_ARG=""
args=()
for a in "$@"; do
  case $a in --profile=*) PROFILE_ARG=${a#--profile=} ;; *) args+=("$a") ;; esac
done
# the user whose config this is: argument (from install.sh) or whoever ran sudo
USER_=${args[0]:-${SUDO_USER:-}}
[[ -n $USER_ && $USER_ != root ]] || die "usage: sudo ./setup.sh [--profile=full|minimal] [user]"
HOME_=$(getent passwd "$USER_" | cut -d: -f6)
# minimal = plain and light for old machines; full = minimal + gaming, coding
# tools, media, nicer look. Given now, else what was used last time, else full.
PROFILE_FILE="$HOME_/.config/hopparch/profile"
PROFILE=${PROFILE_ARG:-$(cat "$PROFILE_FILE" 2>/dev/null || echo full)}
[[ $PROFILE == full || $PROFILE == minimal ]] || die "profile must be full or minimal, not '$PROFILE'"



packages() {
  say "Packages"
  pacman -S --needed --noconfirm \
    hyprland xdg-desktop-portal-hyprland waybar kitty fuzzel \
    fish eza zoxide fzf bat glow neovim btop firefox thunar xdg-terminal-exec \
    greetd greetd-tuigreet wtype \
    brightnessctl power-profiles-daemon python-gobject fastfetch \
    grim slurp wl-clipboard cliphist mako libnotify hyprlock hypridle hyprpaper \
    ttf-jetbrains-mono-nerd noto-fonts adwaita-fonts \
    jq pacman-contrib reflector upower \
    gocryptfs rtkit wireless-regdb \
    openssh
}

# Mullvad on every profile (minimal and full): installed so its app works,
# nothing configured. The package only prints "systemctl enable"; it does not
# enable the daemon, and the unit looks for ca.crt in /opt/Mullvad VPN/resources/
# while the file ships in /usr/lib/mullvad-vpn/. Without both, the app cannot
# reach the daemon. Logging in, connecting and lockdown are left to you.
mullvad_vpn() {
  say "Mullvad VPN"
  pacman -S --needed --noconfirm mullvad-vpn
  mkdir -p "/opt/Mullvad VPN/resources"
  ln -sfn /usr/lib/mullvad-vpn/ca.crt "/opt/Mullvad VPN/resources/ca.crt"
  systemctl enable mullvad-daemon.service
  # only when it is not running: a start pulls in mullvad-early-boot-blocking,
  # which writes "Blocked" over the live tunnel's firewall and kills DNS
  if booted && ! systemctl is-active --quiet mullvad-daemon.service; then
    systemctl start mullvad-daemon.service
  fi
}

# The on-screen keyboard (mouse bar's kbd button) comes from the AUR
# (wvkbd-deskintl, the desktop layout): built as the user, since makepkg
# refuses root. Rebuilt only when the AUR version differs from the installed
# one (pacman -Syu never updates AUR packages). A failed build (no internet?)
# only costs the keyboard, so setup goes on.
AUR=${HOPPARCH_AUR:-https://aur.archlinux.org}
# Pinned: an AUR build script is code that runs here, so only a commit that was
# read is built. To update: read the new PKGBUILD on the AUR, then put its
# commit id here (git ls-remote $AUR/wvkbd-deskintl.git HEAD). Empty = always
# the latest, unread.
WVKBD_AUR_COMMIT="437e5098b9d842890cfd6fd0c75ed5a46ef30bc7"
# That PKGBUILD downloads wvkbd's source from sourcehut but skips the checksum
# (sha512sums=SKIP), so the commit alone doesn't pin what gets built. This is
# the sha512 of its v0.19.4 tarball, read 12-02 (same files as the GitHub
# mirror's v0.19.4): makepkg refuses any other. Update it with the commit.
WVKBD_SRC_SHA512="e9a877eac4913375a3ea160966d0822ed15be540234148ba2638e5b7c19cfa885b962eba260a0f782a762324732454cf48668d85307a748decb198abeb009784"
onscreen_keyboard() {
  local tmp ver deps
  tmp=$(mktemp -d)
  chown "$USER_" "$tmp"
  if ! runuser -u "$USER_" -- env HOME="$HOME_" git clone -q "$AUR/wvkbd-deskintl.git" "$tmp/wvkbd" ||
     { [[ -n $WVKBD_AUR_COMMIT ]] && ! runuser -u "$USER_" -- env HOME="$HOME_" git -C "$tmp/wvkbd" checkout -q "$WVKBD_AUR_COMMIT"; }; then
    warn "could not get wvkbd from the AUR: no on-screen keyboard until the next ./setup.sh"
    rm -rf "$tmp"; return 0
  fi
  if [[ -n $WVKBD_AUR_COMMIT && -n $WVKBD_SRC_SHA512 ]]; then
    runuser -u "$USER_" -- sed -i "s/^sha512sums=('SKIP')\$/sha512sums=('$WVKBD_SRC_SHA512')/" "$tmp/wvkbd/PKGBUILD"
    if ! grep -q "$WVKBD_SRC_SHA512" "$tmp/wvkbd/PKGBUILD"; then
      warn "wvkbd's PKGBUILD changed shape, its source can't be pinned: not built, no on-screen keyboard"
      rm -rf "$tmp"; return 0
    fi
  fi
  ver=$(awk '$1 == "pkgver" {v = $3} $1 == "pkgrel" {r = $3} END {print v "-" r}' "$tmp/wvkbd/.SRCINFO")
  if [[ $(pacman -Q wvkbd-deskintl 2>/dev/null) == "wvkbd-deskintl $ver" ]]; then
    rm -rf "$tmp"; return 0
  fi
  say "On-screen keyboard: building wvkbd-deskintl $ver from the AUR"
  # what it needs to build and run, as the package itself lists it
  deps=$(awk '$1 == "depends" || $1 == "makedepends" {print $3}' "$tmp/wvkbd/.SRCINFO" | sed 's/[<>=].*//')
  # A failed dependency install must not end setup (set -e): it only costs the keyboard.
  # shellcheck disable=SC2086 # one word per package
  if ! pacman -S --needed --noconfirm base-devel $deps >/dev/null; then
    warn "could not install wvkbd's build dependencies: no on-screen keyboard until the next ./setup.sh"
    rm -rf "$tmp"; return 0
  fi
  # the package lands in $tmp whatever the user's makepkg.conf says
  if (cd "$tmp/wvkbd" && runuser -u "$USER_" -- env HOME="$HOME_" PKGDEST="$tmp" PKGEXT=.pkg.tar.zst makepkg --noconfirm); then
    pacman -U --noconfirm "$tmp"/wvkbd-deskintl-"$ver"-*.pkg.tar.zst ||
      warn "installing the built wvkbd failed: no on-screen keyboard until the next ./setup.sh"
  else
    warn "building wvkbd failed (see above): no on-screen keyboard until the next ./setup.sh"
  fi
  rm -rf "$tmp"
}

# The pieces only the full profile has: gaming, coding tools, media.
# Steam needs the 32-bit repo (multilib), which Arch ships switched off.
gpu_vendors() {
  local d
  for d in /sys/bus/pci/devices/*; do
    [[ $(cat "$d/class" 2>/dev/null) == 0x03* ]] || continue
    case $(cat "$d/vendor") in 0x10de) echo nvidia ;; 0x1002) echo amd ;; 0x8086) echo intel ;; esac
  done | sort -u
}

full_extras() {
  say "Full profile: gaming, coding tools, media"
  if ! grep -q '^\[multilib\]' /etc/pacman.conf; then
    sed -i '/^#\[multilib\]/,/^#Include/ s/^#//' /etc/pacman.conf
    # a full upgrade, not only -Sy: new package lists with old installed
    # packages is a partial upgrade, which Arch does not support
    pacman -Syu --noconfirm
  fi
  local lib32=(lib32-mesa lib32-vulkan-icd-loader) v known=no
  for v in $(gpu_vendors); do
    case $v in
      # the 32-bit half of whatever install.sh chose: NVIDIA's driver, or
      # nouveau for cards too old for it (nvidia-utils would block nouveau)
      nvidia) known=yes; if pacman -Q nvidia-utils >/dev/null 2>&1; then lib32+=(lib32-nvidia-utils); else lib32+=(lib32-vulkan-nouveau); fi ;;
      amd)    known=yes; lib32+=(lib32-vulkan-radeon) ;;
      intel)  known=yes; lib32+=(lib32-vulkan-intel) ;;
    esac
  done
  # no known GPU (a VM, ...): Mesa's software Vulkan. Without a named driver,
  # Steam's "some Vulkan driver" dependency makes pacman pick NVIDIA's.
  [[ $known == yes ]] || lib32+=(vulkan-swrast lib32-vulkan-swrast)
  pacman -S --needed --noconfirm \
    steam gamemode lib32-gamemode vulkan-icd-loader "${lib32[@]}" \
    clang lua-language-server arduino-language-server arduino-cli gdb \
    pyright bash-language-server shellcheck \
    tree-sitter-bash tree-sitter-python \
    mpv imv ffmpegthumbnailer tumbler \
    noto-fonts-cjk noto-fonts-emoji \
    nodejs npm
  # AppImages and FUSE mounts (restic mount) call fusermount, which only fuse2 ships
  pacman -S --needed --noconfirm fuse2
  # gamemode may raise a game's priority only for members of this group
  usermod -aG gamemode "$USER_"
}

# config/ with the profile's own files (profiles/<name>/config/) laid over it,
# copied into ~/.config by the same script as a by-hand sync
copy_config() {
  say "Config -> $HOME_/.config ($PROFILE profile)"
  runuser -u "$USER_" -- env HOME="$HOME_" bash config/scripts/sync.sh --no-pull --repo="$PWD" --profile="$PROFILE"
}

# Apps hidden from SUPER+D are one list, ~/.config/hopparch/hidden.list (sync seeds it,
# HoppCong edits it). Here: the launcher's own entries, written fresh on every run.
stash_apps() {
  say "Launcher entries: Hidden apps, Games"
  local dir="$HOME_/.local/share/applications" list="$HOME_/.config/hopparch/hidden.list" old app
  runuser -u "$USER_" -- mkdir -p "$dir"
  # Before 12-02 apps were stashed by per-app override files (Hidden=true); sync has
  # already removed the old stashed.list by now. Those apps join hidden.list once.
  grep -l -x '# hopparch-stash' "$dir"/*.desktop 2>/dev/null | while read -r old; do
    grep -qx 'Hidden=true' "$old" || continue
    app=${old##*/}; app=${app%.desktop}
    grep -qx -- "$app" "$list" 2>/dev/null || echo "$app"
  done | runuser -u "$USER_" -- tee -a "$list" >/dev/null || true
  # then ours from the last run go (|| true: grep finding nothing must not stop setup.sh)
  grep -l -x '# hopparch-stash' "$dir"/*.desktop 2>/dev/null | xargs -r rm -f || true
  printf '[Desktop Entry]\n# hopparch-stash\nType=Application\nName=Hidden apps\nIcon=folder\nExec=%s hidden\n' \
    "$HOME_/.config/scripts/launcher.sh" \
    | runuser -u "$USER_" -- tee "$dir/hopparch-hidden.desktop" >/dev/null
  # Steam's games in a list of their own (games.sh); Steam is full profile only
  if [[ $PROFILE == full ]]; then
    printf '[Desktop Entry]\n# hopparch-stash\nType=Application\nName=Games\nIcon=applications-games\nExec=%s\n' \
      "$HOME_/.config/scripts/games.sh" \
      | runuser -u "$USER_" -- tee "$dir/hopparch-games.desktop" >/dev/null
  fi
}

# "Wi-Fi", "Bluetooth"... entries in SUPER+D, all opening settings.sh. Only for
# hardware this machine has, so a desktop gets no Battery entry. Regenerated
# on every run, like the launcher entries above.
settings_entries() {
  say "Settings entries in the launcher"
  local dir="$HOME_/.local/share/applications" name arg
  runuser -u "$USER_" -- mkdir -p "$dir"
  grep -l -x '# hopparch-settings' "$dir"/*.desktop 2>/dev/null | xargs -r rm -f || true
  while IFS=: read -r name arg; do
    printf '[Desktop Entry]\n# hopparch-settings\nType=Application\nName=%s\nIcon=preferences-system\nExec=%s %s\n' \
      "$name" "$HOME_/.config/scripts/settings.sh" "$arg" \
      | runuser -u "$USER_" -- tee "$dir/hopparch-settings-$arg.desktop" >/dev/null
  done < <(bash config/scripts/settings.sh entries)
}

copy_system() {
  say "System files -> /"
  local src mode
  while IFS= read -r -d '' src; do
    # grub-mkconfig only runs executable grub.d scripts (git may drop the x bit)
    mode=644
    [[ -x $src || $src == system/etc/grub.d/* ]] && mode=755
    install -D -m "$mode" "$src" "/${src#system/}"
  done < <(find system -type f -print0)
}

# Settings > Devices: batt prints the battery of the mouse, headset and
# Bluetooth devices (UPower, plus the headset over hidraw). C, built from the
# source copy_system just put in /usr/local/src/hopparch: no binary in git.
device_batteries() {
  say "batt (Settings > Devices)"
  pacman -S --needed --noconfirm base-devel >/dev/null
  if ! cc -O2 -Wall -o /usr/local/bin/batt /usr/local/src/hopparch/batt.c -lsystemd; then
    warn "building batt failed (see above): Settings > Devices stays empty until the next ./setup.sh"
  fi
  # a Logitech Centurion headset also needs a udev rule that hands the user its
  # hidraw node (TAG+="uaccess"); it names one model, so it isn't shipped
}

# Other systems in the boot menu. Windows: GRUB's os-prober, switched on only
# when there is a Windows partition (it slows every menu update a little).
# Another Linux on its own EFI partition: /etc/grub.d/35_hopparch-other
# (system/), always there, silent when there is nothing. The menu itself is
# rebuilt by snapshots() right after this.
# GRUB 2.16's own 31_efi_bootnext would add a "boot this next" entry for every
# firmware boot entry (DVD drive, network boot, ...): switched off, the systems
# above are already listed and the firmware's boot menu key covers the rest. A
# line you set yourself stays.
dual_boot() {
  [[ -f /etc/default/grub ]] || return 0
  grep -q '^GRUB_DISABLE_BOOTNEXT=' /etc/default/grub || echo 'GRUB_DISABLE_BOOTNEXT=true' >>/etc/default/grub
  if lsblk -lno FSTYPE | grep -qixE 'ntfs|bitlocker'; then
    say "Windows found: adding it to the boot menu"
    pacman -S --needed --noconfirm os-prober >/dev/null
    # the package's commented line is switched on; a line you set yourself
    # (either way) stays as it is
    if grep -q '^#GRUB_DISABLE_OS_PROBER=' /etc/default/grub; then
      sed -i 's/^#GRUB_DISABLE_OS_PROBER=.*/GRUB_DISABLE_OS_PROBER=false/' /etc/default/grub
    elif ! grep -q '^GRUB_DISABLE_OS_PROBER=' /etc/default/grub; then
      echo 'GRUB_DISABLE_OS_PROBER=false' >>/etc/default/grub
    fi
  fi
  return 0
}

services() {
  say "Shell + login screen"
  [[ $(getent passwd "$USER_" | cut -d: -f7) == /usr/bin/fish ]] || chsh -s /usr/bin/fish "$USER_"
  systemctl enable greetd.service
  # ssh-agent for every user, started on first use; fish points SSH_AUTH_SOCK
  # at it (config/fish/conf.d/ssh-agent.fish). sshd stays off.
  systemctl --global enable ssh-agent.socket
  # login screen: username already filled in, only the password is asked.
  # tuigreet --remember keeps this file up to date after each login.
  install -d -o greeter -g greeter /var/cache/tuigreet
  if [[ ! -s /var/cache/tuigreet/lastuser ]]; then
    echo "$USER_" >/var/cache/tuigreet/lastuser
    chown greeter:greeter /var/cache/tuigreet/lastuser
  fi

  # power modes (Settings > Power mode); bluetooth only where an adapter exists
  systemctl enable power-profiles-daemon.service
  if booted; then systemctl start power-profiles-daemon.service; fi
  # AMD laptops: if a power profile raises the advertised clock and leaves the
  # cap behind, reload the driver once at boot. Laptops only (the unit checks
  # for a battery too); no-op on Intel and when the cap is already at max.
  if [[ -f /etc/systemd/system/hopparch-cpu-cap.service ]]; then
    chmod 755 /usr/local/lib/hopparch/cpu-cap.sh
    if compgen -G '/sys/class/power_supply/BAT*' >/dev/null; then
      # reenable: moves an older multi-user.target link to graphical.target
      systemctl reenable hopparch-cpu-cap.service
    else
      systemctl disable hopparch-cpu-cap.service 2>/dev/null || true
    fi
  fi
  # NVIDIA laptops: Dynamic Boost (nvidia-powerd) moves watts from the CPU to
  # the GPU when a game needs them (typically +15 W for the GPU).
  # nvidia-utils ships it disabled. Desktops have no such budget to share.
  if pacman -Q nvidia-utils >/dev/null 2>&1 && compgen -G '/sys/class/power_supply/BAT*' >/dev/null; then
    systemctl enable nvidia-powerd.service
    if booted; then systemctl start nvidia-powerd.service || true; fi
  fi
  # Bluetooth only where an adapter exists, and off until it is turned on in
  # Settings > Bluetooth: the adapter stays unpowered at every boot
  if compgen -G '/sys/class/bluetooth/hci*' >/dev/null; then
    pacman -S --needed --noconfirm bluez bluez-utils >/dev/null
    local bt=/etc/bluetooth/main.conf
    if grep -q '^#\?AutoEnable *=' "$bt"; then
      sed -i 's/^#\?AutoEnable *=.*/AutoEnable=false/' "$bt"
    else
      printf '\n[Policy]\nAutoEnable=false\n' >>"$bt"
    fi
    systemctl enable bluetooth.service
    if booted; then systemctl start bluetooth.service; fi
  fi
  return 0
}

# What older hopparch versions installed and this one doesn't: removed on the
# next ./setup.sh, so an updated machine ends up like a fresh install.
leftovers() {
  # the keyboard mouse: a root ydotoold service that could type and click
  # for any program of the user
  if [[ -f /etc/systemd/system/ydotoold.service ]]; then
    say "Removing the keyboard mouse (ydotoold)"
    systemctl disable --now ydotoold.service 2>/dev/null || true
    rm -f /etc/systemd/system/ydotoold.service
    systemctl daemon-reload 2>/dev/null || true
  fi
  if pacman -Q ydotool >/dev/null 2>&1; then
    pacman -Rns --noconfirm ydotool >/dev/null || warn "could not remove ydotool"
  fi
  # the passwordless sudo rule for cpu-cap.sh: nothing gets root without a password
  rm -f /etc/sudoers.d/hopparch-cpu-cap
}

# A second kernel in the boot menu: if a new `linux` breaks the boot, pick
# linux-lts in GRUB. NVIDIA's open driver is prebuilt per kernel, so LTS gets
# its own. grub-mkconfig sorts linux-lts above linux; GRUB_TOP_LEVEL keeps
# linux the default entry (the menu is rebuilt in snapshots()).
lts_kernel() {
  say "Fallback kernel: linux-lts"
  pacman -S --needed --noconfirm linux-lts >/dev/null
  if pacman -Q nvidia-open >/dev/null 2>&1; then
    pacman -S --needed --noconfirm nvidia-open-lts >/dev/null
  fi
  if [[ -f /etc/default/grub ]] && ! grep -q '^GRUB_TOP_LEVEL=' /etc/default/grub; then
    echo 'GRUB_TOP_LEVEL="/boot/vmlinuz-linux"' >>/etc/default/grub
  fi
}

# Upkeep, no daemons: old package files cleaned weekly (paccache keeps the
# last 3 versions), mirror list refreshed weekly (system/etc/xdg/reflector),
# and on a btrfs root every block read against its checksum once a month
# (scrub: finds silent corruption before the file is needed).
# The packaged timers wait a random time after they come due: up to 12 hours
# for reflector, a week for the scrub. A machine that is on a few hours a day
# never gets there (seen on the PC: no mirror refresh in 11 days), so the
# drop-ins in system/etc/systemd/system/*.timer.d cut that to 10 minutes.
# Parallel builds come from system/etc/makepkg.conf.d.
upkeep() {
  say "Upkeep: package cache, mirror list, monthly disk check"
  systemctl enable paccache.timer reflector.timer
  if [[ $(findmnt -no FSTYPE /) == btrfs ]]; then
    systemctl enable btrfs-scrub@-.timer
  fi
}

# Swap is zram (install.sh asks archinstall for it): compressed, in memory.
# zram-generator stops at 4 GB unless told; half of the memory, 16 GB at most,
# leaves room for a big build or a local model before the kernel starts
# killing programs. A size you set yourself stays. The kernel's swap defaults
# assume a slow disk, so system/etc/sysctl.d/99-hopparch.conf holds the values
# for zram; without zram that file is taken out again. The size counts from
# the next boot, the kernel values right away.
zram_swap() {
  local z=/etc/systemd/zram-generator.conf
  if [[ ! -f $z ]]; then
    rm -f /etc/sysctl.d/99-hopparch.conf
    return 0
  fi
  say "Swap: zram up to half of the memory"
  if ! grep -q '^[[:space:]]*zram-size' "$z"; then
    if grep -q '^\[zram0\]' "$z"; then
      sed -i '/^\[zram0\]/a zram-size = min(ram / 2, 16384)' "$z"
    else
      printf '\n[zram0]\nzram-size = min(ram / 2, 16384)\n' >>"$z"
    fi
  fi
  if booted; then sysctl -q --system || true; fi
}

firewall() {
  say "Firewall: block everything incoming, allow outgoing"
  pacman -S --needed --noconfirm ufw >/dev/null
  sed -i -e 's/^DEFAULT_INPUT_POLICY=.*/DEFAULT_INPUT_POLICY="DROP"/' \
         -e 's/^DEFAULT_OUTPUT_POLICY=.*/DEFAULT_OUTPUT_POLICY="ACCEPT"/' /etc/default/ufw
  sed -i 's/^ENABLED=.*/ENABLED=yes/' /etc/ufw/ufw.conf
  systemctl enable ufw.service
  if booted; then ufw --force enable >/dev/null; fi
  return 0
}

# Snapshots of / before and after every pacman run, bootable from the GRUB
# menu. Only for btrfs + GRUB (what install.sh makes). /home is not included:
# rolling back the system never touches your files.
snapshots() {
  if [[ $(findmnt -no FSTYPE /) != btrfs || ! -d /boot/grub ]]; then
    say "Snapshots: skipped (needs btrfs + GRUB)"
    return 0
  fi
  say "Snapshots: before/after each update, in the boot menu"
  pacman -S --needed --noconfirm snapper snap-pac grub-btrfs >/dev/null

  if [[ ! -f /etc/snapper/configs/root ]]; then
    # --no-dbus: works inside install.sh's chroot too
    snapper --no-dbus -c root create-config /
  fi
  # no hourly snapshots; keep the last 10 (= 5 updates, before + after)
  snapper --no-dbus -c root set-config TIMELINE_CREATE=no NUMBER_LIMIT=10 NUMBER_LIMIT_IMPORTANT=5
  systemctl enable snapper-cleanup.timer

  # booting an old snapshot: it's read-only, this hook lays a RAM overlay on
  # top so the system can start normally
  if ! grep -q '^HOOKS=.*grub-btrfs-overlayfs' /etc/mkinitcpio.conf; then
    sed -i 's/^HOOKS=(\(.*\))/HOOKS=(\1 grub-btrfs-overlayfs)/' /etc/mkinitcpio.conf
    mkinitcpio -P >/dev/null
  fi

  # snap-pac snapshots every install. The menu has to list that snapshot,
  # or GRUB cannot boot it. grub-mkconfig walks every EFI entry, so this
  # hook is slow on purpose. "zzz" sorts after snap-pac's own hook.
  mkdir -p /etc/pacman.d/hooks
  cat >/etc/pacman.d/hooks/zzz-hopparch-grub-snapshots.hook <<'EOF'
[Trigger]
Operation = Install
Operation = Upgrade
Operation = Remove
Type = Package
Target = *

[Action]
Description = Adding the new snapshots to the boot menu (hopparch)
When = PostTransaction
Exec = /usr/bin/grub-mkconfig -o /boot/grub/grub.cfg
Depends = grub
EOF
  grub-mkconfig -o /boot/grub/grub.cfg >/dev/null 2>&1 || die "grub-mkconfig failed (boot menu not updated)"
  return 0
}



packages
mullvad_vpn
onscreen_keyboard
[[ $PROFILE == full ]] && full_extras
copy_config
stash_apps
settings_entries
copy_system
device_batteries
services
leftovers
lts_kernel
upkeep
zram_swap
firewall
dual_boot
snapshots
say "Done. Log out and back in (or reboot): running apps keep the old config until then."
