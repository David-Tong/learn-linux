#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define CAPACITY 8u
#define COUNT 20u

typedef struct {
    _Alignas(64) uint32_t write_pos;
    _Alignas(64) uint32_t read_pos;
    uint32_t slots[CAPACITY];
} Ring;

int main(void) {
    Ring *q = mmap(NULL, sizeof(*q), PROT_READ | PROT_WRITE,
                   MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (q == MAP_FAILED) { perror("mmap"); return 1; }
    if (!__atomic_is_lock_free(sizeof(q->write_pos), &q->write_pos)) {
        fprintf(stderr, "This example requires lock-free 32-bit atomics\n");
        munmap(q, sizeof(*q));
        return 1;
    }
    __atomic_store_n(&q->write_pos, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&q->read_pos, 0, __ATOMIC_RELAXED);
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); munmap(q, sizeof(*q)); return 1; }
    if (pid == 0) {
        uint32_t read_pos = 0;
        for (uint32_t i = 0; i < COUNT; ++i) {
            while (read_pos == __atomic_load_n(&q->write_pos, __ATOMIC_ACQUIRE)) { }
            uint32_t value = q->slots[read_pos % CAPACITY];
            ++read_pos;
            __atomic_store_n(&q->read_pos, read_pos, __ATOMIC_RELEASE);
            printf("consume %u\n", value);
        }
        munmap(q, sizeof(*q));
        fflush(stdout);
        _exit(0);
    }
    uint32_t write_pos = 0;
    for (uint32_t i = 0; i < COUNT; ++i) {
        while ((uint32_t)(write_pos - __atomic_load_n(&q->read_pos, __ATOMIC_ACQUIRE)) == CAPACITY) { }
        q->slots[write_pos % CAPACITY] = i;
        ++write_pos;
        __atomic_store_n(&q->write_pos, write_pos, __ATOMIC_RELEASE);
    }
    int status;
    if (waitpid(pid, &status, 0) < 0) { perror("waitpid"); munmap(q, sizeof(*q)); return 1; }
    munmap(q, sizeof(*q));
    return !(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
