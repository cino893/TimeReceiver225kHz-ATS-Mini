#include "scenarios.h"

#include <stdio.h>
#include <string.h>

static void usage(FILE *fp)
{
    fputs(
        "usage: eczas-host <synth|decode|selftest|board> [options]\n"
        "  synth     write WAV or raw S16LE plus a sibling .truth.jsonl\n"
        "  decode    print FRM and TIME lines from WAV, raw, or stdin\n"
        "  selftest  scenarios S1-S15 (--quick is the short run)\n"
        "  board     run the firmware app on synth, WAV, or stdin\n"
        "See ESP32/README.md for flags. Impairments stay off unless named.\n",
        fp);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage(stderr);
        return 1;
    }
    if (strcmp(argv[1], "synth") == 0)
        return cmd_synth(argc - 1, argv + 1);
    if (strcmp(argv[1], "decode") == 0)
        return cmd_decode(argc - 1, argv + 1);
    if (strcmp(argv[1], "selftest") == 0)
        return cmd_selftest(argc - 1, argv + 1);
    if (strcmp(argv[1], "board") == 0)
        return cmd_board(argc - 1, argv + 1);
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return 0;
    }
    fprintf(stderr, "unknown command '%s'\n", argv[1]);
    usage(stderr);
    return 1;
}
