#ifndef DRV_INPUT_H
#define DRV_INPUT_H

enum {
    KEY_ESC = 27, KEY_BACKSPACE = 8, KEY_TAB = 9, KEY_ENTER = 10,
    KEY_UP = 0x100, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_PGUP, KEY_PGDN, KEY_DELETE, KEY_INSERT,
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
    KEY_SUPER,
};

enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_SUPER = 8 };
enum { EV_NONE, EV_KEY, EV_MOVE, EV_BUTTON, EV_WHEEL };
enum { BTN_LEFT = 1, BTN_RIGHT = 2, BTN_MIDDLE = 4 };

typedef struct {
    int type;
    int key;
    int down;
    int mods;
    int x, y;
    int button;
    int wheel;
    int code;
} Event;

void input_init(int screen_w, int screen_h);
int input_poll(Event *e);
int input_mouse_x(void);
int input_mouse_y(void);
int input_mods(void);
const char *input_pointer_kind(void);

#endif
