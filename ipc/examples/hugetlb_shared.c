#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void) {
    /* Use the system default HugeTLB page size; inspect /proc/meminfo first. */
    long size_kb = 0;
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) { perror("fopen"); return 1; }
    char line[256];
    while (fgets(line, sizeof(line), f))
        if (sscanf(line, "Hugepagesize: %ld kB", &size_kb) == 1) break;
    fclose(f);
    if (size_kb <= 0) { fprintf(stderr, "Huge page size unavailable\n"); return 1; }
    size_t size = (size_t)size_kb * 1024;
    char *p = mmap(NULL, size, PROT_READ | PROT_WRITE,
                   MAP_SHARED | MAP_ANONYMOUS | MAP_HUGETLB, -1, 0);
    if (p == MAP_FAILED) { perror("mmap MAP_HUGETLB"); return 1; }
    strcpy(p, "hello from huge page");
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); munmap(p, size); return 1; }
    if (pid == 0) {
        printf("child reads: %s\n", p);
        fflush(stdout);
        munmap(p, size);
        _exit(0);
    }
    int status;
    if (waitpid(pid, &status, 0) < 0) { perror("waitpid"); munmap(p, size); return 1; }
    munmap(p, size);
    return !(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
