/* Unit tests for the hoppix core and bot: make test */
#define HOPPIX_NO_MAIN
#include "../hoppix.c"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void blank(hx_game *g)
{
    hx_init(g, 1, 0);
    memset(g->well, 0, sizeof g->well);
    hx_take_events(g);
}

static void finish_clear(hx_game *g)
{
    for (int i = 0; i < HX_CLEAR_TICKS && g->state == HX_CLEARING; i++) hx_tick(g);
}

static void fill_row(hx_game *g, int y, int gap_from, int gap_to)
{
    for (int x = 0; x < HX_W; x++) g->well[y][x] = (x >= gap_from && x <= gap_to) ? 0 : 1;
}

static void test_fits(void)
{
    hx_game g;
    blank(&g);
    hx_piece i = { HX_I, 0, 0, 0 };
    CHECK(hx_fits(&g, i));
    i.x = -1; CHECK(!hx_fits(&g, i));          /* left wall */
    i.x = 6;  CHECK(hx_fits(&g, i));
    i.x = 7;  CHECK(!hx_fits(&g, i));          /* right wall */
    i.x = 0; i.y = 16; CHECK(hx_fits(&g, i));  /* row 17, the floor row */
    i.y = 17; CHECK(!hx_fits(&g, i));          /* below the floor */
    i.y = -2; CHECK(!hx_fits(&g, i));          /* above the roof */
    g.well[1][4] = 1;
    hx_piece j = { HX_I, 0, 3, 0 };
    CHECK(!hx_fits(&g, j));                    /* a filled cell */
}

static void test_clear_shifts(void)
{
    hx_game g;
    blank(&g);
    fill_row(&g, 17, 3, 6);
    g.well[16][0] = 5;                         /* a marker above the full row */
    g.cur = (hx_piece){ HX_I, 0, 3, 16 };
    hx_act(&g, HX_HARD);
    int ev = hx_take_events(&g);
    CHECK(ev & HX_EV_CLEAR);
    CHECK(g.state == HX_CLEARING && g.clear_n == 1 && g.clear_mask == 1u << 17);
    finish_clear(&g);
    CHECK(g.state == HX_PLAYING);
    CHECK(g.well[17][0] == 5);                 /* marker came down a row */
    for (int x = 1; x < HX_W; x++) CHECK(g.well[17][x] == 0);
    for (int x = 0; x < HX_W; x++) CHECK(g.well[16][x] == 0);
    CHECK(g.score == 100 && g.genes == 1);
}

static void test_points(void)
{
    CHECK(hx_points(1, 0, false) == 100);
    CHECK(hx_points(2, 3, false) == 1200);
    CHECK(hx_points(3, 0, false) == 600);
    CHECK(hx_points(4, 0, false) == 1000);
    CHECK(hx_points(4, 2, true) == 4500);      /* back-to-back x1.5 */
    CHECK(hx_points(3, 2, true) == 1800);      /* only 4-row clears chain */
}

static void test_four_rows_and_chain(void)
{
    hx_game g;
    blank(&g);
    for (int y = 14; y < 18; y++) fill_row(&g, y, 9, 9);
    g.cur = (hx_piece){ HX_I, 1, 7, 0 };       /* vertical I, cells in column 9 */
    hx_act(&g, HX_HARD);
    int ev = hx_take_events(&g);
    CHECK(ev & HX_EV_FULL);
    CHECK(!(ev & HX_EV_CHAIN));
    CHECK(g.score == 1000 + 2 * 14);           /* 4 rows + hard drop 14 rows x2 */
    finish_clear(&g);
    for (int y = 14; y < 18; y++) fill_row(&g, y, 9, 9);
    g.cur = (hx_piece){ HX_I, 1, 7, 0 };
    uint32_t before = g.score;
    hx_act(&g, HX_HARD);
    ev = hx_take_events(&g);
    CHECK(ev & HX_EV_CHAIN);
    CHECK(g.score - before == 1500 + 2 * 14);
}

static void test_level_and_win(void)
{
    hx_game g;
    blank(&g);
    g.genes = 9;
    fill_row(&g, 17, 3, 6);
    g.cur = (hx_piece){ HX_I, 0, 3, 16 };
    hx_act(&g, HX_HARD);
    int ev = hx_take_events(&g);
    CHECK(ev & HX_EV_LEVEL);
    CHECK(g.level == 1);
    CHECK(hx_gravity(1) < hx_gravity(0));
    CHECK(hx_gravity(30) == 1);
    finish_clear(&g);
    g.genes = HX_WIN_GENES - 1;
    fill_row(&g, 17, 3, 6);
    g.cur = (hx_piece){ HX_I, 0, 3, 16 };
    hx_act(&g, HX_HARD);
    ev = hx_take_events(&g);
    CHECK(ev & HX_EV_WIN);
    CHECK(g.won);
    finish_clear(&g);
    fill_row(&g, 17, 3, 6);
    g.cur = (hx_piece){ HX_I, 0, 3, 16 };
    hx_act(&g, HX_HARD);
    CHECK(!(hx_take_events(&g) & HX_EV_WIN)); /* the win comes once */
}

static void test_bag(void)
{
    hx_game g;
    memset(&g, 0, sizeof g);
    g.rng = 12345;
    for (int round = 0; round < 50; round++) {
        int seen = 0;
        for (int i = 0; i < HX_SHAPES; i++) seen |= 1 << hx_deal(&g);
        CHECK(seen == (1 << HX_SHAPES) - 1);   /* each shape once per bag */
    }
}

static void test_rotation_tables(void)
{
    for (int s = 0; s < HX_SHAPES; s++)
        for (int r = 0; r < 4; r++) {
            const hx_cell *c = hx_cells(s, r);
            for (int i = 0; i < 4; i++) {
                CHECK(c[i].x >= 0 && c[i].x < 4 && c[i].y >= 0 && c[i].y < 4);
                for (int j = i + 1; j < 4; j++) CHECK(c[i].x != c[j].x || c[i].y != c[j].y);
            }
        }
}

static void test_wall_kick(void)
{
    hx_game g;
    blank(&g);
    g.cur = (hx_piece){ HX_I, 1, -2, 5 };      /* vertical I against the left wall */
    CHECK(hx_fits(&g, g.cur));
    hx_act(&g, HX_CW);
    CHECK(g.cur.rot == 2 && g.cur.x == 0);     /* kicked 2 right */
}

static void test_lock_delay(void)
{
    hx_game g;
    blank(&g);
    g.cur = (hx_piece){ HX_O, 0, 3, 16 };      /* resting on the floor */
    uint32_t p = g.pieces;
    for (int i = 0; i < HX_LOCK_TICKS - 1; i++) hx_tick(&g);
    CHECK(g.pieces == p);                      /* not yet */
    hx_act(&g, HX_LEFT);                       /* a move restarts the delay */
    for (int i = 0; i < HX_LOCK_TICKS - 1; i++) hx_tick(&g);
    CHECK(g.pieces == p);
    hx_tick(&g);
    CHECK(g.pieces == p + 1);                  /* locked, next piece spawned */
    CHECK(g.well[17][3] && g.well[17][4]);
}

static void test_soft_drop(void)
{
    hx_game g;
    blank(&g);
    g.cur = (hx_piece){ HX_O, 0, 3, 0 };
    hx_act(&g, HX_SOFT);
    CHECK(g.cur.y == 1 && g.score == 1);
}

static void test_game_over(void)
{
    hx_game g;
    blank(&g);
    for (int x = 3; x <= 6; x++) g.well[0][x] = g.well[1][x] = 1;
    g.cur = (hx_piece){ HX_O, 0, -1, 0 };      /* cells in columns 0-1 */
    hx_act(&g, HX_HARD);
    CHECK(g.state == HX_OVER);
    CHECK(hx_take_events(&g) & HX_EV_OVER);
    hx_act(&g, HX_LEFT);                       /* ignored once over */
    hx_tick(&g);
    CHECK(g.state == HX_OVER);
}

/* the bot has to beat it: heal the cell at demo speed */
static void test_bot_wins(void)
{
    for (uint32_t seed = 1; seed <= 5; seed++) {
        hx_game g;
        hx_bot b;
        hx_init(&g, seed, 0);
        memset(&b, 0, sizeof b);
        long t = 0;
        while (g.state != HX_OVER && !g.won && t < 200000) {
            bot_step(&b, &g, hx_gravity(g.level) >= 8 ? 4 : 1);
            hx_tick(&g);
            t++;
        }
        CHECK(g.won);
    }
}

int main(void)
{
    test_fits();
    test_clear_shifts();
    test_points();
    test_four_rows_and_chain();
    test_level_and_win();
    test_bag();
    test_rotation_tables();
    test_wall_kick();
    test_lock_delay();
    test_soft_drop();
    test_game_over();
    test_bot_wins();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
