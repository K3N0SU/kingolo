#ifndef FS_INITFS_H
#define FS_INITFS_H
typedef struct {
    const char *path;
    const unsigned char *data;
    unsigned long size;
} InitFile;
extern const InitFile initfs_files[];
#endif
