#include "gfx.h"
#include "fs_ops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>
#include <io/pad.h>
#include <sysutil/sysutil.h>

#define MAX_DEVICES   12
#define MAX_TASKS     4096
#define MAX_CLIPBOARD 256
#define VISIBLE_ROWS  7

typedef struct {
    char label[48];
    char tag[16];
    char path[MAX_PATH_LEN];
    int  icon;
} DeviceItem;

static volatile int g_running = 1;

static DeviceItem g_devices[MAX_DEVICES];
static int        g_dev_count = 0;
static int        g_dev_cur   = 0;

static char      g_cur_path[MAX_PATH_LEN] = "/dev_hdd0";
static FileEntry g_entries[MAX_ENTRIES];
static int       g_entry_count = 0;
static int       g_entry_cur   = 0;
static int       g_entry_scroll = 0;

static int       g_focus = 0; /* 0 = File List, 1 = Devices, 2 = Options Popup */
static int       g_menu_cur = 0;

static char      g_clip_paths[MAX_CLIPBOARD][MAX_PATH_LEN];
static char      g_clip_names[MAX_CLIPBOARD][256];
static int       g_clip_count = 0;
static int       g_clip_is_cut = 0;
static char      g_toast[160] = "";

static const char *MENU_ITEMS[] = {
    "Copy",
    "Cut (Move)",
    "Paste here",
    "New folder",
    "Delete",
    "Select all",
    "Clear selection",
    "Refresh devices"
};
#define MENU_COUNT 8

static void sysutil_cb(u64 status, u64 param, void *userdata) {
    (void)param; (void)userdata;
    if (status == SYSUTIL_EXIT_GAME) g_running = 0;
}

static uint64_t now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000);
}

static int has_ext(const char *name, const char *ext) {
    size_t nl = strlen(name), el = strlen(ext);
    return (nl >= el && strcasecmp(name + nl - el, ext) == 0);
}

static const char *get_ext_label(const FileEntry *e) {
    if (e->is_dir) return "Folder";
    const char *dot = strrchr(e->name, '.');
    return (dot && dot[1]) ? (dot + 1) : "file";
}

static int get_file_icon(const FileEntry *e, char *badge_out) {
    badge_out[0] = '\0';
    if (e->is_dir) return ICON_FOLDER;
    if (has_ext(e->name, ".iso") || has_ext(e->name, ".bin")) return ICON_ISO;
    if (has_ext(e->name, ".pkg")) return ICON_PKG;
    const char *dot = strrchr(e->name, '.');
    if (dot && dot[1] >= '0' && dot[1] <= '9' && dot[2] == '\0') {
        badge_out[0] = dot[1];
        badge_out[1] = '\0';
        return ICON_SPLIT;
    }
    return ICON_FILE;
}

static void reload_files(void) {
    gfx_clear_cover_cache();
    g_entry_count = fs_list_dir(g_cur_path, g_entries, MAX_ENTRIES);
    if (g_entry_cur >= g_entry_count) g_entry_cur = g_entry_count > 0 ? g_entry_count - 1 : 0;
    if (g_entry_cur < 0) g_entry_cur = 0;
    if (g_entry_scroll > g_entry_cur) g_entry_scroll = g_entry_cur;
    if (g_entry_count <= VISIBLE_ROWS) g_entry_scroll = 0;
}

static void add_device(const char *label, const char *tag, const char *path, int icon) {
    if (g_dev_count >= MAX_DEVICES) return;
    DeviceItem *d = &g_devices[g_dev_count++];
    snprintf(d->label, sizeof(d->label), "%s", label);
    snprintf(d->tag, sizeof(d->tag), "%s", tag);
    snprintf(d->path, sizeof(d->path), "%s", path);
    d->icon = icon;
}

static void rebuild_devices(int rescan_ntfs) {
    if (rescan_ntfs) fs_ntfs_mount_all();
    g_dev_count = 0;

    int nc = fs_get_ntfs_count();
    for (int i = 0; i < nc; i++) {
        const char *nm = fs_get_ntfs_name(i);
        if (!nm) continue;
        char lbl[48], pth[64];
        snprintf(lbl, sizeof(lbl), "USB %s", nm);
        snprintf(pth, sizeof(pth), "%s:/", nm);
        add_device(lbl, "NTFS", pth, ICON_USB);
    }

    for (int u = 0; u < 4; u++) {
        char pth[32], lbl[32];
        snprintf(pth, sizeof(pth), "/dev_usb00%d", u);
        if (fs_path_exists(pth)) {
            snprintf(lbl, sizeof(lbl), "USB fat%d", u);
            add_device(lbl, "FAT32", pth, ICON_USB);
        }
    }

    add_device("HDD",      "PS3", "/dev_hdd0",          ICON_HDD);
    add_device("PS3ISO",   "ISO", "/dev_hdd0/PS3ISO",   ICON_DISC);
    add_device("packages", "PS3", "/dev_hdd0/packages", ICON_PKG);

    if (g_dev_cur >= g_dev_count) g_dev_cur = 0;
}

static int count_selected_entries(void) {
    int c = 0;
    for (int i = 0; i < g_entry_count; i++) if (g_entries[i].selected) c++;
    return c;
}

static void draw_main_ui(void) {
    gfx_draw_bg();

    /* --- TOP HEADER (Hitam Putih Minimalis) --- */
    gfx_rounded_rect(26, 18, 54, 54, 14, COL_WHITE, 0, 0);
    gfx_draw_icon(37, 29, 32, ICON_FOLDER, NULL, 1);

    gfx_text_ttf(96, 46, "NASIVA STORAGE", 32.0f, COL_WHITE, 1);
    gfx_text_ttf(98, 69, "nasivabekasi.com  |  2026", 16.0f, COL_SILVER, 0);

    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    char clk[16];
    if (tmv) snprintf(clk, sizeof(clk), "%02d:%02d", tmv->tm_hour, tmv->tm_min);
    else     snprintf(clk, sizeof(clk), "--:--");

    gfx_text_right(SCREEN_W - 28, 44, clk, 28.0f, COL_WHITE, 1);
    gfx_rounded_rect(SCREEN_W - 332, 20, 210, 30, 15, COL_DARK_GRAY, COL_CARD_BDR, 1);
    gfx_text_center(SCREEN_W - 227, 40, "NASIVA STORAGE v4.0", 13.0f, COL_WHITE, 1);

    char sub_r[64];
    snprintf(sub_r, sizeof(sub_r), "NTFS: %d drive  |  Monochrome", fs_get_ntfs_count());
    gfx_text_right(SCREEN_W - 28, 68, sub_r, 14.0f, COL_SILVER, 0);

    /* --- LEFT SIDEBAR (DEVICES) --- */
    int sx = 26, sy = 96, sw = 304, sh = 556;
    gfx_rounded_rect(sx, sy, sw, sh, 18, COL_CARD_BG, g_focus == 1 ? COL_WHITE : COL_CARD_BDR, 2);
    gfx_text_ttf(sx + 22, sy + 36, "DEVICES", 18.0f, COL_SILVER, 1);

    for (int i = 0; i < g_dev_count && i < 8; i++) {
        int dy = sy + 52 + i * 54;
        int is_cur = (i == g_dev_cur);
        int inv = (is_cur && g_focus == 1);

        if (inv) {
            gfx_rounded_rect(sx + 14, dy, sw - 28, 46, 12, COL_WHITE, 0, 0);
        } else if (is_cur) {
            gfx_rounded_rect(sx + 14, dy, sw - 28, 46, 12, COL_ROW_SEL, COL_SILVER, 1);
        }

        gfx_draw_icon(sx + 28, dy + 11, 24, g_devices[i].icon, NULL, inv);
        gfx_text_ttf(sx + 62, dy + 29, g_devices[i].label, 18.0f, inv ? COL_BLACK : COL_WHITE, is_cur ? 1 : 0);
        gfx_tag_pill(sx + sw - 82, dy + 11, 56, 24,
                     inv ? COL_BLACK : COL_DARK_GRAY,
                     inv ? COL_WHITE : COL_LIGHT,
                     g_devices[i].tag);
    }

    gfx_rounded_rect(sx + 14, sy + sh - 60, sw - 28, 44, 12, COL_PATH_BG, COL_CARD_BDR, 1);
    gfx_text_center(sx + sw / 2, sy + sh - 32, "L1: Pindah ke Devices", 14.0f, COL_SILVER, 1);

    /* --- RIGHT MAIN PANEL (FILES) --- */
    int fx = 348, fy = 96, fw = 906, fh = 556;
    gfx_rounded_rect(fx, fy, fw, fh, 18, COL_CARD_BG, g_focus == 0 ? COL_WHITE : COL_CARD_BDR, 2);

    gfx_rounded_rect(fx + 18, fy + 16, fw - 170, 38, 19, COL_PATH_BG, COL_CARD_BDR, 1);
    char disp_path[80];
    snprintf(disp_path, sizeof(disp_path), "%.62s", g_cur_path);
    gfx_text_ttf(fx + 36, fy + 41, disp_path, 17.0f, COL_WHITE, 1);

    int sel_cnt = count_selected_entries();
    char cnt_txt[48];
    if (sel_cnt > 0) snprintf(cnt_txt, sizeof(cnt_txt), "%d selected", sel_cnt);
    else             snprintf(cnt_txt, sizeof(cnt_txt), "%d items", g_entry_count);
    gfx_text_right(fx + fw - 22, fy + 41, cnt_txt, 17.0f, COL_WHITE, 1);

    int list_y = fy + 66;
    int row_h  = 60;

    if (g_entry_count == 0) {
        gfx_text_center(fx + fw / 2, list_y + 120, "Folder kosong / drive belum terbaca", 20.0f, COL_SILVER, 0);
    } else {
        for (int i = 0; i < VISIBLE_ROWS; i++) {
            int idx = g_entry_scroll + i;
            if (idx >= g_entry_count) break;
            const FileEntry *e = &g_entries[idx];
            int ry = list_y + i * (row_h + 4);
            int is_cur = (g_focus == 0 && idx == g_entry_cur);

            if (is_cur) {
                gfx_rounded_rect(fx + 18, ry, fw - 44, row_h, 12, COL_WHITE, 0, 0);
            } else {
                gfx_rounded_rect(fx + 18, ry, fw - 44, row_h, 12,
                                 e->selected ? COL_ROW_SEL : ((i % 2 == 0) ? COL_ROW_BG : COL_ROW_ALT),
                                 e->selected ? COL_SILVER : COL_DARK_GRAY, 1);
            }

            /* Cover Art untuk file .ISO, fallback ke ikon monokrom */
            char bch[4];
            int ic = get_file_icon(e, bch);
            const uint32_t *cov = (ic == ICON_ISO) ? gfx_get_iso_cover(g_cur_path, e->name) : NULL;
            if (cov) {
                gfx_blit_rgba(fx + 30, ry + 9, 42, 42, cov);
            } else {
                gfx_draw_icon(fx + 32, ry + 11, 38, ic, bch[0] ? bch : NULL, is_cur);
            }

            char nm[64];
            snprintf(nm, sizeof(nm), "%.46s", e->name);
            gfx_text_ttf(fx + 86, ry + 29, nm, 20.0f, is_cur ? COL_BLACK : COL_WHITE, 1);
            gfx_text_ttf(fx + 86, ry + 49, get_ext_label(e), 14.0f, is_cur ? COL_DARK_GRAY : COL_SILVER, 0);

            if (!e->is_dir) {
                char sz[32];
                format_bytes_str(e->size, sz, sizeof(sz));
                gfx_text_right(fx + fw - (e->selected ? 76 : 42), ry + 36, sz, 18.0f,
                               is_cur ? COL_BLACK : COL_LIGHT, 1);
            }

            if (e->selected) {
                gfx_circle(fx + fw - 48, ry + 30, 14, is_cur ? COL_BLACK : COL_WHITE);
                gfx_text_center(fx + fw - 48, ry + 36, "v", 16.0f, is_cur ? COL_WHITE : COL_BLACK, 1);
            }
        }

        if (g_entry_count > VISIBLE_ROWS) {
            int sb_x = fx + fw - 16, sb_y = list_y, sb_h = VISIBLE_ROWS * (row_h + 4) - 8;
            gfx_rounded_rect(sb_x, sb_y, 6, sb_h, 3, COL_PATH_BG, 0, 0);
            int th = (sb_h * VISIBLE_ROWS) / g_entry_count;
            if (th < 32) th = 32;
            int ms = g_entry_count - VISIBLE_ROWS;
            int ty = sb_y + ((sb_h - th) * g_entry_scroll) / (ms > 0 ? ms : 1);
            gfx_rounded_rect(sb_x, ty, 6, th, 3, COL_WHITE, 0, 0);
        }
    }

    if (g_clip_count > 0 || g_toast[0] != '\0') {
        int by = fy + fh - 44;
        gfx_rounded_rect(fx + 18, by, fw - 36, 32, 16, COL_PATH_BG, COL_CARD_BDR, 1);
        if (g_clip_count > 0) {
            char cl[64];
            snprintf(cl, sizeof(cl), "%d to %s", g_clip_count, g_clip_is_cut ? "move" : "copy");
            gfx_text_ttf(fx + 36, by + 22, cl, 15.0f, COL_WHITE, 1);
            gfx_text_right(fx + fw - 36, by + 22, "Tekan Segitiga -> Paste here", 15.0f, COL_LIGHT, 1);
        } else {
            gfx_text_ttf(fx + 36, by + 22, g_toast, 15.0f, COL_WHITE, 1);
        }
    }

    /* --- POPUP OPTIONS MENU --- */
    if (g_focus == 2) {
        int mx = 860, my = 128, mw = 376, mh = 48 + MENU_COUNT * 48;
        gfx_rounded_rect(mx, my, mw, mh, 20, 0xF5101014, COL_WHITE, 2);
        for (int i = 0; i < MENU_COUNT; i++) {
            int iy = my + 24 + i * 48;
            if (i == g_menu_cur) {
                gfx_rounded_rect(mx + 14, iy, mw - 28, 40, 12, COL_WHITE, 0, 0);
                gfx_text_ttf(mx + 34, iy + 26, MENU_ITEMS[i], 19.0f, COL_BLACK, 1);
            } else {
                uint32_t col = (i == 2 && g_clip_count == 0) ? COL_GRAY : COL_WHITE;
                gfx_text_ttf(mx + 34, iy + 26, MENU_ITEMS[i], 19.0f, col, 1);
            }
        }
    }

    /* --- BOTTOM LEGEND --- */
    int ly = 674;
    gfx_circle(44,  ly + 6, 12, COL_WHITE);     gfx_text_center(44,  ly + 11, "X", 14.0f, COL_BLACK, 1); gfx_text_ttf(62,  ly + 11, "Open",    15.0f, COL_LIGHT, 1);
    gfx_circle(138, ly + 6, 12, COL_DARK_GRAY); gfx_text_center(138, ly + 11, "O", 14.0f, COL_WHITE, 1); gfx_text_ttf(156, ly + 11, "Back",    15.0f, COL_LIGHT, 1);
    gfx_circle(232, ly + 6, 12, COL_DARK_GRAY); gfx_text_center(232, ly + 11, "S", 13.0f, COL_WHITE, 1); gfx_text_ttf(250, ly + 11, "Select",  15.0f, COL_LIGHT, 1);
    gfx_circle(340, ly + 6, 12, COL_DARK_GRAY); gfx_text_center(340, ly + 11, "T", 13.0f, COL_WHITE, 1); gfx_text_ttf(358, ly + 11, "Options", 15.0f, COL_LIGHT, 1);
    gfx_tag_pill(456, ly - 5, 36, 22, COL_DARK_GRAY, COL_WHITE, "L1"); gfx_text_ttf(500, ly + 11, "Devices", 15.0f, COL_LIGHT, 1);
    gfx_tag_pill(598, ly - 5, 62, 22, COL_DARK_GRAY, COL_WHITE, "START"); gfx_text_ttf(668, ly + 11, "Exit", 15.0f, COL_LIGHT, 1);
}

static void render_copy_modal(const CopyProgress *prog, void *userdata) {
    (void)userdata;
    sysUtilCheckCallback();
    draw_main_ui();
    gfx_blend_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK, 170);

    int ox = 240, oy = 156, ow = 800, oh = 408;
    gfx_rounded_rect(ox, oy, ow, oh, 22, 0xFF0E0E12, COL_WHITE, 2);

    gfx_text_center(ox + ow / 2, oy + 54, g_clip_is_cut ? "Moving" : "Copying", 32.0f, COL_WHITE, 1);

    char step_txt[64];
    snprintf(step_txt, sizeof(step_txt), "%d of %d", prog->current_index, prog->total_files);
    gfx_text_center(ox + ow / 2, oy + 84, step_txt, 18.0f, COL_SILVER, 1);

    char fn[64];
    snprintf(fn, sizeof(fn), "%.54s", prog->current_name);
    gfx_text_center(ox + ow / 2, oy + 120, fn, 21.0f, COL_WHITE, 1);

    int file_pct = calc_percent_u64(prog->current_file_copied, prog->current_file_size);
    gfx_progress_bar(ox + 56, oy + 144, ow - 112, 22, file_pct, COL_WHITE);

    char pct_big[16];
    snprintf(pct_big, sizeof(pct_big), "%d%%", file_pct);
    gfx_text_center(ox + ow / 2, oy + 206, pct_big, 36.0f, COL_WHITE, 1);

    char s_fc[32], s_ft[32], eta[32], stats[160];
    format_bytes_str(prog->current_file_copied, s_fc, sizeof(s_fc));
    format_bytes_str(prog->current_file_size, s_ft, sizeof(s_ft));
    format_eta_str(prog->eta_seconds, eta, sizeof(eta));
    snprintf(stats, sizeof(stats), "%s / %s  |  %.1f MB/s  |  %s", s_fc, s_ft, prog->speed_mbps, eta);
    gfx_text_center(ox + ow / 2, oy + 236, stats, 17.0f, COL_SILVER, 1);

    int tot_pct = calc_percent_u64(prog->total_copied, prog->total_bytes);
    char s_tc[32], s_tt[32], tot_line[128];
    format_bytes_str(prog->total_copied, s_tc, sizeof(s_tc));
    format_bytes_str(prog->total_bytes, s_tt, sizeof(s_tt));
    snprintf(tot_line, sizeof(tot_line), "Total Queue: %d%%  (%s / %s)", tot_pct, s_tc, s_tt);
    gfx_text_center(ox + ow / 2, oy + 280, tot_line, 16.0f, COL_LIGHT, 1);
    gfx_progress_bar(ox + 120, oy + 294, ow - 240, 14, tot_pct, COL_SILVER);

    gfx_circle(ox + ow / 2 - 44, oy + 356, 13, COL_WHITE);
    gfx_text_center(ox + ow / 2 - 44, oy + 362, "O", 15.0f, COL_BLACK, 1);
    gfx_text_ttf(ox + ow / 2 - 22, oy + 363, "Cancel", 19.0f, COL_WHITE, 1);

    gfx_flip();
}

static int check_pad_cancel(void *userdata) {
    (void)userdata;
    padInfo pi; padData pd;
    ioPadGetInfo(&pi);
    if (pi.status[0]) {
        ioPadGetData(0, &pd);
        if (pd.BTN_CIRCLE) return 1;
    }
    return !g_running;
}

static void queue_clipboard(int is_cut) {
    g_clip_count = 0;
    g_clip_is_cut = is_cut;
    int any = (count_selected_entries() > 0);
    for (int i = 0; i < g_entry_count && g_clip_count < MAX_CLIPBOARD; i++) {
        if (any ? g_entries[i].selected : (i == g_entry_cur)) {
            size_t pl = strlen(g_cur_path);
            snprintf(g_clip_paths[g_clip_count], MAX_PATH_LEN,
                     (pl > 0 && g_cur_path[pl - 1] == '/') ? "%s%s" : "%s/%s",
                     g_cur_path, g_entries[i].name);
            snprintf(g_clip_names[g_clip_count], 256, "%s", g_entries[i].name);
            g_entries[i].selected = 0;
            g_clip_count++;
        }
    }
    snprintf(g_toast, sizeof(g_toast), "%d item siap di-%s. Pindah ke folder tujuan lalu Paste here.",
             g_clip_count, is_cut ? "pindah" : "salin");
}

static void execute_paste(void) {
    if (g_clip_count == 0) return;
    CopyTask *tasks = (CopyTask *)calloc(MAX_TASKS, sizeof(CopyTask));
    if (!tasks) return;

    int task_count = 0;
    uint64_t total_bytes = 0;
    size_t dl = strlen(g_cur_path);

    for (int i = 0; i < g_clip_count; i++) {
        char dst[MAX_PATH_LEN];
        snprintf(dst, sizeof(dst), (dl > 0 && g_cur_path[dl - 1] == '/') ? "%s%s" : "%s/%s",
                 g_cur_path, g_clip_names[i]);
        fs_collect_copy_tasks(g_clip_paths[i], dst, tasks, &task_count, MAX_TASKS, &total_bytes);
    }

    if (task_count > 0) {
        int rc = fs_execute_copy_queue(tasks, task_count, total_bytes, render_copy_modal, check_pad_cancel, NULL);
        if (rc == 0) {
            if (g_clip_is_cut) {
                for (int i = 0; i < g_clip_count; i++) fs_delete_recursive(g_clip_paths[i]);
            }
            char sz[32]; format_bytes_str(total_bytes, sz, sizeof(sz));
            snprintf(g_toast, sizeof(g_toast), "Selesai! %d file (%s) berhasil diproses.", task_count, sz);
            g_clip_count = 0;
        } else if (rc == 1) {
            snprintf(g_toast, sizeof(g_toast), "Proses dibatalkan oleh pengguna.");
        } else {
            snprintf(g_toast, sizeof(g_toast), "Gagal menyalin (kode %d). Cek ruang kosong HDD.", rc);
        }
    }
    free(tasks);
    reload_files();
}

static void run_menu_action(int idx) {
    g_focus = 0;
    if (idx == 0) queue_clipboard(0);
    else if (idx == 1) queue_clipboard(1);
    else if (idx == 2) execute_paste();
    else if (idx == 3) {
        char nf[MAX_PATH_LEN];
        for (int n = 1; n < 100; n++) {
            size_t pl = strlen(g_cur_path);
            snprintf(nf, sizeof(nf), (pl > 0 && g_cur_path[pl - 1] == '/') ? "%sNewFolder_%d" : "%s/NewFolder_%d", g_cur_path, n);
            if (!fs_path_exists(nf)) { fs_mkdir_p(nf); break; }
        }
        reload_files();
        snprintf(g_toast, sizeof(g_toast), "Folder baru berhasil dibuat.");
    } else if (idx == 4) {
        int any = (count_selected_entries() > 0);
        int del = 0;
        for (int i = 0; i < g_entry_count; i++) {
            if (any ? g_entries[i].selected : (i == g_entry_cur)) {
                char p[MAX_PATH_LEN];
                size_t pl = strlen(g_cur_path);
                snprintf(p, sizeof(p), (pl > 0 && g_cur_path[pl - 1] == '/') ? "%s%s" : "%s/%s", g_cur_path, g_entries[i].name);
                fs_delete_recursive(p);
                del++;
            }
        }
        reload_files();
        snprintf(g_toast, sizeof(g_toast), "%d item dihapus.", del);
    } else if (idx == 5) {
        for (int i = 0; i < g_entry_count; i++) g_entries[i].selected = 1;
    } else if (idx == 6) {
        for (int i = 0; i < g_entry_count; i++) g_entries[i].selected = 0;
    } else if (idx == 7) {
        rebuild_devices(1);
        snprintf(g_toast, sizeof(g_toast), "Devices diperbarui (NTFS: %d drive).", fs_get_ntfs_count());
    }
}

int main(int argc, char *argv[]) {
    (void)argc; (void)argv;
    sysUtilRegisterCallback(0, sysutil_cb, NULL);
    ioPadInit(7);
    if (gfx_init() != 0) return 1;

    gfx_load_fonts("/dev_hdd0/game/NASIVA001/USRDIR/fonts/DejaVuSans.ttf",
                   "/dev_hdd0/game/NASIVA001/USRDIR/fonts/DejaVuSans-Bold.ttf");

    rebuild_devices(1);
    if (g_dev_count > 0) strncpy(g_cur_path, g_devices[0].path, sizeof(g_cur_path) - 1);
    reload_files();

    padInfo pi; padData pd;
    uint32_t prev = 0;
    uint64_t hold_start = 0, last_rep = 0;
    int dirty = 1;
    int last_min = -1;

    while (g_running) {
        sysUtilCheckCallback();
        ioPadGetInfo(&pi);
        uint32_t btn = 0;
        if (pi.status[0]) {
            ioPadGetData(0, &pd);
            if (pd.BTN_UP)       btn |= (1 << 0);
            if (pd.BTN_DOWN)     btn |= (1 << 1);
            if (pd.BTN_CROSS)    btn |= (1 << 2);
            if (pd.BTN_CIRCLE)   btn |= (1 << 3);
            if (pd.BTN_SQUARE)   btn |= (1 << 4);
            if (pd.BTN_TRIANGLE) btn |= (1 << 5);
            if (pd.BTN_L1)       btn |= (1 << 6);
            if (pd.BTN_R1)       btn |= (1 << 7);
            if (pd.BTN_START)    btn |= (1 << 8);
        }

        uint32_t p = btn & ~prev;
        uint64_t t = now_ms();

        /* Smooth D-Pad key repeat untuk tombol Atas/Bawah */
        if (btn & ((1 << 0) | (1 << 1))) {
            if (!(prev & ((1 << 0) | (1 << 1)))) {
                hold_start = t;
                last_rep = t;
            } else if ((t - hold_start) > 260 && (t - last_rep) > 65) {
                p |= (btn & ((1 << 0) | (1 << 1)));
                last_rep = t;
            }
        }
        prev = btn;

        if (p) {
            dirty = 1;
            if (p & (1 << 8)) { g_running = 0; break; }

            if (g_focus == 2) {
                if (p & (1 << 0)) g_menu_cur = (g_menu_cur + MENU_COUNT - 1) % MENU_COUNT;
                if (p & (1 << 1)) g_menu_cur = (g_menu_cur + 1) % MENU_COUNT;
                if (p & (1 << 2)) run_menu_action(g_menu_cur);
                if (p & ((1 << 3) | (1 << 5))) g_focus = 0;
            } else if (g_focus == 1) {
                if (p & (1 << 0)) { if (g_dev_cur > 0) g_dev_cur--; }
                if (p & (1 << 1)) { if (g_dev_cur + 1 < g_dev_count) g_dev_cur++; }
                if (p & ((1 << 2) | (1 << 7))) {
                    if (g_dev_count > 0) {
                        strncpy(g_cur_path, g_devices[g_dev_cur].path, sizeof(g_cur_path) - 1);
                        g_entry_cur = 0; g_entry_scroll = 0;
                        reload_files();
                    }
                    g_focus = 0;
                }
                if (p & ((1 << 3) | (1 << 6))) g_focus = 0;
            } else {
                if (p & (1 << 0)) {
                    if (g_entry_cur > 0) g_entry_cur--;
                    if (g_entry_cur < g_entry_scroll) g_entry_scroll = g_entry_cur;
                }
                if (p & (1 << 1)) {
                    if (g_entry_cur + 1 < g_entry_count) g_entry_cur++;
                    if (g_entry_cur >= g_entry_scroll + VISIBLE_ROWS) g_entry_scroll = g_entry_cur - VISIBLE_ROWS + 1;
                }
                if (p & (1 << 2)) {
                    if (g_entry_count > 0 && g_entries[g_entry_cur].is_dir) {
                        char next[MAX_PATH_LEN];
                        size_t pl = strlen(g_cur_path);
                        snprintf(next, sizeof(next), (pl > 0 && g_cur_path[pl - 1] == '/') ? "%s%s" : "%s/%s",
                                 g_cur_path, g_entries[g_entry_cur].name);
                        strncpy(g_cur_path, next, sizeof(g_cur_path) - 1);
                        g_entry_cur = 0; g_entry_scroll = 0;
                        reload_files();
                    }
                }
                if (p & (1 << 3)) {
                    size_t len = strlen(g_cur_path);
                    if (len > 1 && g_cur_path[len - 1] == '/') g_cur_path[len - 1] = '\0';
                    char *sl = strrchr(g_cur_path, '/');
                    if (sl && sl != g_cur_path) {
                        if (*(sl - 1) == ':') *(sl + 1) = '\0';
                        else *sl = '\0';
                        g_entry_cur = 0; g_entry_scroll = 0;
                        reload_files();
                    }
                }
                if (p & (1 << 4)) {
                    if (g_entry_count > 0) {
                        g_entries[g_entry_cur].selected ^= 1;
                        if (g_entry_cur + 1 < g_entry_count) g_entry_cur++;
                        if (g_entry_cur >= g_entry_scroll + VISIBLE_ROWS) g_entry_scroll = g_entry_cur - VISIBLE_ROWS + 1;
                    }
                }
                if (p & (1 << 5)) { g_focus = 2; g_menu_cur = (g_clip_count > 0) ? 2 : 0; }
                if (p & (1 << 6)) g_focus = 1;
            }
        }

        time_t nt = time(NULL);
        struct tm *tmv = localtime(&nt);
        if (tmv && tmv->tm_min != last_min) { last_min = tmv->tm_min; dirty = 1; }

        if (dirty) {
            draw_main_ui();
            gfx_flip();
            dirty = 0;
        } else {
            usleep(8000);
        }
    }

    fs_ntfs_unmount_all();
    gfx_shutdown();
    ioPadEnd();
    return 0;
}
