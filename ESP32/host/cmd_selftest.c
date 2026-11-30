#include "scenarios.h"

#include <stdio.h>
#include <string.h>

int cmd_selftest(int argc, char **argv)
{
    int quick = 0;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--quick") == 0)
            quick = 1;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fputs("usage: eczas-host selftest [--quick]\n", stdout);
            return 0;
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 1;
        }
    }
    return eczas_selftest_main(quick);
}
