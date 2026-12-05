#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../include/fs_ops.h"

int main(void) {
    char tid[10] = {0};
    assert(extract_ps3_title_id("Apache Air Assault [BLES00937].iso", tid) == 1);
    assert(strcmp(tid, "BLES00937") == 0);
    assert(extract_ps3_title_id("Blades of Time (Europe) (BLES01395).iso", tid) == 1);
    assert(strcmp(tid, "BLES01395") == 0);
    assert(extract_ps3_title_id("RandomFolder", tid) == 0);

    uint64_t a = 4ULL * 1024ULL * 1024ULL * 1024ULL;
    assert(calc_percent_u64(a / 2, a) == 50);
    assert(calc_percent_u64(a, a) == 100);
    printf("V4_HOST_TEST_PASSED\n");
    return 0;
}
