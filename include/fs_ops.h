#ifndef PS3FM_FS_OPS_H
#define PS3FM_FS_OPS_H

#include <stdint.h>
#include <stddef.h>

#define MAX_PATH_LEN    512
#define MAX_ENTRIES     1024
#define COPY_BUF_SIZE   (2 * 1024 * 1024)

typedef struct {
    char     name[256];
    uint64_t size;
    int      is_dir;
    int      selected;
} FileEntry;

typedef struct {
    char     src_path[MAX_PATH_LEN];
    char     dst_path[MAX_PATH_LEN];
    uint64_t file_size;
} CopyTask;

typedef struct {
    int      current_index;
    int      total_files;
    char     current_name[256];

    uint64_t current_file_size;
    uint64_t current_file_copied;

    uint64_t total_bytes;
    uint64_t total_copied;

    double   speed_mbps;
    uint32_t eta_seconds;
    int      cancelled;
} CopyProgress;

typedef void (*ProgressCallback)(const CopyProgress *prog, void *userdata);
typedef int  (*CancelCheckCallback)(void *userdata);

int  calc_percent_u64(uint64_t copied, uint64_t total);
void format_bytes_str(uint64_t bytes, char *out, size_t out_len);
void format_eta_str(uint32_t seconds, char *out, size_t out_len);
int  extract_ps3_title_id(const char *filename, char out_id[10]);

int  fs_ntfs_mount_all(void);
void fs_ntfs_unmount_all(void);
int  fs_get_ntfs_count(void);
const char *fs_get_ntfs_name(int index);

int  fs_list_dir(const char *path, FileEntry *entries, int max_entries);
int  fs_mkdir_p(const char *path);
int  fs_delete_recursive(const char *path);
int  fs_path_exists(const char *path);
unsigned char *fs_read_small_file(const char *path, size_t max_bytes, size_t *out_len);

int  fs_collect_copy_tasks(const char *src_path, const char *dst_path,
                           CopyTask *tasks, int *task_count, int max_tasks,
                           uint64_t *total_bytes_out);

int  fs_execute_copy_queue(const CopyTask *tasks, int task_count, uint64_t total_bytes,
                           ProgressCallback on_progress,
                           CancelCheckCallback check_cancel,
                           void *userdata);

#endif /* PS3FM_FS_OPS_H */
