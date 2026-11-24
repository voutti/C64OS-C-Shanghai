#include <stdbool.h>
#include <stdio.h>
/* Ignore Oscar64's PETSCII literal prefix in this host-side test. */
#define p
#include "../main.c"
#undef p

static unsigned uploads;
void os_layerpush(struct C64OSLayer *p) {}
void os_markredraw(char i) {}
void os_quitapp(void) {}
bool os_gfx_load(void) { return true; }
void os_gfx_unload(void) {}
void os_gfx_set(const struct C64OSGfxCtx *p) {}
void os_gfx_flags(char f) {}
void os_gfx_bitmap(const char *p) { uploads++; }
void os_alert(void) {}
void c64os_clear_text(char c, char f) {}
void c64os_put_text(char r, char c, char color, const char *s) {}
char c64os_scrcode(char c) { return c & 63; }
void c64os_draw_thunk(void) {}
void c64os_kprnt_thunk(void) {}

int main(void)
{
    unsigned char before[8000], expected[8000];
    available = prepared = true;
    for (unsigned i = 0; i < sizeof(font); i++)
        font[i] = i * 31;
    selected = 0;
    render_bitmap();
    for (unsigned i = 0; i < 288; i++) {
        memcpy(before, bitmap, sizeof(before));
        selected = selected == 143 ? 0 : selected + 1;
        render_bitmap();
        memcpy(expected, bitmap, sizeof(expected));
        selected = selected == 0 ? 143 : selected - 1;
        memcpy(bitmap, before, sizeof(before));
        if (!c64os_key(ACTION_NEXT) ||
            memcmp(bitmap, expected, sizeof(expected))) {
            fprintf(stderr, "Selection %u differs from full render\n", selected);
            return 1;
        }
    }
    if (uploads != 288 || selected != 0)
        return 2;
    puts("PASS: 288 selections match full renders, including occlusion and wraparound");
    return 0;
}
