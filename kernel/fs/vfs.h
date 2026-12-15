#ifndef FS_VFS_H
#define FS_VFS_H
#include <stddef.h>

typedef struct VNode VNode;

void vfs_init(void);
VNode *vfs_lookup(const char *path);
int vfs_is_dir(const VNode *n);
const char *vfs_name(const VNode *n);
size_t vfs_size(const VNode *n);
const char *vfs_data(const VNode *n);

char *vfs_read(const char *path, size_t *len);
int vfs_write(const char *path, const char *data, size_t len);
int vfs_mkdir(const char *path);
int vfs_remove(const char *path);

int vfs_list(const char *path, VNode **out, int max);

void vfs_join(const char *cwd, const char *rel, char *out, size_t cap);
size_t vfs_total_bytes(void);

#endif
