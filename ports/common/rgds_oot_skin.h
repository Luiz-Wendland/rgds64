#ifndef RGDS_OOT_SKIN_H
#define RGDS_OOT_SKIN_H

#include <stdbool.h>
#include <stdint.h>

/* Single render thread, caller-owned framebuffer (640x480, upright 0x00RRGGBB).
 * Initialize the framebuffer with the dimmed frozen game before drawing. */
enum { RGDS_OOT_W = 640, RGDS_OOT_H = 480, RGDS_OOT_TABS = 8 };
enum RgdsOotKey {
    RGDS_OOT_UP, RGDS_OOT_DOWN, RGDS_OOT_LEFT, RGDS_OOT_RIGHT,
    RGDS_OOT_OK, RGDS_OOT_PREV, RGDS_OOT_NEXT, RGDS_OOT_CLOSE
};
enum { RGDS_OOT_CHANGED = 1, RGDS_OOT_CLOSED = 2 };
enum RgdsOotKind {
    RGDS_OOT_INFO, RGDS_OOT_HEADER, RGDS_OOT_ACTION, RGDS_OOT_SWITCH,
    RGDS_OOT_CHOICE, RGDS_OOT_SLIDER
};
enum RgdsOotSlots { RGDS_OOT_NO_SLOTS, RGDS_OOT_SAVE, RGDS_OOT_LOAD };
typedef struct {
    const char *label, *help;
    enum RgdsOotKind kind;
    int *value; /* required for a switch, choice or zero-based slider */
    const char *const *choices; /* max+1 labels for a choice */
    int max, action; /* custom actions start at 3 */
} RgdsOotRow;
typedef struct {
    const char *label;
    const RgdsOotRow *rows;
    unsigned count;
    enum RgdsOotSlots slots;
    const char *help;
} RgdsOotTab;
typedef struct {
    const RgdsOotTab *tabs;
    unsigned tab_count, tab;
    int selected[RGDS_OOT_TABS], top[RGDS_OOT_TABS], tab_scroll;
    bool red, light, dirty, animate, armed;
    double selected_at, wake_at, armed_until;
} RgdsOotMenu;

void rgds_oot_skin_open(RgdsOotMenu *, double ms);
int rgds_oot_skin_key(RgdsOotMenu *, enum RgdsOotKey, double ms);
/* Coordinates in the already drawn 640x480 logical menu. */
int rgds_oot_skin_touch(RgdsOotMenu *, int x, int y, double ms);
bool rgds_oot_skin_dirty(const RgdsOotMenu *, double ms);
void rgds_oot_skin_draw(RgdsOotMenu *, uint32_t *page, double ms);

#endif
