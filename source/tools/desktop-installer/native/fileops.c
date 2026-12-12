#define _POSIX_C_SOURCE 200112L
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Each transfer name is a menu directory followed by one file. */
static int safe_relative_file(const char *name)
{
    const char *slash = strchr(name, '/');
    if (!slash || slash == name || !slash[1] || strchr(slash+1, '/')) return 0;
    if ((slash-name == 1 && name[0] == '.') ||
        (slash-name == 2 && !strncmp(name,"..",2)) ||
        !strcmp(slash+1,".") || !strcmp(slash+1,"..")) return 0;
    return name[strspn(name,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-/")] == 0;
}

static int copy_bytes(FILE *in, FILE *out, uintmax_t count)
{
    unsigned char buffer[16384];
    while (count) {
        const size_t size = count > sizeof buffer ? sizeof buffer : (size_t)count;
        if (fread(buffer,1,size,in) != size || fwrite(buffer,1,size,out) != size) return 0;
        count -= size;
    }
    return 1;
}

static int emit_file(const char *path)
{
    struct stat info;
    if (lstat(path,&info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0) return 0;
    FILE *file = fopen(path,"rb");
    if (!file) return 0;
    int ok = printf("%" PRIuMAX " %o\n",(uintmax_t)info.st_size,(unsigned)info.st_mode&0777u) >= 0 &&
             copy_bytes(file,stdout,(uintmax_t)info.st_size) && fgetc(file) == EOF && !ferror(file);
    return fclose(file) == 0 && ok;
}

static int stage_file(const char *path, uintmax_t size, unsigned mode)
{
    int fd = open(path,O_CREAT|O_EXCL|O_WRONLY,0600);
    if (fd < 0) return 0;
    FILE *file = fdopen(fd,"wb");
    if (!file) { close(fd); return 0; }
    int ok = copy_bytes(stdin,file,size) && fflush(file) == 0 && fchmod(fd,mode) == 0;
    return fclose(file) == 0 && ok;
}

/* The desktop verifies both the staged files and the live names byte for
 * byte. Framing the sizes prevents data shifting between adjacent files. */
static int transfer_files(const char *root, int stage)
{
    char line[192], name[128], path[512];
    while (fgets(line,sizeof line,stdin)) {
        size_t used = strlen(line);
        if (!used || line[used-1] != '\n') return 1;
        line[used-1] = 0;
        uintmax_t bytes = 0;
        unsigned mode = 0;
        char extra;
        if (stage) {
            if (sscanf(line,"%127s %" SCNuMAX " %o%c",name,&bytes,&mode,&extra) != 3 ||
                (mode != 0644 && mode != 0755)) return 1;
        } else {
            if (used > sizeof name) return 1;
            memcpy(name,line,used);
        }
        if (!safe_relative_file(name)) return 1;
        int length = snprintf(path,sizeof path,"%s/%s",root,name);
        if (length < 0 || (size_t)length >= sizeof path) return 1;
        if ((stage && !stage_file(path,bytes,mode)) || !emit_file(path)) {
            fprintf(stderr,"Could not %s %s\n",stage ? "stage" : "read",name);
            return 1;
        }
    }
    return ferror(stdin) || fflush(stdout) != 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "check") == 0)
        return 0;

    if (argc == 3 && strcmp(argv[1], "unlock") == 0) {
        if (rmdir(argv[2]) == 0)
            return 0;
        perror(argv[2]);
        return 1;
    }

    if (argc == 4 && strcmp(argv[1], "move") == 0) {
        struct stat destination;
        if (lstat(argv[3], &destination) == 0) {
            fprintf(stderr, "Destination already exists: %s\n", argv[3]);
            return 1;
        }
        if (errno != ENOENT) {
            perror(argv[3]);
            return 1;
        }
        if (rename(argv[2], argv[3]) == 0)
            return 0;
        fprintf(stderr, "Could not rename %s to %s: %s\n",
                argv[2], argv[3], strerror(errno));
        return 1;
    }

    if (argc == 3 && strcmp(argv[1],"stage") == 0)
        return transfer_files(argv[2],1);
    if (argc == 3 && strcmp(argv[1],"readback") == 0)
        return transfer_files(argv[2],0);

    fputs("Usage: gaugedeck-fileops check | unlock DIR | move SOURCE DEST | stage DIR | readback DIR\n", stderr);
    return 2;
}
