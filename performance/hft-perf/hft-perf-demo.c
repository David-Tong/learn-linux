#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Synthetic market data and strategy: no networking or order submission. */
__attribute__((noinline))
static uint64_t process_tick(uint64_t state, uint64_t sequence)
{
    uint64_t price = 100000 + (sequence % 101);
    uint64_t quantity = 1 + (sequence % 17);
    uint64_t signal = (price * quantity + state) % 1009;
    return state + signal + (signal > 500 ? quantity : 0);
}

static double seconds_between(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) +
           (double)(end.tv_nsec - start.tv_nsec) / 1000000000.0;
}

int main(int argc, char **argv)
{
    char *end;
    unsigned long duration = 10;
    uint64_t state = 1, count = 0;
    struct timespec start, now;
    cpu_set_t allowed, selected;
    int cpu;

    if (argc > 2) {
        fprintf(stderr, "Usage: %s [seconds: 1-3600]\n", argv[0]);
        return 1;
    }
    if (argc == 2) {
        errno = 0;
        duration = strtoul(argv[1], &end, 10);
        if (errno || *argv[1] == '\0' || *end != '\0' ||
            duration < 1 || duration > 3600) {
            fprintf(stderr, "Duration must be an integer from 1 to 3600.\n");
            return 1;
        }
    }

    if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
        perror("sched_getaffinity");
        return 1;
    }
    for (cpu = 0; cpu < CPU_SETSIZE && !CPU_ISSET(cpu, &allowed); ++cpu) {}
    if (cpu == CPU_SETSIZE) {
        fprintf(stderr, "No CPU available in affinity mask.\n");
        return 1;
    }
    CPU_ZERO(&selected);
    CPU_SET(cpu, &selected);
    if (sched_setaffinity(0, sizeof(selected), &selected) != 0) {
        perror("sched_setaffinity");
        return 1;
    }

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
        perror("clock_gettime");
        return 1;
    }
    do {
        /* Check the clock once per batch, keeping it out of each tick. */
        for (unsigned int i = 0; i < 100000; ++i) {
            state = process_tick(state, count++);
        }
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
            perror("clock_gettime");
            return 1;
        }
    } while (seconds_between(start, now) < (double)duration);
    double elapsed = seconds_between(start, now);
    printf("CPU: %d, elapsed: %.3f s, ticks: %" PRIu64 "\n", cpu, elapsed, count);
    printf("throughput: %.0f ticks/s, checksum: %" PRIu64 "\n", count / elapsed, state);
    return 0;
}
