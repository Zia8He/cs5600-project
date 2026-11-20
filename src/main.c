#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include "octofs.h"

static void usage(const char *prog)
{
    fprintf(stderr, "Usage:\n");
    fprintf(stderr, "  %s mkfs <image> <num_blocks>\n", prog);
    fprintf(stderr, "  %s server <image> <port> <num_workers>\n", prog);
    fprintf(stderr, "  %s baseline <image> <port> <num_threads>\n", prog);
    exit(1);
}

/*
 * Parse a decimal integer in [min, max]; return 0 on success.
 * Rejects empty strings, trailing garbage ("10abc"), overflow,
 * and out-of-range values before any narrowing cast happens.
 */
static int parse_num(const char *s, long long min, long long max,
                     long long *out)
{
    char *end;
    errno = 0;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < min || v > max)
        return -1;
    *out = v;
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc < 2)
        usage(argv[0]);

    if (strcmp(argv[1], "mkfs") == 0) {
        if (argc != 4)
            usage(argv[0]);
        const char *path = argv[2];

        long long nb;
        if (parse_num(argv[3], 1, UINT32_MAX, &nb) < 0) {
            fprintf(stderr, "error: num_blocks must be an integer "
                    "in [1, %lu]\n", (unsigned long)UINT32_MAX);
            return 1;
        }
        uint32_t num_blocks = (uint32_t)nb;

        int rc = octofs_mkfs(path, num_blocks);
        return (rc == 0) ? 0 : 1;

    } else if (strcmp(argv[1], "server") == 0) {
        if (argc != 5)
            usage(argv[0]);
        const char *img_path = argv[2];

        long long p, w;
        if (parse_num(argv[3], 1, UINT16_MAX, &p) < 0) {
            fprintf(stderr, "error: port must be an integer in [1, %d]\n",
                    UINT16_MAX);
            return 1;
        }
        if (parse_num(argv[4], 1, INT_MAX, &w) < 0) {
            fprintf(stderr, "error: num_workers must be a positive integer\n");
            return 1;
        }
        uint16_t port = (uint16_t)p;
        int num_workers = (int)w;   /* upper limit checked by coordinator */

        int rc = octofs_coordinator_run(img_path, port, num_workers);
        return (rc == 0) ? 0 : 1;

    } else if (strcmp(argv[1], "baseline") == 0) {
        if (argc != 5)
            usage(argv[0]);
        const char *img_path = argv[2];

        long long p, t;
        if (parse_num(argv[3], 1, UINT16_MAX, &p) < 0) {
            fprintf(stderr, "error: port must be an integer in [1, %d]\n",
                    UINT16_MAX);
            return 1;
        }
        if (parse_num(argv[4], 1, INT_MAX, &t) < 0) {
            fprintf(stderr, "error: num_threads must be a positive integer\n");
            return 1;
        }
        uint16_t port = (uint16_t)p;
        int num_threads = (int)t;   /* upper limit checked by baseline */

        int rc = octofs_baseline_run(img_path, port, num_threads);
        return (rc == 0) ? 0 : 1;

    } else {
        usage(argv[0]);
    }

    return 0;
}
