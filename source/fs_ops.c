#include "fs_ops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef USE_NTFS
#include "ntfs.h"
static ntfs_md *g_ntfs_mounts = NULL;
static int      g_ntfs_count  = 0;
#endif

int calc_percent_u64(uint64_t copied, uint64_t total) {
    if (total == 0) return 100;
    if (copied >= total) return 100;
    double pct = ((double)copied * 100.0) / (double)total;
    int ipct = (int)pct;
    if (ipct < 0) ipct = 0;
    if (ipct > 100) ipct = 100;
    return ipct;
}

void format_bytes_str(uint64_t bytes, char *out, size_t out_len) {
    const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double val = (double)bytes;
    int u = 0;
    while (val >= 1024.0 && u < 4) {
        val /= 1024.0;
        u++;
    }
    if (u == 0) snprintf(out, out_len, "%llu B", (unsigned long long)bytes);
    else        snprintf(out, out_len, "%.2f %s", val, units[u]);
}

void format_eta_str(uint32_t seconds, char *out, size_t out_len) {
    if (seconds == 0 || seconds > 86400 * 7) {
        snprintf(out, out_len, "--:--");
        return;
    }
    uint32_t h = seconds / 3600;
    uint32_t m = (seconds % 3600) / 60;
    uint32_t s = seconds % 60;
    if (h > 0) snprintf(out, out_len, "%uh %02um %02us", h, m, s);
    else       snprintf(out, out_len, "%um %02us left", m, s);
}

static double get_time_sec(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec + ((double)tv.tv_usec / 1e6);
}

int fs_ntfs_mount_all(void) {
#ifdef USE_NTFS
    fs_ntfs_unmount_all();
    g_ntfs_count = ntfsMountAll(&g_ntfs_mounts, NTFS_DEFAULT | NTFS_RECOVER);
    if (g_ntfs_count < 0) g_ntfs_count = 0;
    return g_ntfs_count;
#else
    return 0;
#endif
}

void fs_ntfs_unmount_all(void) {
#ifdef USE_NTFS
    if (g_ntfs_mounts) {
        for (int i = 0; i < g_ntfs_count; i++) ntfsUnmount(g_ntfs_mounts[i].name, 1);
        free(g_ntfs_mounts);
        g_ntfs_mounts = NULL;
    }
    g_ntfs_count = 0;
#endif
}

int fs_get_ntfs_count(void) {
#ifdef USE_NTFS
    return g_ntfs_count;
#else
    return 0;
#endif
}

const char *fs_get_ntfs_name(int index) {
#ifdef USE_NTFS
    if (index >= 0 && index < g_ntfs_count && g_ntfs_mounts) return g_ntfs_mounts[index].name;
#else
    (void)index;
#endif
    return NULL;
}

#ifdef USE_NTFS
static int is_ntfs_path(const char *path) {
    if (!path) return 0;
    const char *p = (path[0] == '/') ? (path + 1) : path;
    return (strncmp(p, "ntfs", 4) == 0 || strncmp(p, "ext", 3) == 0);
}

static const char *ntfs_norm(const char *path, char *buf, size_t len) {
    const char *p = (path[0] == '/') ? (path + 1) : path;
    size_t plen = strlen(p);
    if (plen > 0 && p[plen - 1] == ':') snprintf(buf, len, "%s/", p);
    else                                snprintf(buf, len, "%s", p);
    return buf;
}
#endif

static void join_path(const char *base, const char *name, char *out, size_t out_len) {
    size_t blen = strlen(base);
    if (blen > 0 && base[blen - 1] == '/') snprintf(out, out_len, "%s%s", base, name);
    else                                   snprintf(out, out_len, "%s/%s", base, name);
}

int fs_path_exists(const char *path) {
#ifdef USE_NTFS
    if (is_ntfs_path(path)) {
        char npath[MAX_PATH_LEN];
        ntfs_norm(path, npath, sizeof(npath));
        struct stat st;
        return (ps3ntfs_stat(npath, &st) == 0) ? 1 : 0;
    }
#endif
    struct stat st;
    return (stat(path, &st) == 0) ? 1 : 0;
}

static int entry_cmp(const void *a, const void *b) {
    const FileEntry *ea = (const FileEntry *)a;
    const FileEntry *eb = (const FileEntry *)b;
    if (ea->is_dir != eb->is_dir) return eb->is_dir - ea->is_dir;
    return strcasecmp(ea->name, eb->name);
}

int fs_list_dir(const char *path, FileEntry *entries, int max_entries) {
    int count = 0;

#ifdef USE_NTFS
    if (is_ntfs_path(path)) {
        char npath[MAX_PATH_LEN];
        ntfs_norm(path, npath, sizeof(npath));
        DIR_ITER *pdir = ps3ntfs_diropen(npath);
        if (!pdir) return 0;

        char fname[256];
        struct stat st;
        while (count < max_entries && ps3ntfs_dirnext(pdir, fname, &st) == 0) {
            if (strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) continue;
            memset(&entries[count], 0, sizeof(FileEntry));
            strncpy(entries[count].name, fname, sizeof(entries[count].name) - 1);
            entries[count].is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
            entries[count].size   = (uint64_t)st.st_size;
            count++;
        }
        ps3ntfs_dirclose(pdir);
        if (count > 1) qsort(entries, (size_t)count, sizeof(FileEntry), entry_cmp);
        return count;
    }
#endif

    DIR *dir = opendir(path);
    if (!dir) return 0;

    struct dirent *dent = NULL;
    while (count < max_entries && (dent = readdir(dir)) != NULL) {
        if (strcmp(dent->d_name, ".") == 0 || strcmp(dent->d_name, "..") == 0) continue;
        memset(&entries[count], 0, sizeof(FileEntry));
        strncpy(entries[count].name, dent->d_name, sizeof(entries[count].name) - 1);

        char full[MAX_PATH_LEN];
        join_path(path, dent->d_name, full, sizeof(full));
        struct stat st;
        if (stat(full, &st) == 0) {
            entries[count].is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
            entries[count].size   = (uint64_t)st.st_size;
        }
        count++;
    }
    closedir(dir);

    if (count > 1) qsort(entries, (size_t)count, sizeof(FileEntry), entry_cmp);
    return count;
}

int fs_mkdir_p(const char *path) {
    char tmp[MAX_PATH_LEN];
#ifdef USE_NTFS
    if (is_ntfs_path(path)) {
        ntfs_norm(path, tmp, sizeof(tmp));
        char *colon = strchr(tmp, ':');
        char *start = colon ? (colon + 2) : (tmp + 1);
        for (char *p = start; *p; p++) {
            if (*p == '/') { *p = '\0'; ps3ntfs_mkdir(tmp, 0777); *p = '/'; }
        }
        ps3ntfs_mkdir(tmp, 0777);
        return 0;
    }
#endif
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    size_t len = strlen(tmp);
    if (len > 1 && tmp[len - 1] == '/') tmp[len - 1] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
    return 0;
}

int fs_delete_recursive(const char *path) {
#ifdef USE_NTFS
    if (is_ntfs_path(path)) {
        char npath[MAX_PATH_LEN];
        ntfs_norm(path, npath, sizeof(npath));
        struct stat st;
        if (ps3ntfs_stat(npath, &st) != 0) return -1;
        if (!S_ISDIR(st.st_mode)) return ps3ntfs_unlink(npath);

        DIR_ITER *pdir = ps3ntfs_diropen(npath);
        if (!pdir) return -1;
        char fname[256];
        struct stat cst;
        while (ps3ntfs_dirnext(pdir, fname, &cst) == 0) {
            if (strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) continue;
            char child[MAX_PATH_LEN];
            join_path(npath, fname, child, sizeof(child));
            fs_delete_recursive(child);
        }
        ps3ntfs_dirclose(pdir);
        return ps3ntfs_unlink(npath);
    }
#endif
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    if (!S_ISDIR(st.st_mode)) return unlink(path);

    DIR *dir = opendir(path);
    if (!dir) return -1;
    struct dirent *dent = NULL;
    while ((dent = readdir(dir)) != NULL) {
        if (strcmp(dent->d_name, ".") == 0 || strcmp(dent->d_name, "..") == 0) continue;
        char child[MAX_PATH_LEN];
        join_path(path, dent->d_name, child, sizeof(child));
        fs_delete_recursive(child);
    }
    closedir(dir);
    return rmdir(path);
}

int fs_collect_copy_tasks(const char *src_path, const char *dst_path,
                          CopyTask *tasks, int *task_count, int max_tasks,
                          uint64_t *total_bytes_out) {
#ifdef USE_NTFS
    if (is_ntfs_path(src_path)) {
        char nsrc[MAX_PATH_LEN];
        ntfs_norm(src_path, nsrc, sizeof(nsrc));
        struct stat st;
        if (ps3ntfs_stat(nsrc, &st) != 0) return -1;
        if (!S_ISDIR(st.st_mode)) {
            if (*task_count >= max_tasks) return -2;
            CopyTask *t = &tasks[*task_count];
            strncpy(t->src_path, src_path, MAX_PATH_LEN - 1);
            t->src_path[MAX_PATH_LEN - 1] = '\0';
            strncpy(t->dst_path, dst_path, MAX_PATH_LEN - 1);
            t->dst_path[MAX_PATH_LEN - 1] = '\0';
            t->file_size = (uint64_t)st.st_size;
            *total_bytes_out += t->file_size;
            (*task_count)++;
            return 0;
        }
        fs_mkdir_p(dst_path);
        DIR_ITER *pdir = ps3ntfs_diropen(nsrc);
        if (!pdir) return -1;
        char fname[256];
        struct stat cst;
        while (ps3ntfs_dirnext(pdir, fname, &cst) == 0) {
            if (strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) continue;
            char next_src[MAX_PATH_LEN], next_dst[MAX_PATH_LEN];
            join_path(src_path, fname, next_src, sizeof(next_src));
            join_path(dst_path, fname, next_dst, sizeof(next_dst));
            fs_collect_copy_tasks(next_src, next_dst, tasks, task_count, max_tasks, total_bytes_out);
        }
        ps3ntfs_dirclose(pdir);
        return 0;
    }
#endif
    struct stat st;
    if (stat(src_path, &st) != 0) return -1;
    if (!S_ISDIR(st.st_mode)) {
        if (*task_count >= max_tasks) return -2;
        CopyTask *t = &tasks[*task_count];
        strncpy(t->src_path, src_path, MAX_PATH_LEN - 1);
        t->src_path[MAX_PATH_LEN - 1] = '\0';
        strncpy(t->dst_path, dst_path, MAX_PATH_LEN - 1);
        t->dst_path[MAX_PATH_LEN - 1] = '\0';
        t->file_size = (uint64_t)st.st_size;
        *total_bytes_out += t->file_size;
        (*task_count)++;
        return 0;
    }
    fs_mkdir_p(dst_path);
    DIR *dir = opendir(src_path);
    if (!dir) return -1;
    struct dirent *dent = NULL;
    while ((dent = readdir(dir)) != NULL) {
        if (strcmp(dent->d_name, ".") == 0 || strcmp(dent->d_name, "..") == 0) continue;
        char next_src[MAX_PATH_LEN], next_dst[MAX_PATH_LEN];
        join_path(src_path, dent->d_name, next_src, sizeof(next_src));
        join_path(dst_path, dent->d_name, next_dst, sizeof(next_dst));
        fs_collect_copy_tasks(next_src, next_dst, tasks, task_count, max_tasks, total_bytes_out);
    }
    closedir(dir);
    return 0;
}

typedef struct { int use_ntfs; int ntfs_fd; FILE *fp; } DualFile;

static int df_open_read(DualFile *df, const char *path) {
    memset(df, 0, sizeof(*df)); df->ntfs_fd = -1;
#ifdef USE_NTFS
    if (is_ntfs_path(path)) {
        char npath[MAX_PATH_LEN]; ntfs_norm(path, npath, sizeof(npath));
        df->use_ntfs = 1; df->ntfs_fd = ps3ntfs_open(npath, O_RDONLY, 0);
        return (df->ntfs_fd >= 0) ? 0 : -1;
    }
#endif
    df->fp = fopen(path, "rb");
    return df->fp ? 0 : -1;
}

static int df_open_write(DualFile *df, const char *path) {
    memset(df, 0, sizeof(*df)); df->ntfs_fd = -1;
#ifdef USE_NTFS
    if (is_ntfs_path(path)) {
        char npath[MAX_PATH_LEN]; ntfs_norm(path, npath, sizeof(npath));
        df->use_ntfs = 1; df->ntfs_fd = ps3ntfs_open(npath, O_WRONLY | O_CREAT | O_TRUNC, 0);
        return (df->ntfs_fd >= 0) ? 0 : -1;
    }
#endif
    df->fp = fopen(path, "wb");
    return df->fp ? 0 : -1;
}

static ssize_t df_read(DualFile *df, void *buf, size_t len) {
#ifdef USE_NTFS
    if (df->use_ntfs) return ps3ntfs_read(df->ntfs_fd, buf, len);
#endif
    return (ssize_t)fread(buf, 1, len, df->fp);
}

static ssize_t df_write(DualFile *df, const void *buf, size_t len) {
#ifdef USE_NTFS
    if (df->use_ntfs) return ps3ntfs_write(df->ntfs_fd, buf, len);
#endif
    return (ssize_t)fwrite(buf, 1, len, df->fp);
}

static void df_close(DualFile *df) {
#ifdef USE_NTFS
    if (df->use_ntfs) { if (df->ntfs_fd >= 0) ps3ntfs_close(df->ntfs_fd); df->ntfs_fd = -1; return; }
#endif
    if (df->fp) { fclose(df->fp); df->fp = NULL; }
}

int fs_execute_copy_queue(const CopyTask *tasks, int task_count, uint64_t total_bytes,
                          ProgressCallback on_progress,
                          CancelCheckCallback check_cancel,
                          void *userdata) {
    uint8_t *buf = (uint8_t *)malloc(COPY_BUF_SIZE);
    if (!buf) return -1;

    CopyProgress prog;
    memset(&prog, 0, sizeof(prog));
    prog.total_files = task_count;
    prog.total_bytes = total_bytes;

    double start_time = get_time_sec();
    double last_ui_time = 0.0;
    int result = 0;

    for (int i = 0; i < task_count; i++) {
        const CopyTask *task = &tasks[i];

        /* FIX UTAMA: Reset progress file aktif ke 0% setiap ganti ISO! */
        prog.current_index       = i + 1;
        prog.current_file_size   = task->file_size;
        prog.current_file_copied = 0;

        const char *slash = strrchr(task->src_path, '/');
        strncpy(prog.current_name, slash ? (slash + 1) : task->src_path, sizeof(prog.current_name) - 1);
        prog.current_name[sizeof(prog.current_name) - 1] = '\0';

        char dst_parent[MAX_PATH_LEN];
        strncpy(dst_parent, task->dst_path, sizeof(dst_parent) - 1);
        dst_parent[sizeof(dst_parent) - 1] = '\0';
        char *last_sl = strrchr(dst_parent, '/');
        if (last_sl && last_sl != dst_parent) { *last_sl = '\0'; fs_mkdir_p(dst_parent); }

        if (on_progress) on_progress(&prog, userdata);

        DualFile f_in, f_out;
        if (df_open_read(&f_in, task->src_path) != 0) { result = -2; break; }
        if (df_open_write(&f_out, task->dst_path) != 0) { df_close(&f_in); result = -3; break; }

        ssize_t nread = 0;
        while ((nread = df_read(&f_in, buf, COPY_BUF_SIZE)) > 0) {
            if (check_cancel && check_cancel(userdata)) { prog.cancelled = 1; result = 1; break; }
            if (df_write(&f_out, buf, (size_t)nread) != nread) { result = -4; break; }

            prog.current_file_copied += (uint64_t)nread;
            prog.total_copied        += (uint64_t)nread;

            double now = get_time_sec();
            if ((now - last_ui_time) >= 0.12 || prog.current_file_copied >= prog.current_file_size) {
                double elapsed = now - start_time;
                if (elapsed < 0.05) elapsed = 0.05;
                double bps = (double)prog.total_copied / elapsed;
                prog.speed_mbps = bps / (1024.0 * 1024.0);
                if (bps > 1.0 && prog.total_bytes > prog.total_copied) {
                    prog.eta_seconds = (uint32_t)((double)(prog.total_bytes - prog.total_copied) / bps);
                } else {
                    prog.eta_seconds = 0;
                }
                if (on_progress) on_progress(&prog, userdata);
                last_ui_time = now;
            }
        }

        df_close(&f_out);
        df_close(&f_in);

        if (prog.cancelled) { fs_delete_recursive(task->dst_path); break; }
        if (result != 0) break;
    }

    if (result == 0 && on_progress) on_progress(&prog, userdata);
    free(buf);
    return result;
}


#include <ctype.h>

int extract_ps3_title_id(const char *filename, char out_id[10]) {
    if (!filename) return 0;
    size_t len = strlen(filename);
    if (len < 9) return 0;
    const char *prefixes[] = {"BLES","BLUS","BCES","BCUS","BLJM","BCJS","BLAS","BCAS","NPEB","NPUB","NPJB","NPEA","NPUA"};
    int np = (int)(sizeof(prefixes) / sizeof(prefixes[0]));

    for (size_t i = 0; i + 9 <= len; i++) {
        for (int p = 0; p < np; p++) {
            if (strncasecmp(filename + i, prefixes[p], 4) == 0) {
                int ok = 1;
                for (int d = 4; d < 9; d++) {
                    if (!isdigit((unsigned char)filename[i + d])) { ok = 0; break; }
                }
                if (ok) {
                    for (int k = 0; k < 4; k++) out_id[k] = (char)toupper((unsigned char)filename[i + k]);
                    for (int k = 4; k < 9; k++) out_id[k] = filename[i + k];
                    out_id[9] = '\0';
                    return 1;
                }
            }
        }
    }
    return 0;
}

unsigned char *fs_read_small_file(const char *path, size_t max_bytes, size_t *out_len) {
    if (out_len) *out_len = 0;
    DualFile df;
    if (df_open_read(&df, path) != 0) return NULL;

    unsigned char *buf = (unsigned char *)malloc(max_bytes);
    if (!buf) { df_close(&df); return NULL; }

    size_t total = 0;
    while (total < max_bytes) {
        ssize_t n = df_read(&df, buf + total, max_bytes - total);
        if (n <= 0) break;
        total += (size_t)n;
    }
    df_close(&df);

    if (total == 0) { free(buf); return NULL; }
    if (out_len) *out_len = total;
    return buf;
}
