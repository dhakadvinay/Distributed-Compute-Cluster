#include "hash.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int get_file_info(const char *filepath, uint32_t *out_size, char *out_hash, size_t hash_sz) {
    if (!filepath || !out_size || !out_hash || hash_sz < MAX_HASH_LEN) {
        return -1;
    }

    struct stat st;
    if (stat(filepath, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    *out_size = (uint32_t)st.st_size;

    char cmd[512];
    /* Cross-platform: sha256sum for Linux, shasum -a 256 for macOS */
    snprintf(cmd, sizeof(cmd),
             "sha256sum '%s' 2>/dev/null || shasum -a 256 '%s' 2>/dev/null",
             filepath, filepath);

    FILE *f = popen(cmd, "r");
    if (!f) return -1;

    out_hash[0] = '\0';
    if (fscanf(f, "%64s", out_hash) != 1) {
        pclose(f);
        return -1;
    }
    pclose(f);

    if (strlen(out_hash) < 40) return -1;
    return 0;
}