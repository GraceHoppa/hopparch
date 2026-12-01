# HOPPIX

A falling-block puzzle for the terminal. One C file, plain ASCII, no libraries.
Runs in any Linux terminal, on the bare console, over SSH, on a Raspberry Pi.

![Hoppix gameplay: the demo bot fitting DNA fragments into strands](docs/gameplay.gif)

> A cell, somewhere. Its DNA is breaking faster than it can mend itself.
> You are HOPPIX, a repair machine smaller than a virus. Fit the broken pieces
> together: every whole strand is a gene saved. **Save 100 genes and the cell is
> healed.** Let the damage reach the membrane and the cell is lost.

## Install

One line, on any Linux or Unix-like system with a C compiler:

```sh
curl -fsSL https://raw.githubusercontent.com/GraceHoppa/hopparch/main/extras/hoppix/install.sh | sh
```

It downloads `hoppix.c` from this repo, compiles it on your machine, and puts the game
in `~/.local/bin` (Termux: `$PREFIX/bin`). Then type `hoppix`. No root, nothing
outside your home. Run the same line again to update. If the compiler is missing, it
stops and prints the command that gets one.

### Your system

Get a compiler first (and `curl`, where it says so), then run the line above.

| System | First | Checked |
|---|---|---|
| Arch Linux, hopparch, Manjaro, EndeavourOS | `sudo pacman -S --needed gcc` (hopparch has it) | yes, gcc 16 and clang |
| Raspberry Pi OS, Debian, Ubuntu, Mint, Pop!_OS | `sudo apt install gcc curl` | not yet |
| Fedora, RHEL, Rocky, Alma | `sudo dnf install gcc` | not yet |
| openSUSE | `sudo zypper install gcc` | not yet |
| Alpine (musl) | `sudo apk add gcc musl-dev` (busybox `wget` downloads) | yes, Alpine 3.24, gcc 15 |
| Void | `sudo xbps-install gcc curl` | not yet |
| Gentoo | gcc is already there | not yet |
| NixOS | `nix-shell -p gcc curl`, then the line inside it | not yet |
| Android, Termux | `pkg install clang curl` | not yet |
| Windows | WSL only: `wsl --install`, then the Ubuntu line inside it. A native Windows compiler stops with an error, on purpose | not yet |
| ChromeOS, Linux development environment | `sudo apt install gcc curl` (it's Debian) | not yet |
| macOS | `xcode-select --install` | not yet |
| FreeBSD | `cc` is already there; the script uses `fetch` | not yet |

"Checked" means built and played with the installer here; the rest use the same
POSIX calls and should work. Tell us if one doesn't.

Phones (Termux) and small windows: the game needs 40 columns by 21 rows. Pinch to
zoom out, or turn the phone sideways. Termux's extra-keys row has the arrows.

### By hand

It's one file, so anything that can compile C can build it:

```sh
curl -LO https://raw.githubusercontent.com/GraceHoppa/hopparch/main/extras/hoppix/hoppix.c
cc -O2 -o hoppix hoppix.c
./hoppix
```

From a clone of this repo: `sh extras/hoppix/install.sh` builds the copy next to it.

### Remove

```sh
rm ~/.local/bin/hoppix          # Termux: rm $PREFIX/bin/hoppix
rm -r ~/.local/share/hoppix     # the high scores
```

The screen is 40x21 characters, so an 80x24 terminal or the Linux console
(Ctrl+Alt+F3, no desktop needed) fits it with room to spare. Smaller, and the
game pauses: make the window bigger, then press P.

## Keys

| | |
|---|---|
| Left / Right (or A D, H L) | move |
| Up, X (or W, K) | turn clockwise |
| Z | turn back |
| Down (or S, J) | soft drop, +1 a row |
| Space | hard drop, +2 a row |
| P or Esc | pause |
| Q | end the game |
| Ctrl+C | quit |

On the title screen: Enter plays, S shows the scores, C the credits, D a demo.
Leave the title alone for 15 seconds and the demo plays by itself.

## Rules

- A well 10 wide and 18 tall. Seven shapes, each 4 cells. The next one shows on the right.
- Shapes come in bags of seven: every shape once, in a shuffled order, so a long
  wait for the straight one can't happen.
- A shape that lands can still slide or turn for half a second. Each move restarts
  that, up to 15 times.
- A turn against a wall or a block tries again 1 or 2 cells to the side.
- Full rows clear. Clearing several at once pays more:

  | Rows at once | 1 | 2 | 3 | 4 | 4 after a 4 |
  |---|---|---|---|---|---|
  | Points x (level + 1) | 100 | 300 | 600 | 1000 | 1500 |

- Every 10 rows: next level, faster fall. Level 0 drops a row every 0.8 s; level
  21 and up, every frame.
- 100 rows heal the cell. You can stop there or keep going for score.
- The best five scores stay in `~/.local/share/hoppix/scores`, with 3-letter names.

![The intro and the title screen](docs/intro.gif)

## Options

```
--level N    start at level 0-20
--no-intro   straight to the title
--quiet      no terminal bell on a 4-row clear
--demo       watch the computer play
--seed N     the same pieces every time
```

`NO_COLOR=1 ./hoppix` turns the colours off.

## The demo player

The demo is a bot inside the game. For each new shape it tries every turn and
every column, scores the well it would leave behind (total height, covered holes,
how jagged the top is, rows cleared), and walks the piece there one key at a time.
At the speed it plays in the demo, it heals the cell in about two and a half
minutes on every seed the tests try.

![The bot saves the 100th gene](docs/win.gif)

## Inside

One file, in this order:

- **core**: the rules. Plain C11, no `malloc`, no floats, no I/O, fixed-size
  arrays. The well is `uint8_t well[18][10]`; each shape's four turns are
  lookup tables. It would run on a microcontroller unchanged.
- **bot**: the demo player above.
- **screen**: a 40x21 buffer of characters and colours.
- **terminal**: raw mode through `termios`, ANSI escape codes. Each frame sends only
  the cells that changed, so it stays light over SSH and on slow boards.
- **screens**: intro, title, game, pause, win, game over, names, scores, credits.

Timing is a fixed 60 ticks a second on `CLOCK_MONOTONIC`, with `select()` waiting
for keys in between. Colours are the 16 basic ones, which the Linux console
draws too.

From this folder:

```sh
make          # ./hoppix with all warnings as errors
make test     # unit tests under AddressSanitizer + UBSan, the bot must heal the cell
make gif      # re-record docs/*.gif (python3, ffmpeg, the kbd Terminus font)
```

`./hoppix --headless --demo --seed 1` runs the bot without a terminal, as fast as
the machine goes, and prints how the run ended.

## Credits

Design: GraceHoppa. Code: Claude (Anthropic).

For **Alexey Pajitnov** (b. 1955), who dreamed up the falling-block puzzle in
Moscow in 1984: a decent man who got the world playing.

Hoppix is not affiliated with Tetris or The Tetris Company. Its name, story,
look and scoring are its own.

MIT licence, see [LICENSE](LICENSE).
