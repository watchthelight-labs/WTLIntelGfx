/* <wtl> project: xegfx | author: watchthelight </wtl> */
/* Host test for plugin/nvmtl_dump_open.h: a link at the dump name must not be followed. Needs a POSIX host. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "nvmtl_dump_open.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: %s: ", __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");

    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void get(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "r");

    buf[0] = 0;
    if (f) { if (!fgets(buf, (int)n, f)) buf[0] = 0; fclose(f); }
}

int main(int argc, char **argv)
{
    char dir[512], dump[600], victim[600], buf[64];
    int fd;

    snprintf(dir, sizeof dir, "%s", argc > 1 ? argv[1] : ".");
    snprintf(dump, sizeof dump, "%s/nvmtl-blur-test.bgra", dir);
    snprintf(victim, sizeof victim, "%s/victim.txt", dir);

    /* a link placed at the dump name: the target stays as it was, and the dump is written to a new file */
    put(victim, "keep\n");
    unlink(dump);
    if (symlink(victim, dump) != 0) { perror("symlink"); return 2; }
    fd = nvmtl_dump_open(dump);
    CHECK(fd >= 0, "open failed");
    if (fd >= 0) { (void)!write(fd, "dump", 4); close(fd); }
    get(victim, buf, sizeof buf);
    CHECK(strcmp(buf, "keep\n") == 0, "the target of the link was written: '%s'", buf);
    get(dump, buf, sizeof buf);
    CHECK(strcmp(buf, "dump") == 0, "the dump is not in the new file: '%s'", buf);

    /* an ordinary file from an earlier run is replaced */
    put(dump, "old old old old");
    fd = nvmtl_dump_open(dump);
    CHECK(fd >= 0, "open over an old file failed");
    if (fd >= 0) { (void)!write(fd, "new", 3); close(fd); }
    get(dump, buf, sizeof buf);
    CHECK(strcmp(buf, "new") == 0, "old file not replaced: '%s'", buf);

    /* a name that is not there: plain create */
    unlink(dump);
    fd = nvmtl_dump_open(dump);
    CHECK(fd >= 0, "create failed");
    if (fd >= 0) close(fd);
    unlink(dump);
    printf(fails ? "dump_open_test: %d failures\n" : "dump_open_test: ok\n", fails);
    return fails != 0;
}
