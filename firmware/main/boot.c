#include "boot.h"

#include <stdio.h>
#include <string.h>

#include "display.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "boot";

// Portrait: 17 px rows with the big font. Landscape (240 high): 13 px rows,
// small font, so twelve checks still fit above the bar.
#define LAND     display_landscape()
#define ROW_Y0   (LAND ? 56 : 58)
#define ROW_H    (LAND ? 13 : 17)
#define MAX_ROWS 13
#define BAR_Y    (DISPLAY_H - 32)
#define MSG_Y    (DISPLAY_H - 18)

static struct {
    char name[10];
    char detail[16];
    int8_t result;   // -1 running
} s_rows[MAX_ROWS];
static int s_n, s_total;
static size_t s_free0;
static int64_t s_t0;
static char s_msg[41];
static uint16_t s_msg_color;

static void draw_title(void)
{
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    display_text((DISPLAY_W - 9 * 18) / 2, 8, "PERISCOPE", COLOR_CYAN, COLOR_BLACK, 3);
    char line[48];
    snprintf(line, sizeof line, "%.30s  SELF-TEST", esp_app_get_description()->version);
    display_text((DISPLAY_W - (int)strlen(line) * 6) / 2, 36, line, COLOR_GREY, COLOR_BLACK, 1);
    display_fill(8, 50, DISPLAY_W - 16, 1, COLOR_GREY);
    display_fill(8, BAR_Y - 5, DISPLAY_W - 16, 1, COLOR_GREY);
}

static void draw_row(int i)
{
    static const char *const RES[] = { "OK", "FAIL", "NONE", "SKIP" };
    static const uint16_t COL[] = { COLOR_GREEN, COLOR_RED, COLOR_GREY, COLOR_GREY };
    const int y = ROW_Y0 + i * ROW_H;
    const int sc = LAND ? 1 : 2;                   // name and result font
    char name[12];
    snprintf(name, sizeof name, "%-8.8s", s_rows[i].name);
    display_text(8, y, name, COLOR_WHITE, COLOR_BLACK, sc);
    // detail: 12 characters at scale 1, centred in the row
    char det[16];
    snprintf(det, sizeof det, "%-12.12s", s_rows[i].detail);
    display_text(LAND ? 120 : 108, y + (sc - 1) * 4, det, COLOR_GREY, COLOR_BLACK, 1);
    const char *r = s_rows[i].result < 0 ? "..." : RES[s_rows[i].result];
    const uint16_t c = s_rows[i].result < 0 ? COLOR_YELLOW : COL[s_rows[i].result];
    char rr[6];
    snprintf(rr, sizeof rr, "%4s", r);
    display_text(DISPLAY_W - 8 - 4 * 6 * sc, y, rr, c, COLOR_BLACK, sc);
}

static void draw_bar(void)
{
    const int w = DISPLAY_W - 16;
    const int done = s_total ? w * s_n / s_total : 0;
    display_fill(8, BAR_Y, done, 6, COLOR_CYAN);
    display_fill(8 + done, BAR_Y, w - done, 6, RGB565(24, 24, 24));
}

static void draw_msg(void)
{
    char line[41];
    snprintf(line, sizeof line, "%-40.40s", s_msg);
    display_text(0, MSG_Y, line, s_msg_color, COLOR_BLACK, 1);
}

void boot_begin(int n_steps)
{
    s_total = n_steps;
    s_n = 0;
    s_t0 = esp_timer_get_time();
    snprintf(s_msg, sizeof s_msg, "STARTING...");
    s_msg_color = COLOR_GREY;
    draw_title();
    draw_bar();
    draw_msg();
}

void boot_redraw(void)
{
    draw_title();
    for (int i = 0; i < s_n && i < MAX_ROWS; i++) draw_row(i);
    draw_bar();
    draw_msg();
}

void boot_step(const char *name)
{
    if (s_n >= MAX_ROWS) return;
    snprintf(s_rows[s_n].name, sizeof s_rows[s_n].name, "%s", name);
    s_rows[s_n].detail[0] = 0;
    s_rows[s_n].result = -1;
    s_free0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    draw_row(s_n);
}

void boot_done(boot_result_t r, const char *detail)
{
    if (s_n >= MAX_ROWS) return;
    s_rows[s_n].result = (int8_t)r;
    snprintf(s_rows[s_n].detail, sizeof s_rows[s_n].detail, "%s", detail ? detail : "");
    draw_row(s_n);
    const size_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    static const char *const RES[] = { "ok", "FAIL", "none", "skip" };
    ESP_LOGI(TAG, "%-8s %-4s %-13s internal %+6d B (free %u) at %lld ms", s_rows[s_n].name, RES[r],
             s_rows[s_n].detail, (int)f - (int)s_free0, (unsigned)f, (esp_timer_get_time() - s_t0) / 1000);
    s_n++;
    draw_bar();
}

void boot_done_err(esp_err_t err, const char *detail_ok)
{
    if (err == ESP_OK) {
        boot_done(BOOT_OK, detail_ok);
    } else {
        boot_done(BOOT_FAIL, esp_err_to_name(err));
    }
}

void boot_message(const char *msg, uint16_t color)
{
    snprintf(s_msg, sizeof s_msg, "%s", msg);
    s_msg_color = color;
    draw_msg();
}
