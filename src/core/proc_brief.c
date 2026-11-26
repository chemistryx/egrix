#include "core/proc_brief.h"
#include "llm/mask.h"

#include <stdio.h>
#include <string.h>

static void fill_cmdline(const char *cmdline, char *out, size_t size);
static void fill_parent(const struct eg_proc_info *pi, char *out, size_t size);


void proc_brief_fill(const struct eg_proc_info *pi, struct eg_proc_brief *out)
{
    fill_cmdline(pi->cmdline, out->cmdline, sizeof(out->cmdline));
    fill_parent(pi, out->parent, sizeof(out->parent));
    snprintf(out->cwd, sizeof(out->cwd), "%.*s", EG_BRIEF_CWD_LEN - 1,
             pi->cwd);
}


// 마스킹 후 size에 맞게 자르고, 잘렸으면 끝을 "..."로 표시
static void fill_cmdline(const char *cmdline, char *out, size_t size)
{
    char masked[EG_CMDLINE_LEN];
    mask_cmdline(cmdline, masked, sizeof(masked));

    size_t len = strlen(masked);
    if (len < size) {
        memcpy(out, masked, len + 1);
        return;
    }
    memcpy(out, masked, size - 4);
    memcpy(out + size - 4, "...", 4);
}

static void fill_parent(const struct eg_proc_info *pi, char *out, size_t size)
{
    out[0] = '\0';
    for (int i = 0; i < pi->chain_len; i++) {
        size_t used = strlen(out);
        snprintf(out + used, size - used, "%s%s", (i > 0) ? " <- " : "",
                 pi->chain[i]);
    }
}
