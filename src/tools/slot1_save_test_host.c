#include <assert.h>
#include <dirent.h>
#include "../arm9/source/slot1_save.c"
static bool cancel(unsigned done, unsigned total) { (void)total; return done < 8192; }
static int count_files(void)
{
    DIR *d = opendir(BACKUPS);
    assert(d);
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) if (e->d_name[0] != '.') { assert(!strstr(e->d_name, ".part")); n++; }
    closedir(d);
    return n;
}
int main(void)
{
    char path[160], previous[160], error[96];
    assert(slot1_backup_heartgold("IPKE", path, sizeof(path), error, sizeof(error), NULL));
    assert(test_reads == 256 && count_files() == 1);
    strcpy(previous, path);
    FILE *f = fopen(path, "rb"); assert(f);
    assert(!fseek(f, 0, SEEK_END) && ftell(f) == 524288); fclose(f);
    test_reads = test_headers = 0;
    assert(slot1_backup_heartgold("IPKE", path, sizeof(path), error, sizeof(error), NULL));
    assert(strcmp(previous, path) && count_files() == 2);
    for (test_mode = 1; test_mode <= 4; test_mode++) {
        test_reads = test_headers = 0;
        assert(!slot1_backup_heartgold("IPKE", path, sizeof(path), error, sizeof(error), NULL));
        assert(error[0] && count_files() == 2);
    }
    test_mode = test_reads = test_headers = 0;
    assert(!slot1_backup_heartgold("IPKE", path, sizeof(path), error, sizeof(error), cancel));
    assert(strstr(error, "cancelled") && count_files() == 2);
    assert(!slot1_backup_heartgold("IPGE", path, sizeof(path), error, sizeof(error), NULL));
    assert(count_files() == 2);
    puts("PASS: double-read backup, unique filenames, mismatched reads, blank save, cartridge change, read error, cancellation and no partial backups");
}
