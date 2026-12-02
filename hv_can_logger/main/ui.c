#include "ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lvgl.h"

#include "app_config.h"
#include "can_bus.h"
#include "can_types.h"
#include "clock.h"
#include "settings.h"

#define TAG "ui"

#define LOG_ROWS        CAN_LOG_RING
#define PAGE_LOG        0
#define PAGE_SEND       1
#define PAGE_FILTER     2
#define PAGE_TIME       3
#define PAGE_COUNT      4
#define PAGE_Y          28
#define PAGE_H          256
#define TAB_Y           284
#define TAB_H           36
#define KP_SEND         0
#define KP_FILTER       1
#define KEY_BS          16
#define KEY_CLR         17
#define KEY_ACTION      18
#define FIELD_ID        (-1)

typedef void (*key_handler_t)(int code);

#define C_BG        lv_color_hex(0x0E1116)
#define C_SURFACE   lv_color_hex(0x171C24)
#define C_SURFACE2  lv_color_hex(0x212833)
#define C_LINE      lv_color_hex(0x313846)
#define C_TEXT      lv_color_hex(0xE7EDF5)
#define C_MUTED     lv_color_hex(0x8E99AB)
#define C_DIM       lv_color_hex(0x5C6573)
#define C_ACCENT    lv_color_hex(0x3DDC97)
#define C_INK       lv_color_hex(0x06281A)
#define C_TX        lv_color_hex(0x8EB7FF)
#define C_WARN      lv_color_hex(0xFFB020)
#define C_OFF       lv_color_hex(0xFF5C73)

static const char *const k_bitrate_text[CAN_BITRATE_COUNT] = {"125k", "250k", "500k", "1M"};
static const char *const k_key_text[18] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C", "D", "E", "F", "BS", "CLR",
};
static const uint8_t k_key_grid[4][4] = {
    {1, 2, 3, 10},
    {4, 5, 6, 11},
    {7, 8, 9, 12},
    {0, 13, 14, 15},
};

static can_config_t s_cfg;
static key_handler_t s_key_handler[2];
static lv_obj_t *s_screen;
static lv_obj_t *s_pages[PAGE_COUNT];
static lv_obj_t *s_tabs[PAGE_COUNT];
static lv_obj_t *s_health;
static lv_obj_t *s_bitrate_btn;

static lv_obj_t *s_stats;
static lv_obj_t *s_mode;
static lv_obj_t *s_empty;
static lv_obj_t *s_row[LOG_ROWS];
static lv_obj_t *s_row_top[LOG_ROWS];
static lv_obj_t *s_row_data[LOG_ROWS];
static uint32_t s_seen_version;

static lv_obj_t *s_id_btn;
static lv_obj_t *s_ext_btn;
static lv_obj_t *s_byte_btn[8];
static lv_obj_t *s_dlc_val;
static lv_obj_t *s_rtr_btn;
static struct {
    uint32_t id;
    uint8_t dlc;
    uint8_t bytes[8];
    bool ext;
    bool rtr;
    int field;
    bool fresh;
} s_send;

static lv_obj_t *s_list_view;
static lv_obj_t *s_edit_view;
static lv_obj_t *s_seg_all;
static lv_obj_t *s_seg_list;
static lv_obj_t *s_hint;
static lv_obj_t *s_rule_list;
static lv_obj_t *s_add_btn;
static lv_obj_t *s_f_id;
static lv_obj_t *s_f_mask;
static lv_obj_t *s_f_on;
static lv_obj_t *s_f_ext;
static int s_edit = -1;
static int s_ffield;
static bool s_ffresh;

enum {
    PART_HOUR,
    PART_MIN,
    PART_SEC,
    PART_DAY,
    PART_MON,
    PART_YEAR,
    PART_COUNT,
};
static lv_obj_t *s_now_lbl;
static lv_obj_t *s_date_lbl;
static lv_obj_t *s_part_lbl[PART_COUNT];
static clock_parts_t s_draft;
static uint32_t s_seen_clock;

/* Forward declarations for callbacks defined later. */
static void show_page(int page);
static void show_filter_view(bool editor);
static void rule_list_rebuild(void);
static void filter_refresh_header(void);
static void editor_refresh(void);
static void send_refresh(void);
static void time_load_draft(void);

/* ---------- helpers ---------- */

#define UD(v) ((void *)(intptr_t)(v))
#define UDI(e) ((int)(intptr_t)lv_event_get_user_data(e))

static void set_flag_state(lv_obj_t *o, lv_state_t st, bool on)
{
    if (on) {
        lv_obj_add_state(o, st);
    } else {
        lv_obj_remove_state(o, st);
    }
}

static void set_hidden(lv_obj_t *o, bool hidden)
{
    lv_obj_set_hidden(o, hidden);
}

static void set_hex_text(lv_obj_t *btn, const char *prefix, uint32_t value, bool ext)
{
    char buf[24];
    snprintf(buf, sizeof(buf), "%s %0*lX", prefix, ext ? 8 : 3, (unsigned long)value);
    lv_label_set_text(lv_obj_get_child(btn, 0), buf);
}

static void edit_value(uint32_t *value, bool *fresh, int code, uint32_t mask)
{
    if (code == KEY_BS) {
        *value >>= 4;
        *fresh = false;
    } else if (code == KEY_CLR) {
        *value = 0;
        *fresh = true;
    } else if (code >= 0 && code <= 15) {
        *value = (*fresh ? 0u : (*value << 4)) | (uint32_t)code;
        *value &= mask;
        *fresh = false;
    }
}

static void style_plain(lv_obj_t *o)
{
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_outline_width(o, 0, 0);
    lv_obj_set_scrollable(o, false);
}

static void style_btn(lv_obj_t *b)
{
    lv_obj_set_style_bg_color(b, C_SURFACE2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, C_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, C_LINE, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_outline_width(b, 0, 0);
    lv_obj_set_style_text_color(b, C_TEXT, 0);
}

static void style_checked_fill(lv_obj_t *b)
{
    lv_obj_set_style_bg_color(b, C_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_border_color(b, C_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_text_color(b, C_INK, LV_STATE_CHECKED);
}

static void style_checked_field(lv_obj_t *b)
{
    lv_obj_set_style_border_color(b, C_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_border_width(b, 2, LV_STATE_CHECKED);
}

static void style_primary(lv_obj_t *b)
{
    lv_obj_set_style_bg_color(b, C_ACCENT, 0);
    lv_obj_set_style_border_color(b, C_ACCENT, 0);
    lv_obj_set_style_text_color(b, C_INK, 0);
}

static lv_obj_t *make_btn(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *btn = lv_button_create(parent);
    style_btn(btn);
    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_center(lbl);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, ud);
    }
    return btn;
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

static lv_obj_t *make_row(lv_obj_t *parent, lv_coord_t h)
{
    lv_obj_t *row = lv_obj_create(parent);
    style_plain(row);
    lv_obj_set_size(row, LV_PCT(100), h);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 4, 0);
    return row;
}

static lv_obj_t *make_col(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    style_plain(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 4, 0);
    return c;
}

/* Scrollable list that shrinks to the space its parent leaves. */
static lv_obj_t *make_scroll_list(lv_obj_t *parent)
{
    lv_obj_t *list = lv_obj_create(parent);
    style_plain(list);
    lv_obj_set_scrollable(list, true);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(list, LV_PCT(100), 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_style_pad_row(list, 4, 0);
    return list;
}

static void commit(void)
{
    can_bus_apply_config(&s_cfg);
    if (settings_save(&s_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "settings not saved");
    }
}

static void show_page(int page)
{
    for (int i = 0; i < PAGE_COUNT; i++) {
        set_hidden(s_pages[i], i != page);
        set_flag_state(s_tabs[i], LV_STATE_CHECKED, i == page);
    }
    if (page == PAGE_TIME) {
        time_load_draft();
    }
}

static void show_filter_view(bool editor)
{
    set_hidden(s_list_view, editor);
    set_hidden(s_edit_view, !editor);
}

static uint8_t enabled_rules(void)
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < s_cfg.rule_count; i++) {
        if (s_cfg.rules[i].on) {
            n++;
        }
    }
    return n;
}

/* ---------- keypad (shared by Send and the filter editor) ---------- */

static void key_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) {
        return;
    }
    int packed = UDI(e);
    int kp = packed >> 8;
    int code = packed & 0xFF;
    if (kp >= 0 && kp < 2 && s_key_handler[kp]) {
        s_key_handler[kp](code);
    }
}

static void build_keypad(lv_obj_t *parent, int kp, const char *action)
{
    lv_obj_t *box = make_col(parent);
    lv_obj_set_style_pad_row(box, 3, 0);

    for (int r = 0; r < 4; r++) {
        lv_obj_t *row = make_row(box, 22);
        lv_obj_set_style_pad_column(row, 3, 0);
        for (int c = 0; c < 4; c++) {
            int code = k_key_grid[r][c];
            lv_obj_t *k = make_btn(row, k_key_text[code], key_event_cb, UD((kp << 8) | code));
            lv_obj_set_height(k, LV_PCT(100));
            lv_obj_set_flex_grow(k, 1);
        }
    }

    lv_obj_t *bottom = make_row(box, 24);
    lv_obj_set_style_pad_column(bottom, 3, 0);
    lv_obj_t *bs = make_btn(bottom, k_key_text[KEY_BS], key_event_cb, UD((kp << 8) | KEY_BS));
    lv_obj_t *clr = make_btn(bottom, k_key_text[KEY_CLR], key_event_cb, UD((kp << 8) | KEY_CLR));
    lv_obj_t *act = make_btn(bottom, action, key_event_cb, UD((kp << 8) | KEY_ACTION));
    style_primary(act);
    lv_obj_set_height(bs, LV_PCT(100));
    lv_obj_set_height(clr, LV_PCT(100));
    lv_obj_set_height(act, LV_PCT(100));
    lv_obj_set_flex_grow(bs, 1);
    lv_obj_set_flex_grow(clr, 1);
    lv_obj_set_flex_grow(act, 2);
}

/* ---------- Send page ---------- */

static void send_refresh(void)
{
    set_hex_text(s_id_btn, "ID", s_send.id, s_send.ext);
    set_flag_state(s_id_btn, LV_STATE_CHECKED, s_send.field == FIELD_ID);
    set_flag_state(s_ext_btn, LV_STATE_CHECKED, s_send.ext);
    set_flag_state(s_rtr_btn, LV_STATE_CHECKED, s_send.rtr);

    for (int i = 0; i < 8; i++) {
        char buf[4];
        snprintf(buf, sizeof(buf), "%02X", s_send.bytes[i]);
        lv_obj_t *b = s_byte_btn[i];
        lv_label_set_text(lv_obj_get_child(b, 0), buf);
        bool unused = s_send.rtr || i >= s_send.dlc;
        lv_obj_set_style_text_color(b, unused ? C_DIM : C_TEXT, 0);
        set_flag_state(b, LV_STATE_CHECKED, s_send.field == i);
    }

    char dlc[4];
    snprintf(dlc, sizeof(dlc), "%u", (unsigned)s_send.dlc);
    lv_label_set_text(s_dlc_val, dlc);
}

static void send_now(void)
{
    can_frame_t f;
    memset(&f, 0, sizeof(f));
    f.id = s_send.id;
    f.ext = s_send.ext;
    f.rtr = s_send.rtr;
    f.dlc = s_send.dlc;
    if (!s_send.rtr) {
        memcpy(f.data, s_send.bytes, s_send.dlc);
    }
    if (!can_bus_send(&f)) {
        ESP_LOGW(TAG, "TX queue full, frame not sent");
    }
    show_page(PAGE_LOG);
}

static void send_key(int code)
{
    if (code == KEY_ACTION) {
        send_now();
        return;
    }
    if (s_send.field == FIELD_ID) {
        uint32_t v = s_send.id;
        edit_value(&v, &s_send.fresh, code, s_send.ext ? 0x1FFFFFFFu : 0x7FFu);
        s_send.id = v;
    } else if (s_send.field >= 0 && s_send.field < 8) {
        uint32_t v = s_send.bytes[s_send.field];
        edit_value(&v, &s_send.fresh, code, 0xFFu);
        s_send.bytes[s_send.field] = (uint8_t)v;
    }
    send_refresh();
}

static void send_field_cb(lv_event_t *e)
{
    s_send.field = UDI(e);
    s_send.fresh = true;
    send_refresh();
}

static void send_ext_cb(lv_event_t *e)
{
    (void)e;
    s_send.ext = !s_send.ext;
    s_send.id &= s_send.ext ? 0x1FFFFFFFu : 0x7FFu;
    send_refresh();
}

static void send_rtr_cb(lv_event_t *e)
{
    (void)e;
    s_send.rtr = !s_send.rtr;
    send_refresh();
}

static void send_dlc_cb(lv_event_t *e)
{
    int d = s_send.dlc + UDI(e);
    if (d < 0) d = 0;
    if (d > 8) d = 8;
    s_send.dlc = (uint8_t)d;
    send_refresh();
}

static void build_send_page(lv_obj_t *page)
{
    lv_obj_t *row = make_row(page, 26);
    s_id_btn = make_btn(row, "", send_field_cb, UD(FIELD_ID));
    lv_obj_set_height(s_id_btn, LV_PCT(100));
    lv_obj_set_flex_grow(s_id_btn, 1);
    style_checked_field(s_id_btn);

    s_ext_btn = make_btn(row, "EXT", send_ext_cb, NULL);
    lv_obj_set_size(s_ext_btn, 48, LV_PCT(100));
    style_checked_fill(s_ext_btn);

    lv_obj_t *bytes = lv_obj_create(page);
    style_plain(bytes);
    lv_obj_set_size(bytes, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bytes, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(bytes, 4, 0);
    lv_obj_set_style_pad_column(bytes, 4, 0);
    for (int i = 0; i < 8; i++) {
        s_byte_btn[i] = make_btn(bytes, "00", send_field_cb, UD(i));
        lv_obj_set_size(s_byte_btn[i], LV_PCT(23), 22);
        style_checked_field(s_byte_btn[i]);
    }

    row = make_row(page, 26);
    make_label(row, "DLC", &lv_font_montserrat_12, C_MUTED);
    lv_obj_t *minus = make_btn(row, "-", send_dlc_cb, UD(-1));
    lv_obj_set_size(minus, 28, LV_PCT(100));
    s_dlc_val = make_label(row, "0", &lv_font_montserrat_12, C_TEXT);
    lv_obj_set_width(s_dlc_val, 16);
    lv_obj_set_style_text_align(s_dlc_val, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *plus = make_btn(row, "+", send_dlc_cb, UD(1));
    lv_obj_set_size(plus, 28, LV_PCT(100));
    lv_obj_t *spacer = lv_obj_create(row);
    style_plain(spacer);
    lv_obj_set_size(spacer, 0, 1);
    lv_obj_set_flex_grow(spacer, 1);
    s_rtr_btn = make_btn(row, "RTR", send_rtr_cb, NULL);
    lv_obj_set_size(s_rtr_btn, 48, LV_PCT(100));
    style_checked_fill(s_rtr_btn);

    build_keypad(page, KP_SEND, "Send");
}

/* ---------- Filter page ---------- */

static void filter_key(int code)
{
    if (s_edit < 0 || s_edit >= s_cfg.rule_count) {
        return;
    }
    can_rule_t *r = &s_cfg.rules[s_edit];
    if (code == KEY_ACTION) {
        commit();
        s_edit = -1;
        rule_list_rebuild();
        filter_refresh_header();
        show_filter_view(false);
        return;
    }
    uint32_t mask_bits = r->ext ? 0x1FFFFFFFu : 0x7FFu;
    uint32_t v = s_ffield == 0 ? r->id : r->mask;
    edit_value(&v, &s_ffresh, code, mask_bits);
    if (s_ffield == 0) {
        r->id = v;
    } else {
        r->mask = v;
    }
    editor_refresh();
}

static void mode_cb(lv_event_t *e)
{
    s_cfg.mode = UDI(e) == 0 ? CAN_FILTER_ALL : CAN_FILTER_LIST;
    commit();
    filter_refresh_header();
}

static void rule_toggle_cb(lv_event_t *e)
{
    int i = UDI(e);
    lv_obj_t *btn = (lv_obj_t *)lv_event_get_target(e);
    s_cfg.rules[i].on = !s_cfg.rules[i].on;
    lv_label_set_text(lv_obj_get_child(btn, 0), s_cfg.rules[i].on ? "On" : "Off");
    set_flag_state(btn, LV_STATE_CHECKED, s_cfg.rules[i].on);
    commit();
    filter_refresh_header();
}

static void rule_edit_cb(lv_event_t *e)
{
    s_edit = UDI(e);
    s_ffield = 0;
    s_ffresh = true;
    editor_refresh();
    show_filter_view(true);
}

static void add_rule_cb(lv_event_t *e)
{
    (void)e;
    if (s_cfg.rule_count >= CAN_MAX_RULES) {
        return;
    }
    can_rule_t *r = &s_cfg.rules[s_cfg.rule_count];
    memset(r, 0, sizeof(*r));
    r->on = true;
    r->mask = 0x7FFu;
    s_edit = s_cfg.rule_count;
    s_cfg.rule_count++;
    s_ffield = 0;
    s_ffresh = true;
    editor_refresh();
    show_filter_view(true);
}

static void editor_field_cb(lv_event_t *e)
{
    s_ffield = UDI(e);
    s_ffresh = true;
    editor_refresh();
}

static void editor_on_cb(lv_event_t *e)
{
    (void)e;
    if (s_edit < 0) return;
    s_cfg.rules[s_edit].on = !s_cfg.rules[s_edit].on;
    editor_refresh();
}

static void editor_ext_cb(lv_event_t *e)
{
    (void)e;
    if (s_edit < 0) return;
    can_rule_t *r = &s_cfg.rules[s_edit];
    r->ext = !r->ext;
    uint32_t bits = r->ext ? 0x1FFFFFFFu : 0x7FFu;
    r->id &= bits;
    r->mask &= bits;
    editor_refresh();
}

static void editor_delete_cb(lv_event_t *e)
{
    (void)e;
    if (s_edit < 0 || s_edit >= s_cfg.rule_count) return;
    for (int i = s_edit; i < s_cfg.rule_count - 1; i++) {
        s_cfg.rules[i] = s_cfg.rules[i + 1];
    }
    s_cfg.rule_count--;
    s_edit = -1;
    commit();
    rule_list_rebuild();
    filter_refresh_header();
    show_filter_view(false);
}

static void filter_refresh_header(void)
{
    bool list = s_cfg.mode == CAN_FILTER_LIST;
    set_flag_state(s_seg_all, LV_STATE_CHECKED, !list);
    set_flag_state(s_seg_list, LV_STATE_CHECKED, list);

    if (!list) {
        lv_label_set_text(s_hint, "Every received ID is shown.");
    } else if (enabled_rules() == 0) {
        lv_label_set_text(s_hint, "No rule is on, so received frames are hidden.");
    } else {
        lv_label_set_text(s_hint, "Only IDs matching an enabled rule are shown.");
    }
}

static void rule_list_rebuild(void)
{
    lv_obj_clean(s_rule_list);
    for (int i = 0; i < s_cfg.rule_count; i++) {
        const can_rule_t *r = &s_cfg.rules[i];
        unsigned w = r->ext ? 8 : 3;

        lv_obj_t *row = make_row(s_rule_list, 34);
        lv_obj_set_style_pad_column(row, 4, 0);

        lv_obj_t *tog = make_btn(row, r->on ? "On" : "Off", rule_toggle_cb, UD(i));
        lv_obj_set_size(tog, 40, 28);
        style_checked_fill(tog);
        set_flag_state(tog, LV_STATE_CHECKED, r->on);

        /* Edit target: two lines, so it is built by hand rather than with make_btn. */
        lv_obj_t *edit = lv_button_create(row);
        style_btn(edit);
        lv_obj_add_event_cb(edit, rule_edit_cb, LV_EVENT_CLICKED, UD(i));
        lv_obj_set_flex_grow(edit, 1);
        lv_obj_set_height(edit, 30);
        lv_obj_set_style_pad_hor(edit, 6, 0);
        lv_obj_set_flex_flow(edit, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(edit, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);

        char line1[24];
        char line2[24];
        snprintf(line1, sizeof(line1), "%s %0*lX", r->ext ? "EXT" : "STD", (int)w, (unsigned long)r->id);
        snprintf(line2, sizeof(line2), "mask %0*lX", (int)w, (unsigned long)r->mask);
        make_label(edit, line1, &lv_font_montserrat_12, C_TEXT);
        make_label(edit, line2, &lv_font_montserrat_12, C_MUTED);
    }

    if (s_cfg.rule_count >= CAN_MAX_RULES) {
        lv_obj_add_state(s_add_btn, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_add_btn, LV_STATE_DISABLED);
    }
}

static void editor_refresh(void)
{
    if (s_edit < 0 || s_edit >= s_cfg.rule_count) {
        return;
    }
    const can_rule_t *r = &s_cfg.rules[s_edit];
    set_hex_text(s_f_id, "ID", r->id, r->ext);
    set_hex_text(s_f_mask, "Mask", r->mask, r->ext);
    set_flag_state(s_f_id, LV_STATE_CHECKED, s_ffield == 0);
    set_flag_state(s_f_mask, LV_STATE_CHECKED, s_ffield == 1);

    lv_label_set_text(lv_obj_get_child(s_f_on, 0), r->on ? "On" : "Off");
    set_flag_state(s_f_on, LV_STATE_CHECKED, r->on);
    lv_label_set_text(lv_obj_get_child(s_f_ext, 0), r->ext ? "EXT" : "STD");
    set_flag_state(s_f_ext, LV_STATE_CHECKED, r->ext);
}

static void build_filter_page(lv_obj_t *page)
{
    s_list_view = make_col(page);
    lv_obj_set_height(s_list_view, 0);
    lv_obj_set_flex_grow(s_list_view, 1);

    lv_obj_t *seg = make_row(s_list_view, 24);
    s_seg_all = make_btn(seg, "All", mode_cb, UD(0));
    s_seg_list = make_btn(seg, "List", mode_cb, UD(1));
    lv_obj_t *segs[2] = {s_seg_all, s_seg_list};
    for (int i = 0; i < 2; i++) {
        lv_obj_set_height(segs[i], LV_PCT(100));
        lv_obj_set_flex_grow(segs[i], 1);
        style_checked_fill(segs[i]);
    }

    s_hint = make_label(s_list_view, "", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_width(s_hint, LV_PCT(100));

    s_rule_list = make_scroll_list(s_list_view);

    s_add_btn = make_btn(s_list_view, "Add rule", add_rule_cb, NULL);
    lv_obj_set_size(s_add_btn, LV_PCT(100), 26);

    s_edit_view = make_col(page);
    lv_obj_set_height(s_edit_view, 0);
    lv_obj_set_flex_grow(s_edit_view, 1);

    s_f_id = make_btn(s_edit_view, "ID", editor_field_cb, UD(0));
    lv_obj_set_size(s_f_id, LV_PCT(100), 26);
    style_checked_field(s_f_id);

    s_f_mask = make_btn(s_edit_view, "Mask", editor_field_cb, UD(1));
    lv_obj_set_size(s_f_mask, LV_PCT(100), 26);
    style_checked_field(s_f_mask);

    lv_obj_t *row = make_row(s_edit_view, 26);
    s_f_on = make_btn(row, "On", editor_on_cb, NULL);
    lv_obj_set_size(s_f_on, 48, LV_PCT(100));
    style_checked_fill(s_f_on);
    s_f_ext = make_btn(row, "EXT", editor_ext_cb, NULL);
    lv_obj_set_size(s_f_ext, 48, LV_PCT(100));
    style_checked_fill(s_f_ext);
    lv_obj_t *del = make_btn(row, "Delete", editor_delete_cb, NULL);
    lv_obj_set_height(del, LV_PCT(100));
    lv_obj_set_flex_grow(del, 1);
    lv_obj_set_style_text_color(del, C_OFF, 0);

    build_keypad(s_edit_view, KP_FILTER, "Done");
}

/* ---------- Time page ---------- */

static void time_refresh_draft(void)
{
    const int values[PART_COUNT] = {
        s_draft.hour, s_draft.min, s_draft.sec, s_draft.day, s_draft.month, s_draft.year,
    };
    const char *const fmt[PART_COUNT] = {"%02d", "%02d", "%02d", "%02d", "%02d", "%04d"};
    for (int i = 0; i < PART_COUNT; i++) {
        char buf[8];
        snprintf(buf, sizeof(buf), fmt[i], values[i]);
        lv_label_set_text(s_part_lbl[i], buf);
    }
}

static void time_refresh_now(void)
{
    if (!s_now_lbl) {
        return;
    }
    if (!clock_is_set()) {
        lv_label_set_text(s_now_lbl, "--:--:--");
        lv_label_set_text(s_date_lbl, "Not set");
        return;
    }
    clock_parts_t now;
    clock_now(&now);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", now.hour, now.min, now.sec);
    lv_label_set_text(s_now_lbl, buf);
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", now.year, now.month, now.day);
    lv_label_set_text(s_date_lbl, buf);
}

/* Firmware build date, so a blank clock starts near today instead of January. */
static void time_default_draft(clock_parts_t *out)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mon[4] = {0};
    int day = 1;
    int year = CLOCK_YEAR_MIN;
    int month = 1;
    if (sscanf(__DATE__, "%3s %d %d", mon, &day, &year) == 3) {
        for (int i = 0; i < 12; i++) {
            if (memcmp(months + (size_t)i * 3, mon, 3) == 0) {
                month = i + 1;
                break;
            }
        }
    }
    *out = (clock_parts_t){
        .year = year,
        .month = month,
        .day = day,
    };
}

static void time_load_draft(void)
{
    if (clock_is_set()) {
        clock_now(&s_draft);
    } else {
        time_default_draft(&s_draft);
    }
    time_refresh_draft();
}

static void time_step(int field, int dir)
{
    int *value = NULL;
    int lo = 0;
    int hi = 0;
    bool wrap = true;
    switch (field) {
    case PART_HOUR:
        value = &s_draft.hour;
        lo = 0;
        hi = 23;
        break;
    case PART_MIN:
        value = &s_draft.min;
        lo = 0;
        hi = 59;
        break;
    case PART_SEC:
        value = &s_draft.sec;
        lo = 0;
        hi = 59;
        break;
    case PART_DAY:
        value = &s_draft.day;
        lo = 1;
        hi = clock_days_in_month(s_draft.year, s_draft.month);
        break;
    case PART_MON:
        value = &s_draft.month;
        lo = 1;
        hi = 12;
        break;
    case PART_YEAR:
        value = &s_draft.year;
        lo = CLOCK_YEAR_MIN;
        hi = CLOCK_YEAR_MAX;
        wrap = false;
        break;
    default:
        return;
    }
    int next = *value + dir;
    if (next > hi) {
        next = wrap ? lo : hi;
    }
    if (next < lo) {
        next = wrap ? hi : lo;
    }
    *value = next;
    if (field == PART_MON || field == PART_YEAR) {
        int dim = clock_days_in_month(s_draft.year, s_draft.month);
        if (s_draft.day > dim) {
            s_draft.day = dim;
        }
    }
    time_refresh_draft();
}

static void time_step_cb(lv_event_t *e)
{
    int packed = UDI(e);
    time_step(packed >> 8, (packed & 0xFF) ? 1 : -1);
}

static void time_set_cb(lv_event_t *e)
{
    (void)e;
    if (!clock_set(&s_draft)) {
        ESP_LOGW(TAG, "clock was not set");
        return;
    }
    time_refresh_now();
}

static void make_stepper(lv_obj_t *page, const char *name, int field)
{
    lv_obj_t *row = make_row(page, 24);
    make_label(row, name, &lv_font_montserrat_12, C_MUTED);

    lv_obj_t *spacer = lv_obj_create(row);
    style_plain(spacer);
    lv_obj_set_size(spacer, 0, 1);
    lv_obj_set_flex_grow(spacer, 1);

    lv_obj_t *minus = make_btn(row, "-", time_step_cb, UD((field << 8) | 0));
    lv_obj_set_size(minus, 28, LV_PCT(100));

    s_part_lbl[field] = make_label(row, "00", &lv_font_montserrat_12, C_TEXT);
    lv_obj_set_width(s_part_lbl[field], 40);
    lv_obj_set_style_text_align(s_part_lbl[field], LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *plus = make_btn(row, "+", time_step_cb, UD((field << 8) | 1));
    lv_obj_set_size(plus, 28, LV_PCT(100));
}

static void build_time_page(lv_obj_t *page)
{
    lv_obj_set_style_pad_row(page, 3, 0);

    s_now_lbl = make_label(page, "--:--:--", &lv_font_montserrat_14, C_TEXT);
    lv_obj_set_width(s_now_lbl, LV_PCT(100));
    lv_obj_set_style_text_align(s_now_lbl, LV_TEXT_ALIGN_CENTER, 0);

    s_date_lbl = make_label(page, "Not set", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_width(s_date_lbl, LV_PCT(100));
    lv_obj_set_style_text_align(s_date_lbl, LV_TEXT_ALIGN_CENTER, 0);

    static const char *const names[PART_COUNT] = {"Hour", "Min", "Sec", "Day", "Month", "Year"};
    for (int i = 0; i < PART_COUNT; i++) {
        make_stepper(page, names[i], i);
    }

    lv_obj_t *gap = lv_obj_create(page);
    style_plain(gap);
    lv_obj_set_size(gap, 1, 0);
    lv_obj_set_flex_grow(gap, 1);

    lv_obj_t *set = make_btn(page, "Set time", time_set_cb, NULL);
    style_primary(set);
    lv_obj_set_size(set, LV_PCT(100), 26);
}

/* ---------- Log page ---------- */

static void render_row(int i, const can_frame_t *f)
{
    char top[40];
    char data[40];
    char when[16];
    clock_format_short(f->timestamp_us, when, sizeof(when));
    snprintf(top, sizeof(top), "%s %s  %0*lX",
             f->tx ? "TX" : "RX", when,
             f->ext ? 8 : 3, (unsigned long)f->id);

    if (f->rtr) {
        snprintf(data, sizeof(data), "RTR");
    } else {
        size_t n = 0;
        data[0] = '\0';
        for (uint8_t b = 0; b < f->dlc && b < 8; b++) {
            n += (size_t)snprintf(data + n, sizeof(data) - n, "%s%02X", b ? " " : "", f->data[b]);
        }
    }

    lv_label_set_text(s_row_top[i], top);
    lv_label_set_text(s_row_data[i], data);
    lv_obj_set_style_text_color(s_row_top[i], f->tx ? C_TX : C_TEXT, 0);
    set_hidden(s_row[i], false);
}

static void build_log_page(lv_obj_t *page)
{
    lv_obj_t *info = make_row(page, 16);
    s_stats = make_label(info, "0 rx \xC2\xB7 0 tx \xC2\xB7 0 drop", &lv_font_montserrat_12, C_MUTED);
    lv_obj_t *spacer = lv_obj_create(info);
    style_plain(spacer);
    lv_obj_set_size(spacer, 0, 1);
    lv_obj_set_flex_grow(spacer, 1);
    s_mode = make_label(info, "all ids", &lv_font_montserrat_12, C_MUTED);
    s_empty = make_label(page, "No frames yet.", &lv_font_montserrat_12, C_MUTED);

    lv_obj_t *list = make_scroll_list(page);
    for (int i = 0; i < LOG_ROWS; i++) {
        lv_obj_t *row = lv_obj_create(list);
        style_plain(row);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, C_SURFACE, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_hor(row, 5, 0);
        lv_obj_set_style_pad_ver(row, 3, 0);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        s_row_top[i] = make_label(row, "", &lv_font_montserrat_12, C_TEXT);
        s_row_data[i] = make_label(row, "", &lv_font_montserrat_12, C_MUTED);
        lv_obj_set_hidden(row, true);
        s_row[i] = row;
    }
}

/* ---------- Header, tabs and timer ---------- */

static void tab_cb(lv_event_t *e)
{
    show_page(UDI(e));
}

static void bitrate_refresh(void)
{
    lv_label_set_text(lv_obj_get_child(s_bitrate_btn, 0), k_bitrate_text[s_cfg.bitrate_idx]);
}

static void bitrate_cb(lv_event_t *e)
{
    (void)e;
    s_cfg.bitrate_idx = (uint8_t)((s_cfg.bitrate_idx + 1) % CAN_BITRATE_COUNT);
    commit();
    bitrate_refresh();
}

static void status_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    can_status_t st;
    can_bus_get_status(&st);

    switch (st.health) {
    case CAN_HEALTH_OK:
        lv_label_set_text(s_health, "OK");
        lv_obj_set_style_text_color(s_health, C_ACCENT, 0);
        break;
    case CAN_HEALTH_WARN:
        lv_label_set_text(s_health, "WARN");
        lv_obj_set_style_text_color(s_health, C_WARN, 0);
        break;
    case CAN_HEALTH_OFF:
        lv_label_set_text(s_health, "OFF");
        lv_obj_set_style_text_color(s_health, C_OFF, 0);
        break;
    }

    char stats[64];
    snprintf(stats, sizeof(stats), "%lu rx \xC2\xB7 %lu tx \xC2\xB7 %lu drop",
             (unsigned long)st.rx, (unsigned long)st.tx, (unsigned long)st.drops);
    lv_label_set_text(s_stats, stats);

    if (s_cfg.mode == CAN_FILTER_ALL) {
        lv_label_set_text(s_mode, "all ids");
    } else {
        char mode[32];
        snprintf(mode, sizeof(mode), "list: %u rule(s) on", (unsigned)enabled_rules());
        lv_label_set_text(s_mode, mode);
    }

    time_refresh_now();

    can_frame_t frames[LOG_ROWS];
    uint32_t version = 0;
    size_t n = can_bus_snapshot(frames, LOG_ROWS, &version);
    set_hidden(s_empty, n != 0);
    uint32_t gen = clock_generation();
    if (version != s_seen_version || gen != s_seen_clock) {
        s_seen_version = version;
        s_seen_clock = gen;
        for (int i = 0; i < LOG_ROWS; i++) {
            if ((size_t)i < n) {
                render_row(i, &frames[i]);
            } else {
                set_hidden(s_row[i], true);
            }
        }
    }
}

static void build_header(void)
{
    lv_obj_t *hdr = make_row(s_screen, 28);
    lv_obj_set_pos(hdr, 0, 0);
    lv_obj_set_style_pad_hor(hdr, 8, 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(hdr, C_SURFACE, 0);
    lv_obj_set_style_border_side(hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_color(hdr, C_LINE, 0);

    make_label(hdr, "CAN", &lv_font_montserrat_14, C_TEXT);

    lv_obj_t *spacer = lv_obj_create(hdr);
    style_plain(spacer);
    lv_obj_set_size(spacer, 0, 1);
    lv_obj_set_flex_grow(spacer, 1);

    s_bitrate_btn = make_btn(hdr, "500k", bitrate_cb, NULL);
    lv_obj_set_size(s_bitrate_btn, 46, 20);

    s_health = make_label(hdr, "OK", &lv_font_montserrat_12, C_ACCENT);
}

static lv_obj_t *make_page(void)
{
    lv_obj_t *p = lv_obj_create(s_screen);
    style_plain(p);
    lv_obj_set_pos(p, 0, PAGE_Y);
    lv_obj_set_size(p, LCD_H_RES, PAGE_H);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(p, 6, 0);
    lv_obj_set_style_pad_row(p, 4, 0);
    return p;
}

static void build_tabs(void)
{
    lv_obj_t *bar = make_row(s_screen, TAB_H);
    lv_obj_set_pos(bar, 0, TAB_Y);
    lv_obj_set_style_pad_all(bar, 2, 0);
    lv_obj_set_style_pad_column(bar, 2, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, C_SURFACE, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, C_LINE, 0);

    static const char *const names[PAGE_COUNT] = {"Log", "Send", "Filter", "Time"};
    for (int i = 0; i < PAGE_COUNT; i++) {
        s_tabs[i] = make_btn(bar, names[i], tab_cb, UD(i));
        lv_obj_set_height(s_tabs[i], LV_PCT(100));
        lv_obj_set_flex_grow(s_tabs[i], 1);
        style_checked_fill(s_tabs[i]);
    }
}

static void init_screen(void)
{
    s_screen = lv_screen_active();
    lv_obj_set_style_bg_color(s_screen, C_BG, 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_screen, 0, 0);
    lv_obj_set_style_text_font(s_screen, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_screen, C_TEXT, 0);
    lv_obj_set_scrollable(s_screen, false);
}

void ui_init(const can_config_t *cfg)
{
    s_cfg = *cfg;
    s_key_handler[KP_SEND] = send_key;
    s_key_handler[KP_FILTER] = filter_key;

    s_send.id = 0x123;
    s_send.dlc = 2;
    s_send.bytes[0] = 0xDE;
    s_send.bytes[1] = 0xAD;
    s_send.field = FIELD_ID;
    s_send.fresh = true;

    init_screen();
    build_header();

    s_pages[PAGE_LOG] = make_page();
    build_log_page(s_pages[PAGE_LOG]);
    s_pages[PAGE_SEND] = make_page();
    build_send_page(s_pages[PAGE_SEND]);
    s_pages[PAGE_FILTER] = make_page();
    build_filter_page(s_pages[PAGE_FILTER]);
    s_pages[PAGE_TIME] = make_page();
    build_time_page(s_pages[PAGE_TIME]);

    build_tabs();

    bitrate_refresh();
    send_refresh();
    rule_list_rebuild();
    filter_refresh_header();
    show_filter_view(false);
    show_page(PAGE_LOG);

    s_seen_version = UINT32_MAX; /* force the first snapshot render */
    lv_timer_create(status_timer_cb, 150, NULL);
    status_timer_cb(NULL);
}
