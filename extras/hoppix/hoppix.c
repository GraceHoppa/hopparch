/*
 * HOPPIX: a falling-block puzzle for the terminal.
 *
 * You are HOPPIX, a repair machine inside a dying cell. Broken DNA fragments
 * rain down; fit them into whole strands. Every full strand is a gene saved.
 * Save 100 genes and the cell is healed. Let the damage reach the membrane
 * and the cell is lost.
 *
 *   cc -O2 -o hoppix hoppix.c && ./hoppix          (./hoppix --help)
 *
 * One file, C11 + POSIX, libc only, plain ASCII in 40x21 cells: any Linux
 * terminal, the bare console, over SSH, Arch, a Raspberry Pi.
 * MIT licence (see LICENSE next to this file).
 *
 * Layout: core (the rules; no malloc, no floats, no I/O) -> bot (the demo
 * player) -> screen buffer -> terminal -> scores -> screens -> main.
 */
/* No native Windows build, on purpose: Hoppix lives in a Unix terminal. */
#if defined(_WIN32) || defined(__CYGWIN__)
#error "Hoppix doesn't build on Windows itself. Use WSL: run 'wsl --install' in PowerShell, restart, open Ubuntu, then the install line from the README in there."
#endif

/* glibc, musl and Android: POSIX 2008 + BSD bits (SIGWINCH, TIOCGWINSZ). Not
 * _POSIX_C_SOURCE: on macOS and the BSDs that would hide those two. */
#define _DEFAULT_SOURCE

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define HOPPIX_VERSION "1.0"

/* ================================================================ core */

#define HX_W 10            /* well width in cells */
#define HX_H 18            /* well height */
#define HX_SHAPES 7
#define HX_HZ 60           /* ticks per second */
#define HX_LOCK_TICKS 30   /* a landed piece locks after this long... */
#define HX_LOCK_RESETS 15  /* ...a move or turn restarts it, this many times */
#define HX_CLEAR_TICKS 24  /* the cleared-row animation */
#define HX_WIN_GENES 100   /* genes (rows) that heal the cell */
#define HX_SPAWN_X 3

enum { HX_I, HX_O, HX_T, HX_S, HX_Z, HX_J, HX_L };
enum { HX_PLAYING, HX_CLEARING, HX_OVER };
enum { HX_LEFT, HX_RIGHT, HX_CW, HX_CCW, HX_SOFT, HX_HARD };
enum {
    HX_EV_LOCK = 1, HX_EV_CLEAR = 2, HX_EV_LEVEL = 4, HX_EV_FULL = 8,
    HX_EV_CHAIN = 16, HX_EV_OVER = 32, HX_EV_WIN = 64
};

typedef struct { int8_t x, y; } hx_cell;
typedef struct { uint8_t shape, rot; int8_t x, y; } hx_piece;

typedef struct {
    uint8_t well[HX_H][HX_W]; /* 0 empty, else shape + 1 */
    hx_piece cur;
    uint8_t next;
    uint8_t bag[HX_SHAPES], bag_left;
    uint32_t rng;
    uint32_t score, genes, pieces;
    uint8_t level, start_level, state;
    uint8_t fall_t, lock_t, lock_resets;
    uint32_t clear_mask;      /* rows being cleared, bit y */
    uint8_t clear_t, clear_n;
    bool chain;               /* the last clear was 4 rows */
    bool won;
    uint8_t events;           /* HX_EV_* since the last hx_take_events */
} hx_game;

/* Each shape, each rotation (clockwise), its 4 cells in a 4x4 box: lookups,
 * no maths at runtime. */
static const hx_cell SHAPES[HX_SHAPES][4][4] = {
    { /* I */
        {{0,1}, {1,1}, {2,1}, {3,1}}, {{2,0}, {2,1}, {2,2}, {2,3}},
        {{3,2}, {2,2}, {1,2}, {0,2}}, {{1,3}, {1,2}, {1,1}, {1,0}} },
    { /* O */
        {{1,0}, {2,0}, {1,1}, {2,1}}, {{1,0}, {2,0}, {1,1}, {2,1}},
        {{1,0}, {2,0}, {1,1}, {2,1}}, {{1,0}, {2,0}, {1,1}, {2,1}} },
    { /* T */
        {{1,0}, {0,1}, {1,1}, {2,1}}, {{2,1}, {1,0}, {1,1}, {1,2}},
        {{1,2}, {2,1}, {1,1}, {0,1}}, {{0,1}, {1,2}, {1,1}, {1,0}} },
    { /* S */
        {{1,0}, {2,0}, {0,1}, {1,1}}, {{2,1}, {2,2}, {1,0}, {1,1}},
        {{1,2}, {0,2}, {2,1}, {1,1}}, {{0,1}, {0,0}, {1,2}, {1,1}} },
    { /* Z */
        {{0,0}, {1,0}, {1,1}, {2,1}}, {{2,0}, {2,1}, {1,1}, {1,2}},
        {{2,2}, {1,2}, {1,1}, {0,1}}, {{0,2}, {0,1}, {1,1}, {1,0}} },
    { /* J */
        {{0,0}, {0,1}, {1,1}, {2,1}}, {{2,0}, {1,0}, {1,1}, {1,2}},
        {{2,2}, {2,1}, {1,1}, {0,1}}, {{0,2}, {1,2}, {1,1}, {1,0}} },
    { /* L */
        {{2,0}, {0,1}, {1,1}, {2,1}}, {{2,2}, {1,0}, {1,1}, {1,2}},
        {{0,2}, {2,1}, {1,1}, {0,1}}, {{0,0}, {1,2}, {1,1}, {1,0}} },
};

/* ticks per row of fall, by level; 21 and up: 1 */
static const uint8_t GRAVITY[21] = {
    48, 42, 37, 32, 28, 24, 20, 17, 14, 12, 10, 9, 8, 7, 6, 5, 4, 4, 3, 3, 2
};

static const hx_cell *hx_cells(int shape, int rot) { return SHAPES[shape][rot & 3]; }

static int hx_gravity(int level) { return level < 21 ? GRAVITY[level] : 1; }

/* rows 1-4 at once: 100 / 300 / 600 / 1000 x (level + 1); 4 after 4: x1.5 */
static uint32_t hx_points(int rows, int level, bool chain)
{
    static const uint16_t base[5] = { 0, 100, 300, 600, 1000 };
    uint32_t p = (uint32_t)base[rows] * (uint32_t)(level + 1);
    return rows == 4 && chain ? p * 3 / 2 : p;
}

static bool hx_fits(const hx_game *g, hx_piece p)
{
    const hx_cell *c = hx_cells(p.shape, p.rot);
    for (int i = 0; i < 4; i++) {
        int x = p.x + c[i].x, y = p.y + c[i].y;
        if (x < 0 || x >= HX_W || y < 0 || y >= HX_H || g->well[y][x]) return false;
    }
    return true;
}

static uint32_t hx_rand(hx_game *g)
{
    uint32_t x = g->rng; /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return g->rng = x;
}

/* 7-bag: every shape once per 7 pieces, in shuffled order */
static int hx_deal(hx_game *g)
{
    if (!g->bag_left) {
        for (int i = 0; i < HX_SHAPES; i++) g->bag[i] = (uint8_t)i;
        for (int i = HX_SHAPES - 1; i > 0; i--) {
            int j = (int)(hx_rand(g) % (uint32_t)(i + 1));
            uint8_t t = g->bag[i]; g->bag[i] = g->bag[j]; g->bag[j] = t;
        }
        g->bag_left = HX_SHAPES;
    }
    return g->bag[--g->bag_left];
}

static void hx_spawn(hx_game *g)
{
    g->cur.shape = g->next;
    g->cur.rot = 0;
    g->cur.x = HX_SPAWN_X;
    g->cur.y = 0;
    g->next = (uint8_t)hx_deal(g);
    g->fall_t = g->lock_t = g->lock_resets = 0;
    g->pieces++;
    if (!hx_fits(g, g->cur)) {
        g->state = HX_OVER;
        g->events |= HX_EV_OVER;
    }
}

static void hx_init(hx_game *g, uint32_t seed, int start_level)
{
    memset(g, 0, sizeof *g);
    g->rng = seed ? seed : 0x2545F491u;
    g->level = g->start_level = (uint8_t)start_level;
    g->next = (uint8_t)hx_deal(g);
    hx_spawn(g);
}

static bool hx_can_fall(const hx_game *g)
{
    hx_piece p = g->cur;
    p.y++;
    return hx_fits(g, p);
}

static bool hx_shift(hx_game *g, int dx, int dy, int drot)
{
    hx_piece p = g->cur;
    p.x = (int8_t)(p.x + dx);
    p.y = (int8_t)(p.y + dy);
    p.rot = (uint8_t)((p.rot + drot) & 3);
    if (!hx_fits(g, p)) return false;
    g->cur = p;
    return true;
}

static void hx_lock(hx_game *g)
{
    const hx_cell *c = hx_cells(g->cur.shape, g->cur.rot);
    for (int i = 0; i < 4; i++)
        g->well[g->cur.y + c[i].y][g->cur.x + c[i].x] = (uint8_t)(g->cur.shape + 1);
    g->events |= HX_EV_LOCK;

    uint32_t mask = 0;
    int n = 0;
    for (int y = 0; y < HX_H; y++) {
        int x = 0;
        while (x < HX_W && g->well[y][x]) x++;
        if (x == HX_W) { mask |= 1u << y; n++; }
    }
    if (!n) { hx_spawn(g); return; }

    bool chain = n == 4 && g->chain;
    g->score += hx_points(n, g->level, chain);
    g->chain = n == 4;
    g->events |= HX_EV_CLEAR;
    if (n == 4) g->events |= chain ? HX_EV_CHAIN : HX_EV_FULL;
    g->genes += (uint32_t)n;
    uint32_t lvl = g->start_level + g->genes / 10;
    if (lvl > 99) lvl = 99;
    if (lvl > g->level) { g->level = (uint8_t)lvl; g->events |= HX_EV_LEVEL; }
    if (!g->won && g->genes >= HX_WIN_GENES) { g->won = true; g->events |= HX_EV_WIN; }
    g->state = HX_CLEARING;
    g->clear_mask = mask;
    g->clear_n = (uint8_t)n;
    g->clear_t = HX_CLEAR_TICKS;
}

static void hx_collapse(hx_game *g)
{
    int dst = HX_H - 1;
    for (int src = HX_H - 1; src >= 0; src--) {
        if (g->clear_mask & (1u << src)) continue;
        if (dst != src) memcpy(g->well[dst], g->well[src], HX_W);
        dst--;
    }
    for (; dst >= 0; dst--) memset(g->well[dst], 0, HX_W);
    g->clear_mask = 0;
    g->clear_n = 0;
}

/* a player action; ignored unless a piece is in play */
static void hx_act(hx_game *g, int a)
{
    if (g->state != HX_PLAYING) return;
    bool grounded = !hx_can_fall(g), ok = false;
    switch (a) {
    case HX_LEFT:  ok = hx_shift(g, -1, 0, 0); break;
    case HX_RIGHT: ok = hx_shift(g, 1, 0, 0); break;
    case HX_CW:
    case HX_CCW: {
        /* blocked turn: try it 1 or 2 cells sideways (a wall kick) */
        static const int8_t kick[5] = { 0, -1, 1, -2, 2 };
        int d = a == HX_CW ? 1 : 3;
        for (int i = 0; i < 5 && !ok; i++) ok = hx_shift(g, kick[i], 0, d);
        break;
    }
    case HX_SOFT:
        if (hx_can_fall(g)) { g->cur.y++; g->score += 1; g->fall_t = 0; }
        else hx_lock(g);
        return;
    case HX_HARD:
        while (hx_can_fall(g)) { g->cur.y++; g->score += 2; }
        hx_lock(g);
        return;
    default:
        return;
    }
    if (ok && (grounded || !hx_can_fall(g)) && g->lock_resets < HX_LOCK_RESETS) {
        g->lock_t = 0;
        g->lock_resets++;
    }
}

/* one tick of time: gravity, lock delay, the clear animation */
static void hx_tick(hx_game *g)
{
    if (g->state == HX_CLEARING) {
        if (--g->clear_t == 0) {
            hx_collapse(g);
            g->state = HX_PLAYING;
            hx_spawn(g);
        }
        return;
    }
    if (g->state != HX_PLAYING) return;
    if (hx_can_fall(g)) {
        g->lock_t = 0;
        if (++g->fall_t >= hx_gravity(g->level)) { g->fall_t = 0; g->cur.y++; }
    } else if (++g->lock_t >= HX_LOCK_TICKS) {
        hx_lock(g);
    }
}

static int hx_take_events(hx_game *g)
{
    int e = g->events;
    g->events = 0;
    return e;
}

/* ================================================================ bot */
/* The demo player: tries every turn and column, scores the well it would
 * leave (height, holes, bumps, rows cleared), then walks the piece there. */

typedef struct { uint32_t piece; uint8_t rot; int8_t x; int wait; } hx_bot;

static long bot_score(const hx_game *g, hx_piece p)
{
    uint8_t w[HX_H][HX_W];
    memcpy(w, g->well, sizeof w);
    const hx_cell *c = hx_cells(p.shape, p.rot);
    for (int i = 0; i < 4; i++) w[p.y + c[i].y][p.x + c[i].x] = 1;

    int lines = 0, dst = HX_H - 1;
    for (int src = HX_H - 1; src >= 0; src--) {
        int n = 0;
        for (int x = 0; x < HX_W; x++) n += w[src][x] != 0;
        if (n == HX_W) { lines++; continue; }
        if (dst != src) memcpy(w[dst], w[src], HX_W);
        dst--;
    }
    for (; dst >= 0; dst--) memset(w[dst], 0, HX_W);

    int agg = 0, holes = 0, bump = 0, prev = -1;
    for (int x = 0; x < HX_W; x++) {
        int y = 0;
        while (y < HX_H && !w[y][x]) y++;
        int h = HX_H - y;
        for (int yy = y + 1; yy < HX_H; yy++) holes += !w[yy][x];
        agg += h;
        if (prev >= 0) bump += abs(h - prev);
        prev = h;
    }
    return -510L * agg + 761L * lines - 357L * holes - 184L * bump;
}

static void bot_plan(hx_bot *b, const hx_game *g)
{
    long best = LONG_MIN;
    b->rot = g->cur.rot;
    b->x = g->cur.x;
    for (int r = 0; r < 4; r++)
        for (int x = -2; x < HX_W; x++) {
            hx_piece p = { g->cur.shape, (uint8_t)r, (int8_t)x, g->cur.y };
            if (!hx_fits(g, p)) continue;
            for (;;) {
                hx_piece q = p;
                q.y++;
                if (!hx_fits(g, q)) break;
                p = q;
            }
            long s = bot_score(g, p);
            if (s > best) { best = s; b->rot = (uint8_t)r; b->x = (int8_t)x; }
        }
    b->piece = g->pieces;
}

/* call once per tick before hx_tick; delay = ticks between key presses */
static void bot_step(hx_bot *b, hx_game *g, int delay)
{
    if (g->state != HX_PLAYING) return;
    if (b->piece != g->pieces) { bot_plan(b, g); b->wait = delay * 2; }
    if (b->wait > 0) { b->wait--; return; }
    b->wait = delay;
    hx_piece before = g->cur;
    if (g->cur.rot != b->rot)
        hx_act(g, ((b->rot - g->cur.rot) & 3) == 3 ? HX_CCW : HX_CW);
    else if (g->cur.x < b->x)
        hx_act(g, HX_RIGHT);
    else if (g->cur.x > b->x)
        hx_act(g, HX_LEFT);
    else {
        hx_act(g, HX_HARD);
        return;
    }
    /* the way is blocked: drop it where it is */
    if (g->state == HX_PLAYING && g->cur.rot == before.rot && g->cur.x == before.x)
        hx_act(g, HX_HARD);
}

#ifndef HOPPIX_CORE_ONLY

/* ================================================================ screen buffer */

#define FB_W 40
#define FB_H 21
enum { BLACK, RED, GREEN, YELLOW, BLUE, MAGENTA, CYAN, WHITE, BRIGHT = 8 };

typedef struct { char ch; uint8_t at; } fb_cell; /* at: colour 0-7, + BRIGHT */
static fb_cell fb[FB_H][FB_W], shown[FB_H][FB_W];

static void fb_clear(void)
{
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) fb[y][x] = (fb_cell){ ' ', WHITE };
}

static void put(int x, int y, int at, const char *s)
{
    if (y < 0 || y >= FB_H) return;
    for (; *s; s++, x++)
        if (x >= 0 && x < FB_W) { fb[y][x].ch = *s; fb[y][x].at = (uint8_t)at; }
}

static void putf(int x, int y, int at, const char *fmt, ...)
{
    char b[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    put(x, y, at, b);
}

/* centred in [x0, x0 + w) */
static void put_mid(int x0, int w, int y, int at, const char *s)
{
    put(x0 + (w - (int)strlen(s)) / 2, y, at, s);
}

/* ================================================================ terminal */

static struct termios orig_tio;
static bool raw_on, use_color = true, full_redraw = true, too_small;
static int term_w = 80, term_h = 24;
static volatile sig_atomic_t sig_quit, sig_winch, sig_cont;
static char outb[1 << 15];
static size_t outn;

static void out_flush(void)
{
    size_t o = 0;
    while (o < outn) {
        ssize_t w = write(STDOUT_FILENO, outb + o, outn - o);
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
        o += (size_t)w;
    }
    outn = 0;
}

static void out_s(const char *s)
{
    size_t n = strlen(s);
    if (outn + n > sizeof outb) out_flush();
    memcpy(outb + outn, s, n);
    outn += n;
}

static void term_size(void)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row) {
        term_w = ws.ws_col;
        term_h = ws.ws_row;
    }
    full_redraw = true;
}

static void term_raw(void)
{
    struct termios t = orig_tio;
    t.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    t.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN | ISIG);
    t.c_cflag |= CS8;
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &t);
    out_s("\033[?1049h\033[?25l\033[2J");
    out_flush();
    raw_on = true;
    full_redraw = true;
}

static void term_restore(void)
{
    if (!raw_on) return;
    out_s("\033[0m\033[?25h\033[?1049l");
    out_flush();
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_tio);
    raw_on = false;
}

static void on_signal(int s)
{
    if (s == SIGWINCH) sig_winch = 1;
    else if (s == SIGCONT) sig_cont = 1;
    else sig_quit = 1;
}

/* draw what changed since the last frame */
static void render(void)
{
    char b[32];
    if (term_w < FB_W || term_h < FB_H) {
        if (!too_small || full_redraw) {
            out_s("\033[0m\033[2J\033[H");
            snprintf(b, sizeof b, "hoppix needs %dx%d", FB_W, FB_H);
            out_s(b);
            too_small = true;
            full_redraw = false;
            out_flush();
        }
        return;
    }
    if (too_small) { too_small = false; full_redraw = true; }
    int ox = (term_w - FB_W) / 2, oy = (term_h - FB_H) / 2;
    if (full_redraw) out_s("\033[0m\033[2J");
    int at = -1, cx = -1, cy = -1;
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            fb_cell c = fb[y][x];
            if (!full_redraw && c.ch == shown[y][x].ch && c.at == shown[y][x].at) continue;
            if (y != cy || x != cx) {
                snprintf(b, sizeof b, "\033[%d;%dH", oy + y + 1, ox + x + 1);
                out_s(b);
            }
            if (use_color && c.at != at) {
                snprintf(b, sizeof b, "\033[0;%s3%dm", c.at & BRIGHT ? "1;" : "", c.at & 7);
                out_s(b);
                at = c.at;
            }
            b[0] = c.ch;
            b[1] = 0;
            out_s(b);
            cx = x + 1;
            cy = y;
            shown[y][x] = c;
        }
    full_redraw = false;
    out_flush();
}

/* keys: ASCII (letters lowercased), or one of these */
enum { K_ENTER = 13, K_BS = 127, K_ESC = 27, K_UP = 256, K_DOWN, K_RIGHT, K_LEFT };

/* an escape sequence cut off at the end of what was read */
static bool esc_cut(const unsigned char *b, size_t n)
{
    size_t i = n;
    while (i > 0 && b[i - 1] != 27) i--;
    if (i == 0) return false;
    if (n - i > 8) return false;
    for (size_t j = i; j < n; j++) {
        unsigned char c = b[j];
        if (j == i && (c == '[' || c == 'O')) continue;
        if (j > i && ((c >= '0' && c <= '9') || c == ';')) continue;
        return false;
    }
    return true;
}

/* wait up to ms for a key: >0 there is one, 0 timeout, <0 error or signal.
 * select, not poll: poll on a terminal is broken on some macOS versions. */
static int wait_key(int ms)
{
    fd_set r;
    FD_ZERO(&r);
    FD_SET(STDIN_FILENO, &r);
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    return select(STDIN_FILENO + 1, &r, NULL, NULL, &tv);
}

static int read_keys(int *keys, int max)
{
    unsigned char b[128];
    size_t n = 0;
    for (int tries = 0; tries < 3; tries++) {
        ssize_t r = read(STDIN_FILENO, b + n, sizeof b - n);
        if (r == 0 && tries == 0) return -1; /* ready but empty: hung up */
        if (r > 0) n += (size_t)r;
        if (n == sizeof b || !esc_cut(b, n)) break;
        if (wait_key(30) <= 0) break;
    }
    int k = 0;
    for (size_t i = 0; i < n && k < max; i++) {
        int c = b[i];
        if (c == 27 && i + 1 < n && (b[i + 1] == '[' || b[i + 1] == 'O')) {
            size_t j = i + 2;
            while (j < n && ((b[j] >= '0' && b[j] <= '9') || b[j] == ';')) j++;
            if (j < n) {
                switch (b[j]) {
                case 'A': keys[k++] = K_UP; break;
                case 'B': keys[k++] = K_DOWN; break;
                case 'C': keys[k++] = K_RIGHT; break;
                case 'D': keys[k++] = K_LEFT; break;
                default: break;
                }
            }
            i = j;
            continue;
        }
        if (c == '\n') c = K_ENTER;
        if (c == 8) c = K_BS;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        keys[k++] = c;
    }
    return k;
}

static int64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

/* ================================================================ scores */

typedef struct { char name[4]; uint32_t score; } hx_hs;
static hx_hs scores[5];
static int nscores;
static char score_path[1024];

static void scores_load(void)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    int len;
    if (x && *x == '/') len = snprintf(score_path, sizeof score_path, "%s/hoppix/scores", x);
    else if (h && *h) len = snprintf(score_path, sizeof score_path, "%s/.local/share/hoppix/scores", h);
    else return;
    /* cut short: it would name some other file, so no saving at all */
    if (len < 0 || (size_t)len >= sizeof score_path) { score_path[0] = 0; return; }
    FILE *f = fopen(score_path, "r");
    if (!f) return;
    char name[4]; /* %3s: 3 letters + NUL */
    unsigned s;
    while (nscores < 5 && fscanf(f, "%3s %u", name, &s) == 2) {
        bool ok = true;
        for (char *p = name; *p; p++) ok &= *p >= 'A' && *p <= 'Z';
        if (!ok) continue;
        snprintf(scores[nscores].name, sizeof scores[nscores].name, "%s", name);
        scores[nscores++].score = s;
    }
    fclose(f);
}

static void scores_save(void)
{
    if (!*score_path) return;
    char dir[1024], tmp[1100];
    snprintf(dir, sizeof dir, "%s", score_path);
    for (char *p = dir + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    snprintf(tmp, sizeof tmp, "%s.tmp", score_path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < nscores; i++) fprintf(f, "%s %u\n", scores[i].name, (unsigned)scores[i].score);
    if (fclose(f) == 0) rename(tmp, score_path);
}

static bool scores_qualify(uint32_t s)
{
    return s > 0 && (nscores < 5 || s > scores[nscores - 1].score);
}

static void scores_add(const char *name, uint32_t s)
{
    int i = nscores < 5 ? nscores++ : 4;
    while (i > 0 && scores[i - 1].score < s) { scores[i] = scores[i - 1]; i--; }
    snprintf(scores[i].name, sizeof scores[i].name, "%s", name);
    scores[i].score = s;
}

/* ================================================================ screens */

enum { SC_INTRO, SC_TITLE, SC_PLAY, SC_WIN, SC_OVER, SC_NAME, SC_SCORES, SC_CREDITS };

static struct {
    bool quiet, no_intro, demo, headless, bot_fast, seeded;
    int level, dump_every;
    uint32_t seed;
    long ticks, dump_from, dump_to;
    const char *dump;
} opt = { .dump_every = 3, .dump_to = LONG_MAX };

static struct {
    int scr, t;          /* screen, ticks spent on it */
    int intro;           /* intro page */
    hx_game g;
    hx_bot b;
    bool demo, paused, from_game, quit;
    const char *msg, *kao;
    int msg_t, games;
    char name[4];
    int name_len;
    long ticks, won_tick, over_tick;
} A = { .won_tick = -1, .over_tick = -1 };

static const char *INTRO[][5] = {
    { "A CELL, SOMEWHERE.", "ITS DNA IS BREAKING", "FASTER THAN IT CAN", "MEND ITSELF.", 0 },
    { "YOU ARE HOPPIX,", "A REPAIR MACHINE", "SMALLER THAN A", "VIRUS.", 0 },
    { "FIT THE BROKEN", "PIECES TOGETHER.", "EVERY WHOLE STRAND", "IS A GENE SAVED.", 0 },
    { "LET THE DAMAGE", "REACH THE ROOF", "AND THE CELL IS", "LOST.", 0 },
    { "CANCER WINS.", 0, 0, 0, 0 },
};
#define N_INTRO 5

static const char *CREDITS[] = {
    "H O P P I X",
    "",
    "design   GRACEHOPPA",
    "code     CLAUDE (ANTHROPIC)",
    "",
    "for ALEXEY PAJITNOV  (b. 1955)",
    "who dreamed up the falling-block",
    "puzzle in Moscow, 1984:",
    "a decent man who got",
    "the world playing.",
    "",
    "Hoppix is not affiliated with",
    "Tetris or The Tetris Company.",
    0
};

/* shape colours: I O T S Z J L */
static const uint8_t SHAPE_AT[HX_SHAPES] = {
    CYAN | BRIGHT, YELLOW | BRIGHT, MAGENTA | BRIGHT, GREEN | BRIGHT,
    RED | BRIGHT, BLUE | BRIGHT, YELLOW
};

static void go(int scr) { A.scr = scr; A.t = 0; }

static void new_game(bool demo)
{
    uint32_t seed;
    if (opt.seeded) seed = opt.seed + (uint32_t)A.games * 7919u;
    else seed = (uint32_t)now_ns() ^ ((uint32_t)getpid() << 16);
    A.games++;
    hx_init(&A.g, seed, opt.level);
    memset(&A.b, 0, sizeof A.b);
    A.demo = demo;
    A.paused = false;
    A.msg = A.kao = NULL;
    A.msg_t = 0;
    go(SC_PLAY);
}

static void say(const char *msg, const char *kao)
{
    A.msg = msg;
    A.kao = kao;
    A.msg_t = 3 * HX_HZ;
}

static void game_over(void)
{
    if (A.over_tick < 0) A.over_tick = A.ticks;
    go(SC_OVER);
}

static void after_over(void)
{
    if (A.demo) { go(SC_TITLE); return; }
    if (scores_qualify(A.g.score)) {
        A.name_len = 0;
        A.name[0] = 0;
        go(SC_NAME);
    } else {
        A.from_game = true;
        go(SC_SCORES);
    }
}

static void next_intro(void)
{
    if (++A.intro >= N_INTRO) go(SC_TITLE);
    else go(SC_INTRO);
}

static void on_key(int k)
{
    if (k == 3) { A.quit = true; return; } /* Ctrl+C */
    switch (A.scr) {
    case SC_INTRO:
        if (k == K_ENTER || k == ' ') next_intro();
        else go(SC_TITLE);
        break;
    case SC_TITLE:
        if (k == K_ENTER || k == ' ') new_game(false);
        else if (k == 's') { A.from_game = false; go(SC_SCORES); }
        else if (k == 'c') go(SC_CREDITS);
        else if (k == 'd') new_game(true);
        else if (k == 'q' || k == K_ESC) A.quit = true;
        break;
    case SC_PLAY:
        if (A.demo) { go(SC_TITLE); break; }
        if (k == 'p' || k == K_ESC) { A.paused = !A.paused; break; }
        if (k == 'q') { game_over(); break; }
        if (A.paused) break;
        switch (k) {
        case K_LEFT: case 'a': case 'h': hx_act(&A.g, HX_LEFT); break;
        case K_RIGHT: case 'd': case 'l': hx_act(&A.g, HX_RIGHT); break;
        case K_DOWN: case 's': case 'j': hx_act(&A.g, HX_SOFT); break;
        case K_UP: case 'x': case 'w': case 'k': hx_act(&A.g, HX_CW); break;
        case 'z': hx_act(&A.g, HX_CCW); break;
        case ' ': hx_act(&A.g, HX_HARD); break;
        default: break;
        }
        break;
    case SC_WIN:
        if (A.t < HX_HZ) break; /* don't skip it by accident */
        if (k == K_ENTER || k == ' ') go(SC_PLAY);
        else if (k == 'q') game_over();
        break;
    case SC_OVER:
        if (A.t > HX_HZ) after_over();
        break;
    case SC_NAME:
        if (k >= 'a' && k <= 'z' && A.name_len < 3) {
            A.name[A.name_len++] = (char)(k - 'a' + 'A');
            A.name[A.name_len] = 0;
        } else if (k == K_BS && A.name_len > 0) {
            A.name[--A.name_len] = 0;
        } else if (k == K_ENTER && A.name_len > 0) {
            scores_add(A.name, A.g.score);
            scores_save();
            A.from_game = true;
            go(SC_SCORES);
        }
        break;
    case SC_SCORES:
        if (A.from_game) { A.from_game = false; go(SC_CREDITS); }
        else go(SC_TITLE);
        break;
    case SC_CREDITS:
        go(SC_TITLE);
        break;
    }
}

static void tick(void)
{
    A.t++;
    switch (A.scr) {
    case SC_INTRO:
        if (A.t >= (A.intro == N_INTRO - 1 ? 3 : 5) * HX_HZ) next_intro();
        break;
    case SC_TITLE:
        if (A.t >= 15 * HX_HZ) new_game(true); /* attract mode */
        break;
    case SC_PLAY: {
        if (A.paused) break;
        if (A.demo) bot_step(&A.b, &A.g, opt.bot_fast ? 0 : (hx_gravity(A.g.level) >= 8 ? 4 : 1));
        hx_tick(&A.g);
        int ev = hx_take_events(&A.g);
        if (A.msg_t > 0) A.msg_t--;
        if (ev & HX_EV_LEVEL) say("MUTATION RATE UP", "(o_o)!");
        if (ev & HX_EV_FULL) say("FULL REPAIR!", "\\(^o^)/");
        if (ev & HX_EV_CHAIN) say("CHAIN REPAIR!", "\\(^O^)/ !!");
        if ((ev & (HX_EV_FULL | HX_EV_CHAIN)) && !opt.quiet && !opt.headless) out_s("\a");
        if (ev & HX_EV_WIN) {
            if (A.won_tick < 0) A.won_tick = A.ticks;
            go(SC_WIN);
        }
        if (ev & HX_EV_OVER) game_over();
        break;
    }
    case SC_WIN:
        if (A.demo && A.t >= 4 * HX_HZ) go(SC_PLAY);
        break;
    case SC_OVER:
        if (A.demo && A.t >= 4 * HX_HZ) {
            if (opt.headless) A.quit = true;
            else go(SC_TITLE);
        }
        break;
    default:
        break;
    }
}

/* ---- drawing */

static void draw_cell(int x, int y, int v)
{
    if (v) put(1 + 2 * x, 1 + y, SHAPE_AT[v - 1], "[]");
    else put(1 + 2 * x, 1 + y, BLUE, " .");
}

static void well_text(int y, int at, const char *s) { put_mid(1, 2 * HX_W, y, at, s); }

static void well_blank(void)
{
    for (int y = 1; y <= HX_H; y++) put(1, y, WHITE, "                    ");
}

static void draw_well(void)
{
    const hx_game *g = &A.g;
    int top = HX_H;
    for (int y = 0; y < HX_H && top == HX_H; y++)
        for (int x = 0; x < HX_W; x++)
            if (g->well[y][x]) { top = y; break; }
    /* the roof is the cell membrane: it pulses red when the damage is near */
    int mat = top < 4 ? ((A.ticks / 15) & 1 ? RED | BRIGHT : RED) : MAGENTA;
    put(0, 0, mat, "~~~~~~~~~~~~~~~~~~~~~~");
    for (int y = 0; y < HX_H; y++) {
        put(0, 1 + y, WHITE, "|");
        put(1 + 2 * HX_W, 1 + y, WHITE, "|");
        for (int x = 0; x < HX_W; x++) draw_cell(x, y, g->well[y][x]);
    }
    put(0, 1 + HX_H, WHITE, "+--------------------+");

    if (g->state == HX_CLEARING) {
        /* a cleared strand zips shut from both ends, flashes, then goes */
        int e = HX_CLEAR_TICKS - g->clear_t, k = e / 3;
        for (int y = 0; y < HX_H; y++) {
            if (!(g->clear_mask & (1u << y))) continue;
            for (int x = 0; x < HX_W; x++) {
                int edge = x < HX_W - 1 - x ? x : HX_W - 1 - x;
                if (k < 5) {
                    if (edge < k + 1) put(1 + 2 * x, 1 + y, WHITE | BRIGHT, "==");
                } else {
                    put(1 + 2 * x, 1 + y, WHITE | BRIGHT, (e / 2) & 1 ? "##" : "  ");
                }
            }
        }
    } else if (g->state == HX_PLAYING) {
        const hx_cell *c = hx_cells(g->cur.shape, g->cur.rot);
        for (int i = 0; i < 4; i++) draw_cell(g->cur.x + c[i].x, g->cur.y + c[i].y, g->cur.shape + 1);
    }
}

static void draw_panel(void)
{
    const hx_game *g = &A.g;
    int x = 24;
    put(x, 1, WHITE | BRIGHT, "SCORE");
    putf(x, 2, YELLOW | BRIGHT, "%u", (unsigned)g->score);
    put(x, 4, WHITE | BRIGHT, "LEVEL");
    putf(x, 5, CYAN | BRIGHT, "%u", (unsigned)g->level);
    put(x, 7, WHITE | BRIGHT, "GENES");
    if (g->won) putf(x, 8, GREEN | BRIGHT, "%u  HEALED", (unsigned)g->genes);
    else putf(x, 8, GREEN | BRIGHT, "%u/%d", (unsigned)g->genes, HX_WIN_GENES);
    put(x, 10, WHITE | BRIGHT, "NEXT");
    const hx_cell *c = hx_cells(g->next, 0);
    for (int i = 0; i < 4; i++) put(x + 2 * c[i].x, 11 + c[i].y, SHAPE_AT[g->next], "[]");
    if (A.msg_t > 0 && A.msg) {
        put(x, 14, ((A.msg_t / 8) & 1) ? CYAN | BRIGHT : WHITE | BRIGHT, A.msg);
        if (A.kao) put(x, 15, YELLOW | BRIGHT, A.kao);
    }
    if (A.demo) {
        put(x, 17, MAGENTA | BRIGHT, "DEMO");
        put(x, 18, WHITE, "any key: title");
    } else {
        put(x, 17, WHITE, "ARROWS move");
        put(x, 18, WHITE, "UP X Z turn");
        put(x, 19, WHITE, "SPACE drop");
        put(x, 20, WHITE, "P pause Q end");
    }
}

static void draw_play(void)
{
    draw_well();
    draw_panel();
    if (A.paused) {
        well_blank();
        well_text(7, WHITE | BRIGHT, "PAUSED");
        well_text(9, YELLOW | BRIGHT, "(-_-) zz");
        well_text(12, WHITE, "P   play on");
        well_text(13, WHITE, "Q   end game");
    }
}

static void draw_win(void)
{
    draw_well();
    draw_panel();
    well_blank();
    well_text(4, GREEN | BRIGHT, "THE CELL IS HEALED.");
    putf(1 + 2, 6, WHITE | BRIGHT, "%d GENES SAVED.", HX_WIN_GENES);
    well_text(8, YELLOW | BRIGHT, "\\(^o^)/");
    if (A.demo) return;
    if (A.t >= HX_HZ) {
        well_text(12, WHITE, "ENTER keep going");
        well_text(13, WHITE, "Q     end here  ");
    }
}

static void draw_over(void)
{
    draw_well();
    draw_panel();
    well_blank();
    if (A.g.won) {
        well_text(5, GREEN | BRIGHT, "THE CELL LIVES ON.");
        well_text(7, WHITE | BRIGHT, "YOU HEALED IT.");
        well_text(9, YELLOW | BRIGHT, "\\(^_^)/");
    } else {
        well_text(5, RED | BRIGHT, "THE CELL IS LOST.");
        well_text(7, RED, "CANCER WINS.");
        well_text(9, YELLOW | BRIGHT, "(x_x)");
    }
    if (!A.demo && A.t > HX_HZ && !((A.t / 30) & 1)) well_text(13, WHITE | BRIGHT, "PRESS ENTER");
}

static void draw_intro(void)
{
    /* typed out, two letters a tick */
    int left = A.t * 2 / 3;
    const char *const *page = INTRO[A.intro];
    int lines = 0;
    while (lines < 5 && page[lines]) lines++;
    int y0 = 10 - lines / 2;
    for (int i = 0; i < lines && left > 0; i++) {
        char b[32];
        int n = (int)strlen(page[i]);
        if (n > left) n = left;
        snprintf(b, sizeof b, "%.*s", n, page[i]);
        int at = A.intro == N_INTRO - 1 ? RED | BRIGHT : WHITE | BRIGHT;
        put((FB_W - (int)strlen(page[i])) / 2, y0 + i, at, b);
        left -= (int)strlen(page[i]);
    }
    put_mid(0, FB_W, 19, BLUE | BRIGHT, "ENTER next   any key skip");
}

static void draw_title(void)
{
    static const char *LOGO[6][5] = {
        { "# #", "# #", "###", "# #", "# #" }, /* H */
        { "###", "# #", "# #", "# #", "###" }, /* O */
        { "###", "# #", "###", "#  ", "#  " }, /* P */
        { "###", "# #", "###", "#  ", "#  " }, /* P */
        { "###", " # ", " # ", " # ", "###" }, /* I */
        { "# #", "# #", " # ", "# #", "# #" }, /* X */
    };
    for (int l = 0; l < 6; l++)
        for (int r = 0; r < 5; r++)
            for (int c = 0; c < 3; c++)
                if (LOGO[l][r][c] == '#') put(6 + l * 5 + c, 2 + r, SHAPE_AT[l], "#");
    /* a double helix, slowly turning */
    static const uint8_t S[16] = { 2, 3, 3, 4, 4, 4, 3, 3, 2, 1, 1, 0, 0, 0, 1, 1 };
    for (int x = 0; x < 32; x++) {
        int y1 = S[(x + A.t / 5) & 15], y2 = 4 - y1, lo = y1 < y2 ? y1 : y2, hi = y1 ^ y2 ^ lo;
        if (!(x & 1))
            for (int y = lo + 1; y < hi; y++) put(4 + x, 9 + y, BLUE | BRIGHT, ":");
        if (y1 == y2) put(4 + x, 9 + y1, WHITE | BRIGHT, "*");
        else {
            put(4 + x, 9 + y1, CYAN | BRIGHT, "o");
            put(4 + x, 9 + y2, MAGENTA | BRIGHT, "o");
        }
    }
    if (!((A.t / 30) & 1)) put_mid(0, FB_W, 15, WHITE | BRIGHT, "PRESS ENTER");
    put_mid(0, FB_W, 17, WHITE, "S scores   C credits");
    put_mid(0, FB_W, 18, WHITE, "D demo     Q quit   ");
    put(FB_W - 4, 20, BLUE, "v" HOPPIX_VERSION);
}

static void draw_name(void)
{
    put_mid(0, FB_W, 5, YELLOW | BRIGHT, "NEW HIGH SCORE");
    char b[32];
    snprintf(b, sizeof b, "%u", (unsigned)A.g.score);
    put_mid(0, FB_W, 7, WHITE | BRIGHT, b);
    snprintf(b, sizeof b, "NAME  %c %c %c",
             A.name_len > 0 ? A.name[0] : '_', A.name_len > 1 ? A.name[1] : '_',
             A.name_len > 2 ? A.name[2] : '_');
    put_mid(0, FB_W, 10, CYAN | BRIGHT, b);
    put_mid(0, FB_W, 14, WHITE, "type 1-3 letters, then ENTER");
}

static void draw_scores(void)
{
    put_mid(0, FB_W, 3, YELLOW | BRIGHT, "BEST REPAIR MACHINES");
    for (int i = 0; i < 5; i++) {
        if (i < nscores) putf(11, 6 + 2 * i, i ? WHITE | BRIGHT : CYAN | BRIGHT, "%d.  %-3s  %9u", i + 1,
                              scores[i].name, (unsigned)scores[i].score);
        else putf(11, 6 + 2 * i, BLUE, "%d.  ---  %9s", i + 1, "-");
    }
    if (!((A.t / 30) & 1)) put_mid(0, FB_W, 18, WHITE | BRIGHT, "PRESS ENTER");
}

static void draw_credits(void)
{
    for (int i = 0; CREDITS[i]; i++)
        put_mid(0, FB_W, 3 + i, i == 0 ? CYAN | BRIGHT : (i >= 5 && i <= 9 ? YELLOW | BRIGHT : WHITE),
                CREDITS[i]);
    if (!((A.t / 30) & 1)) put_mid(0, FB_W, 18, WHITE | BRIGHT, "PRESS ENTER");
}

static void draw(void)
{
    fb_clear();
    switch (A.scr) {
    case SC_INTRO: draw_intro(); break;
    case SC_TITLE: draw_title(); break;
    case SC_PLAY: draw_play(); break;
    case SC_WIN: draw_win(); break;
    case SC_OVER: draw_over(); break;
    case SC_NAME: draw_name(); break;
    case SC_SCORES: draw_scores(); break;
    case SC_CREDITS: draw_credits(); break;
    }
}

/* ================================================================ main */

static void usage(void)
{
    puts("hoppix " HOPPIX_VERSION ": a falling-block puzzle for the terminal\n"
         "\n"
         "  hoppix [--level N] [--no-intro] [--quiet] [--demo] [--seed N]\n"
         "\n"
         "  --level N    start at level 0-20 (faster)\n"
         "  --no-intro   straight to the title\n"
         "  --quiet      no terminal bell on a 4-row clear\n"
         "  --demo       watch the computer play\n"
         "  --seed N     the same pieces every time\n"
         "\n"
         "Keys: arrows/WASD/hjkl move, UP/X/W/K turn, Z turn back, DOWN soft drop,\n"
         "SPACE hard drop, P or Esc pause, Q end the game, Ctrl+C quit.\n"
         "Save 100 genes (rows) to heal the cell. NO_COLOR=1 turns colours off.\n"
         "Scores: $XDG_DATA_HOME/hoppix/scores or ~/.local/share/hoppix/scores.");
}

static long num(const char *s, long lo, long hi, const char *what)
{
    char *end;
    errno = 0;
    long v = s ? strtol(s, &end, 10) : 0;
    if (!s || errno || end == s || *end || v < lo || v > hi) {
        fprintf(stderr, "hoppix: %s wants a number %ld-%ld\n", what, lo, hi);
        exit(2);
    }
    return v;
}

/* 0 .. UINT32_MAX: strtoul, since a 32-bit long (armhf Pi OS) stops at 2^31 - 1 */
static uint32_t seed_num(const char *s)
{
    char *end;
    errno = 0;
    unsigned long v = s && *s >= '0' && *s <= '9' ? strtoul(s, &end, 10) : 0;
    if (!s || !(*s >= '0' && *s <= '9') || errno || *end || v > UINT32_MAX) {
        fprintf(stderr, "hoppix: --seed wants a number 0-%lu\n", (unsigned long)UINT32_MAX);
        exit(2);
    }
    return (uint32_t)v;
}

static void parse_args(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(); exit(0); }
        else if (!strcmp(a, "--version")) { puts("hoppix " HOPPIX_VERSION); exit(0); }
        else if (!strcmp(a, "--level")) { opt.level = (int)num(v, 0, 20, a); i++; }
        else if (!strcmp(a, "--seed")) { opt.seed = seed_num(v); opt.seeded = true; i++; }
        else if (!strcmp(a, "--no-intro")) opt.no_intro = true;
        else if (!strcmp(a, "--quiet")) opt.quiet = true;
        else if (!strcmp(a, "--demo")) opt.demo = true;
        /* for tests and recording: no terminal, as fast as it goes */
        else if (!strcmp(a, "--headless")) opt.headless = true;
        else if (!strcmp(a, "--bot-fast")) opt.bot_fast = true;
        else if (!strcmp(a, "--ticks")) { opt.ticks = num(v, 1, LONG_MAX, a); i++; }
        else if (!strcmp(a, "--dump")) { if (!v) num(v, 0, 0, a); opt.dump = v; i++; }
        else if (!strcmp(a, "--dump-from")) { opt.dump_from = num(v, 0, LONG_MAX, a); i++; }
        else if (!strcmp(a, "--dump-to")) { opt.dump_to = num(v, 0, LONG_MAX, a); i++; }
        else if (!strcmp(a, "--dump-every")) { opt.dump_every = (int)num(v, 1, 600, a); i++; }
        else { fprintf(stderr, "hoppix: unknown option %s (try --help)\n", a); exit(2); }
    }
}

static void start(void)
{
    scores_load();
    go(opt.no_intro ? SC_TITLE : SC_INTRO);
    if (opt.demo) new_game(true);
}

/* no terminal: runs the same screens as fast as it can, can write frames
 * (for GIFs) and prints how the run went */
static int run_headless(void)
{
    FILE *d = NULL;
    if (opt.dump) {
        d = fopen(opt.dump, "wb");
        if (!d) { perror(opt.dump); return 1; }
        fwrite("HXD1", 1, 4, d);
        fputc(FB_W, d);
        fputc(FB_H, d);
    }
    *score_path = 0; /* never touch the real score file */
    while (!A.quit && (!opt.ticks || A.ticks < opt.ticks)) {
        tick();
        A.ticks++;
        if (d && A.ticks >= opt.dump_from && A.ticks <= opt.dump_to && A.ticks % opt.dump_every == 0) {
            draw();
            for (int y = 0; y < FB_H; y++)
                for (int x = 0; x < FB_W; x++) { fputc(fb[y][x].ch, d); fputc(fb[y][x].at, d); }
        }
    }
    if (d) fclose(d);
    printf("ticks %ld score %u genes %u level %u pieces %u won_tick %ld over_tick %ld\n", A.ticks,
           (unsigned)A.g.score, (unsigned)A.g.genes, (unsigned)A.g.level, (unsigned)A.g.pieces,
           A.won_tick, A.over_tick);
    return 0;
}

#ifndef HOPPIX_NO_MAIN
int main(int argc, char **argv)
{
    parse_args(argc, argv);
    const char *nc = getenv("NO_COLOR");
    use_color = !(nc && *nc);
    if (opt.headless) {
        opt.quiet = true;
        start();
        if (opt.no_intro && A.scr == SC_TITLE) A.t = 0;
        scores_load();
        return run_headless();
    }
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        fprintf(stderr, "hoppix: run it in a terminal (try --help)\n");
        return 1;
    }
    tcgetattr(STDIN_FILENO, &orig_tio);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    int sigs[] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGWINCH, SIGCONT };
    for (size_t i = 0; i < sizeof sigs / sizeof *sigs; i++) sigaction(sigs[i], &sa, NULL);
    atexit(term_restore);
    term_raw();
    term_size();
    start();

    const int64_t TICK = 1000000000 / HX_HZ;
    int64_t next = now_ns();
    while (!A.quit && !sig_quit) {
        if (sig_winch) { sig_winch = 0; term_size(); }
        if (sig_cont) { sig_cont = 0; term_raw(); term_size(); }
        int64_t wait = next - now_ns();
        if (wait_key(wait > 0 ? (int)((wait + 999999) / 1000000) : 0) > 0) {
            int keys[128], n = read_keys(keys, 128);
            if (n < 0) break; /* the terminal went away */
            for (int i = 0; i < n && !A.quit; i++) on_key(keys[i]);
        }
        int64_t now = now_ns();
        for (int steps = 0; now >= next && steps < 8; steps++) {
            tick();
            A.ticks++;
            next += TICK;
        }
        if (now - next > TICK * 15) next = now + TICK; /* slept or stalled: don't race */
        if (too_small && A.scr == SC_PLAY && !A.demo) A.paused = true;
        draw();
        render();
    }
    term_restore();
    return 0;
}
#endif /* HOPPIX_NO_MAIN */

#endif /* HOPPIX_CORE_ONLY */
