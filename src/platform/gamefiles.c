/* The game's files on disk and built in: see gamefiles.h */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#include "gamefiles.h"

struct VFile {
    FILE *f;                            /* a file on disk, or */
    const GameFile *g;                  /* a built-in one, read from memory */
    long pos;
    char path[800];                     /* where a built-in file goes when written to */
};

static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':') b = p + 1;
    return b;
}

const GameFile *game_files = game_files_builtin;

/* "dir/NAME" in the case it has there (as given, upper or lower case), opened for reading */
static FILE *open_any_case(const char *dir, const char *name, char *path, size_t size)
{
    char n[16];
    size_t len = strlen(dir);
    const char *sep = len && (dir[len - 1] == '/' || dir[len - 1] == '\\') ? "" : "/";
    for (int variant = 0; variant < 2; variant++) {
        size_t i = 0;
        for (; name[i] && i + 1 < sizeof n; i++)
            n[i] = (char)(variant ? tolower((unsigned char)name[i]) : name[i]);
        n[i] = 0;
        snprintf(path, size, "%s%s%s", dir, sep, n);
        FILE *f = fopen(path, "rb");
        if (f) return f;
    }
    return NULL;
}

int game_files_in_dir(const char *dir)
{
    static const char *const names[] = {"ARMOUR", "FILM", "PSYG"};
    char path[1100];
    for (int i = 0; i < 3; i++) {
        FILE *f = open_any_case(dir, names[i], path, sizeof path);
        if (!f) return 0;
        fclose(f);
    }
    return 1;
}

#define MAX_LOADED 64
#define MAX_LOADED_SIZE (4l << 20)

/* The whole file in a malloc'd buffer, NULL if it cannot be read or is empty or too large */
static uint8_t *read_all(FILE *f, long *size)
{
    uint8_t *d = NULL;
    long n = -1;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && n <= MAX_LOADED_SIZE && fseek(f, 0, SEEK_SET) == 0
        && (d = malloc((size_t)n)) != NULL && fread(d, 1, (size_t)n, f) != (size_t)n) {
        free(d);
        d = NULL;
    }
    fclose(f);
    *size = n;
    return d;
}

/* "name" as an upper case DOS 8.3 name into out[13]; 0 if it is not one */
static int dos_83(const char *name, char out[13])
{
    const char *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name), ext = dot ? strlen(dot + 1) : 0;
    if (base == 0 || base > 8 || ext > 3 || (dot && strchr(dot + 1, '.'))) return 0;
    size_t i = 0;
    for (; name[i]; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c <= ' ' || c >= 0x7F) return 0;
        out[i] = (char)toupper(c);
    }
    out[i] = 0;
    return 1;
}

static GameFile loaded[MAX_LOADED + 1];
static char loaded_names[MAX_LOADED][13];
static int nloaded;

static void add_loaded(const char *dir, const char *host_name, const char *name)
{
    char path[1100];
    for (int i = 0; i < nloaded; i++)
        if (!strcmp(loaded_names[i], name)) return;
    if (nloaded >= MAX_LOADED) return;
    size_t len = strlen(dir);
    snprintf(path, sizeof path, "%s%s%s", dir, len && (dir[len - 1] == '/' || dir[len - 1] == '\\') ? "" : "/", host_name);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    long n;
    uint8_t *d = read_all(f, &n);
    if (!d) return;
    snprintf(loaded_names[nloaded], sizeof loaded_names[nloaded], "%s", name);
    loaded[nloaded].name = loaded_names[nloaded];
    loaded[nloaded].data = d;
    loaded[nloaded].size = (size_t)n;
    nloaded++;
}

/* Every regular file of the folder with an 8.3 name (the player's SOUND.CFG and saved games
 * too, which the game then sees as it did in DOS; a write puts the copy in the game directory) */
static void add_folder(const char *dir)
{
#ifdef _WIN32
    char pattern[1100];
    snprintf(pattern, sizeof pattern, "%s/*", dir);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h == -1) return;
    do {
        char n83[13];
        if (!(fd.attrib & _A_SUBDIR) && dos_83(fd.name, n83)) add_loaded(dir, fd.name, n83);
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        char n83[13], path[1100];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (dos_83(e->d_name, n83) && !stat(path, &st) && S_ISREG(st.st_mode)) add_loaded(dir, e->d_name, n83);
    }
    closedir(d);
#endif
}

int game_files_load_dir(const char *dir)
{
    static const char *const names[] = {"ARMOUR", "FILM", "PSYG"};
    char path[1100];
    nloaded = 0;
    for (int i = 0; i < 3; i++) {      /* the programs first: these must be there */
        FILE *f = open_any_case(dir, names[i], path, sizeof path);
        if (!f) return -1;
        fclose(f);
        const char *host = path + strlen(path);
        while (host > path && host[-1] != '/' && host[-1] != '\\') host--;
        char d[1100];
        snprintf(d, sizeof d, "%.*s", (int)(host - path), path);
        add_loaded(d, host, names[i]);
        if (nloaded != i + 1) return -1;
    }
    add_folder(dir);
    loaded[nloaded].name = NULL;
    game_files = loaded;
    return 0;
}

const GameFile *game_file_find(const char *path)
{
    const char *b = base_name(path);
    for (const GameFile *g = game_files; g->name; g++) {
        const char *a = g->name, *c = b;
        while (*a && toupper((unsigned char)*c) == *a) a++, c++;
        if (!*a && !*c) return g;
    }
    return NULL;
}

int game_files_complete(void)
{
    return game_file_find("ARMOUR") && game_file_find("FILM") && game_file_find("PSYG");
}

VFile *vf_open_host(const char *path, const char *how)
{
    FILE *f = fopen(path, how);
    if (!f) return NULL;
    VFile *v = calloc(1, sizeof *v);
    if (!v) { fclose(f); return NULL; }
    v->f = f;
    snprintf(v->path, sizeof v->path, "%s", path);
    return v;
}

VFile *vf_open_builtin(const GameFile *g, const char *path)
{
    if (!g) return NULL;
    VFile *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->g = g;
    snprintf(v->path, sizeof v->path, "%s", path);
    return v;
}

VFile *vf_open(const char *path, const char *how)
{
    VFile *v = vf_open_host(path, how);
    if (v || strchr(how, 'w') || strchr(how, 'a') || strchr(how, '+')) return v;
    return vf_open_builtin(game_file_find(path), path);
}

size_t vf_read(void *buf, size_t n, VFile *v)
{
    if (v->f) return fread(buf, 1, n, v->f);
    if (v->pos >= (long)v->g->size) return 0;
    if (n > v->g->size - (size_t)v->pos) n = v->g->size - (size_t)v->pos;
    memcpy(buf, v->g->data + v->pos, n);
    v->pos += (long)n;
    return n;
}

/* The game writes to a built-in file: from now on it is a file on disk with its contents */
static int copy_out(VFile *v)
{
    FILE *f = fopen(v->path, "w+b");
    if (!f) return 0;
    if (fwrite(v->g->data, 1, v->g->size, f) != v->g->size) { fclose(f); return 0; }
    fseek(f, v->pos, SEEK_SET);
    fprintf(stderr, "[files] %s written to, now on disk\n", v->g->name);
    v->f = f;
    v->g = NULL;
    return 1;
}

size_t vf_write(const void *buf, size_t n, VFile *v)
{
    if (!v->f && !copy_out(v)) return 0;
    return fwrite(buf, 1, n, v->f);
}

int vf_seek(VFile *v, long pos, int whence)
{
    if (v->f) return fseek(v->f, pos, whence);
    long base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? v->pos : (long)v->g->size;
    if (base + pos < 0) return -1;
    v->pos = base + pos;
    return 0;
}

long vf_tell(VFile *v)
{
    return v->f ? ftell(v->f) : v->pos;
}

void vf_close(VFile *v)
{
    if (!v) return;
    if (v->f) fclose(v->f);
    free(v);
}

uint8_t *vf_load(const char *path, long *size)
{
    VFile *v = vf_open(path, "rb");
    if (!v) return NULL;
    vf_seek(v, 0, SEEK_END);
    long n = vf_tell(v);
    vf_seek(v, 0, SEEK_SET);
    uint8_t *d = n > 0 ? malloc((size_t)n) : NULL;
    if (d && vf_read(d, (size_t)n, v) != (size_t)n) { free(d); d = NULL; }
    vf_close(v);
    if (d) *size = n;
    return d;
}
