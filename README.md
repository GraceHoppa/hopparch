# hopparch

[![checks](https://github.com/GraceHoppa/hopparch/actions/workflows/checks.yml/badge.svg)](https://github.com/GraceHoppa/hopparch/actions/workflows/checks.yml)

A keyboard-first Arch Linux desktop. Hyprland, a top bar, and a small set of tools. One script from the Arch ISO. The same config on a laptop or a PC. The driver packages follow the hardware.

## Install

Boot the Arch ISO. Partition the disk yourself with `cfdisk`. One EFI partition, about 1 GB, type **EFI System**. One root partition, type **Linux filesystem**. Next to Windows or another Linux, see below. The script does not create, delete, or wipe partitions. It formats only what you confirm.

Wi-Fi, if the ISO has no ethernet:

```bash
iwctl station wlan0 connect "<network>"
```

Then:

```bash
curl -LO https://raw.githubusercontent.com/GraceHoppa/hopparch/main/install.sh
bash install.sh
```

It prints what it found, asks for a profile, a username, and a password, then shows one summary. Confirm with `y`. archinstall runs from that preset. `setup.sh` installs the desktop. Reboot, unlock the disk if you encrypted it, and log in.

`bash install.sh --review` opens archinstall's menu before installing.

### Next to another system
hopparch needs free disk space for its partitions; the script never shrinks
or deletes anything, you do that first.
- **Windows:** in Windows' Disk Management, *Shrink Volume* on C:. In
  cfdisk make the root partition (+ a /home one if you want). Windows'
  EFI partition can be shared (it is kept, only mounted) if it has 400 MiB
  or more; Windows usually makes 100 MiB ones: then also make a new 1G
  "EFI System" partition and pick that one.
- **Another Linux:** it keeps its own EFI partition; hopparch needs a second
  one (two Linux systems can't share /boot). Shrinking a btrfs partition,
  from the Arch ISO (make a backup first; nothing here is undoable):
  ```
  mount /dev/<its partition> /mnt          # LUKS: cryptsetup open first, mount /dev/mapper/<name>
  btrfs filesystem resize -150G /mnt       # the filesystem gets 150G smaller
  btrfs filesystem show /mnt               # note its new size
  umount /mnt                              # LUKS: cryptsetup close <name>
  cfdisk /dev/<disk>                       # Resize the partition to the new size + 1G of
                                           # slack (LUKS: + another 16M for its header),
                                           # then New: 1G "EFI System" + a "Linux filesystem"
  ```
  The other system shows up in hopparch's boot menu as "Other system".
  hopparch gets its own firmware boot entry, first in the boot order; the
  other system's entry stays, so the firmware's boot menu can start either.

## What the scan installs

| Hardware | Packages |
| --- | --- |
| NVIDIA GTX 16xx, RTX, and newer | `nvidia-open`, `libva-nvidia-driver` |
| Older NVIDIA | `mesa`, `vulkan-nouveau` |
| AMD | `mesa`, `vulkan-radeon` |
| Intel | `mesa`, `vulkan-intel`, `intel-media-driver` |
| Hybrid, screen on the other GPU | also `nvidia-prime` |

A battery, or a portable chassis, marks the machine as a laptop. The package list stays the same. Battery, brightness, and Wi-Fi entries appear only when that hardware exists. Sleep on idle runs only when a battery exists.

## Profiles

Under 6 GB of RAM or under 4 cores, the suggestion is **minimal**. Otherwise it is **full**. You can take the other one.

Both profiles get the desktop, Firefox, the file manager, Neovim, Mullvad, snapshots, the firewall, and `linux-lts` as a second kernel in the boot menu. Bluetooth is installed only with an adapter, and stays off until you turn it on in Settings. **full** also gets Steam, the 32-bit drivers for the GPUs it found, gamemode, the compilers, `mpv`, and `imv`.

Mullvad is installed and left unconfigured: log in and connect in its app. The wallpaper file is not in this repo. Copy a picture to `~/.config/hopparch/wallpaper` after the first login.

## Daily keys

`Super` is the logo key. `Super` + `Shift` + `/` opens the full list.

| Keys | Action |
| --- | --- |
| `Super` + `Return` | Terminal |
| `Super` + `D` | Launcher |
| `Super` + `B` | Browser |
| `Super` + `F` | Files |
| `Super` + `Q` | Close window |
| `Super` + `1`–`9` | Workspace |
| `Ctrl` + `Alt` + `Delete` | System monitor |
| `Super` + `Shift` + `E` | Power menu |
| `Super` + `Shift` + `Esc` | Lock |

## EcoFlow on the bar

Optional. The bar can show an EcoFlow power station: charge, watts in and out, time left. It reads EcoFlow's developer API once a minute and never sends commands. Get an access key and a secret key at developer.ecoflow.com, then write them into the unlocked vault:

```bash
mkdir -p ~/Vault/ecoflow && (umask 077; nvim ~/Vault/ecoflow/keys)
```

```
access=<access key>
secret=<secret key>
sn=<device serial, from the app>
```

Outside Europe add `host=api.ecoflow.com`. With no file, or the vault locked, the module stays hidden. If it shows nothing with the vault open, `~/.config/scripts/ecoflow.sh fields` lists the names your model reports.

## Update

```bash
cd ~/hopparch && git pull && sudo ./setup.sh
```

A file you edited is kept as `<file>.bak-<date>`, then replaced with the repo copy.

## How it's tested

- **`dev/lint.sh`** runs in CI on every push: shellcheck on every script, and every Lua file must parse.
- **`dev/check.sh`** runs in CI on every push, without root. It loads the installer's functions
  with the system commands faked and walks the dangerous paths: 26 checks. For example:
  - an EFI partition that won't mount is refused and nothing is formatted; one that already holds
    files is kept
  - saved Wi-Fi profiles are never deleted or created again; WPA3-only networks get SAE
  - the EcoFlow keys never reach a command line, and the request signature matches EcoFlow's scheme
- **Test VM.** Installs go into a QEMU VM (UEFI) from the Arch ISO before real hardware.
  `dev/vm-check.sh` then reads the VM over SSH: Hyprland running with no config errors, the bar
  and services up, configs that parse, failed services, errors in the log since boot.
- **Real hardware.** It runs daily on my laptop.

## Why it works this way

- **It never partitions.** You make the partitions. The script formats only what you confirm, so
  it can't eat the system next to it.
- **Every update can be undone.** snap-pac takes a snapshot before and after each pacman run, and
  grub-btrfs lists them in the boot menu. After a bad update, boot the snapshot before it.
- **The hardware picks the drivers.** The scan reads the GPUs and the chassis instead of asking, so
  one script fits a laptop and a PC.

## Tree

| Path | Role |
| --- | --- |
| `install.sh` | ISO only. Scan, questions, archinstall, then setup. |
| `setup.sh` | Packages, `config/` into `~/.config`, `system/` into `/`. |
| `config/` | The desktop: Hyprland, bar, terminal, menus. |
| `profiles/` | The **full** and **minimal** overlays. |
| `system/` | greetd, systemd (timers, zram swap values), reflector, makepkg. |
| `dev/` | Checks and the test-VM helpers. Not installed. |
| `extras/hoppix/` | [Hoppix](extras/hoppix/), a falling-block puzzle for the terminal. One C file. |

Your own Hyprland binds and settings go in `~/.config/hypr/local.lua` (plain Lua, the
same `hl.bind` / `hl.config` calls as `hyprland.lua`). hopparch never ships, syncs or
overwrites that file, and it loads last, so it can override anything.
