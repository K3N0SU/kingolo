#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "fs/vfs.h"
#include "fs/initfs.h"

struct VNode {
    char name[64];
    int dir;
    char *data;
    size_t len, cap;
    VNode *parent, *child, *next;
};

static VNode root = { "/", 1, 0, 0, 0, 0, 0, 0 };
static size_t total;

void vfs_join(const char *cwd, const char *rel, char *out, size_t cap)
{
    char tmp[512];
    if (rel[0] == '/') snprintf(tmp, sizeof tmp, "%s", rel);
    else snprintf(tmp, sizeof tmp, "%s/%s", cwd, rel);
    const char *parts[64];
    int lens[64], n = 0;
    for (const char *p = tmp; *p;) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        int l = (int)(p - s);
        if (l == 1 && s[0] == '.') continue;
        if (l == 2 && s[0] == '.' && s[1] == '.') { if (n) n--; continue; }
        if (n < 64) { parts[n] = s; lens[n] = l; n++; }
    }
    size_t o = 0;
    if (n == 0 && cap > 1) { out[0] = '/'; out[1] = 0; return; }
    for (int i = 0; i < n && o + 1 < cap; i++) {
        out[o++] = '/';
        for (int k = 0; k < lens[i] && o + 1 < cap; k++) out[o++] = parts[i][k];
    }
    out[o] = 0;
}

static VNode *find_child(VNode *dir, const char *name, int len)
{
    for (VNode *c = dir->child; c; c = c->next)
        if ((int)strlen(c->name) == len && strncmp(c->name, name, (size_t)len) == 0) return c;
    return NULL;
}

static VNode *walk(const char *path, int create, int last_is_dir)
{
    char norm[512];
    vfs_join("/", path, norm, sizeof norm);
    VNode *cur = &root;
    const char *p = norm;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        int len = (int)(p - s);
        int last = *p == 0;
        if (!cur->dir) return NULL;
        VNode *c = find_child(cur, s, len);
        if (!c) {
            if (!create) return NULL;
            c = calloc(1, sizeof *c);
            if (!c) return NULL;
            int nl = len < 63 ? len : 63;
            memcpy(c->name, s, (size_t)nl);
            c->dir = last ? last_is_dir : 1;
            c->parent = cur;
            VNode **link = &cur->child;
            while (*link && ((*link)->dir > c->dir || ((*link)->dir == c->dir && strcmp((*link)->name, c->name) < 0)))
                link = &(*link)->next;
            c->next = *link;
            *link = c;
        }
        cur = c;
    }
    return cur;
}

VNode *vfs_lookup(const char *path) { return walk(path, 0, 0); }
int vfs_is_dir(const VNode *n) { return n && n->dir; }
const char *vfs_name(const VNode *n) { return n->name; }
size_t vfs_size(const VNode *n) { return n->len; }
const char *vfs_data(const VNode *n) { return n->data ? n->data : ""; }

int vfs_write(const char *path, const char *data, size_t len)
{
    VNode *n = walk(path, 1, 0);
    if (!n || n->dir) return -1;
    if (len + 1 > n->cap) {
        char *d = realloc(n->data, len + 1);
        if (!d) return -1;
        n->data = d;
        n->cap = len + 1;
    }
    total += len;
    total -= n->len;
    memcpy(n->data, data, len);
    n->data[len] = 0;
    n->len = len;
    return 0;
}

char *vfs_read(const char *path, size_t *len)
{
    VNode *n = vfs_lookup(path);
    if (!n || n->dir) return NULL;
    char *d = malloc(n->len + 1);
    if (!d) return NULL;
    memcpy(d, vfs_data(n), n->len);
    d[n->len] = 0;
    if (len) *len = n->len;
    return d;
}

int vfs_mkdir(const char *path)
{
    VNode *n = walk(path, 1, 1);
    return n && n->dir ? 0 : -1;
}

int vfs_remove(const char *path)
{
    VNode *n = vfs_lookup(path);
    if (!n || n == &root || (n->dir && n->child)) return -1;
    VNode **link = &n->parent->child;
    while (*link != n) link = &(*link)->next;
    *link = n->next;
    total -= n->len;
    free(n->data);
    free(n);
    return 0;
}

int vfs_list(const char *path, VNode **out, int max)
{
    VNode *d = vfs_lookup(path);
    if (!d || !d->dir) return -1;
    int n = 0;
    for (VNode *c = d->child; c && n < max; c = c->next) out[n++] = c;
    return n;
}

size_t vfs_total_bytes(void) { return total; }

void vfs_init(void)
{
    int files = 0;
    for (const InitFile *f = initfs_files; f->path; f++, files++) vfs_write(f->path, (const char *)f->data, f->size);
    int mounted = 0;
    for (int i = 0; i < g_boot->nfiles; i++) {
        char path[128];
        snprintf(path, sizeof path, "%s%s", g_boot->files[i].path[0] == '/' ? "" : "/", g_boot->files[i].path);
        if (vfs_write(path, g_boot->files[i].data, g_boot->files[i].size) == 0) mounted++;
    }
    const char *dirs[] = { "/home", "/home/projects", "/home/games", "/home/documents", "/tmp", "/trash", "/wallpapers" };
    for (size_t i = 0; i < ARRAY_LEN(dirs); i++) vfs_mkdir(dirs[i]);
    kprintf("vfs: %d built-in files, %d from the boot volume, %zu bytes\n", files, mounted, total);
}
