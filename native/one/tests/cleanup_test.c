/* Host regression for the remaining tester cleanup. Runs in a private temporary directory. */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define FG_CLEANUP_ROOT "t-data"
static char g_out[1 << 14];
static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char line[1024];
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    fputs(line, stdout);
    if (strlen(g_out) + strlen(line) < sizeof(g_out))
        strcat(g_out, line);
}
#include "../cleanup.inc"

static int g_fail = 0, g_checks = 0;
#define CHECK(cond, what)                                                                                              \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            g_fail++;                                                                                                  \
            printf("FAIL line %d: %s\n", __LINE__, what);                                                              \
        }                                                                                                              \
    } while (0)

static int has(const char *name) {
    char p[256];
    struct stat st;
    snprintf(p, sizeof(p), "t-data/%s", name);
    return stat(p, &st) == 0;
}
static void mk(const char *name) {
    char p[256];
    snprintf(p, sizeof(p), "t-data/%s", name);
    if (mkdir(p, 0777) != 0) {
        perror(p);
        exit(2);
    }
}
static void mkfile(const char *name, const char *text) {
    char p[256];
    snprintf(p, sizeof(p), "t-data/%s", name);
    FILE *f = fopen(p, "w");
    if (!f) {
        perror(p);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}
static void fresh(const char *title) {
    printf("\n== %s\n", title);
    mk("");
    mk("ps5-framegen-logs");
    g_out[0] = 0;
}

int main(void) {
    fresh("the cleanup: what earlier tests left goes, the player's things stay");
    static const char *const GONE[] = {"ps5-fg-off",          "ps5-fg-hidegens",      "ps5-fg-x2",
                                       "ps5-fg-blend2",       "ps5-fg-gate",          "ps5-fg-onecmd",
                                       "ps5-fg-nobarrier",    "ps5-fg-noearlysnap",   "ps5-fg-noheadfix",
                                       "ps5-fg-nohudextra",   "ps5-fg-nolivestep",    "ps5-fg-nouimotion",
                                       "ps5-fg-nouiover",     "ps5-fg-fsr3-dbg",      "ps5-fg-fsr3-noof",
                                       "ps5-fg-fsr3-allbarriers", "ps5-fg-fsr3-shadowmove", "ps5-fg-lsfg-rawcheck",
                                       "ps5-fg-uimaskdebug",  "ps5-fg-capture",       "ps5-fg-dcbdump",
                                       "ps5-mv-calib",        "ps5-fg-allow-weather-fix", "ps5-fg-test-copy",
                                       "ps5-fg-test-stage3",  "ps5-fg-test-cavemove", "ps5-fg-profile-s30",
                                       "ps5-fg-profile-s27",  "ps5-fg-noshadowedge",  "ps5-fg-noshadowhold",
                                       "ps5-fg-nostillmean",  "ps5-fg-motion-nofillfix", "ps5-fg-notemporal",
                                       "ps5-fg-nominimapring", "ps5-fg-holdalways",   "ps5-fg-drivelog",
                                       "ps5-fg-fsr3-noshadowhold", "ps5-fg-fsr3-nocarrelight", "ps5-fg-fsr3-nocarroad",
                                       "ps5-fg-fsr3-hw10",    "ps5-fg-uimo-fast",     "ps5-fg-uimo-full"};
    static const char *const STAY[] = {"ps5-fg-testpad",      "ps5-fg-nopssr",        "ps5-fg-keep-pssr",
                                       "ps5-fg-fsr3-fillfix", "ps5-fg-hdr",           "ps5-fg-sdr",
                                       "ps5-fg-profile-balanced", "ps5-fg-profile-default", "ps5-fg-profile-s",
                                       "ps5-fg-profile-s3x",  "ps5-fg-xml-0c65f701",  "ps5-fg-patch-closefix-off",
                                       "ps5-fg-patch-pssr-off", "ps5-fg-mvfg",        "ps5-fg-rcas-med",
                                       "ps5-fg-presets",      "ps5-fg-test",          "ps5-fg-nouimask",
                                       "ps5-fg-noguard",      "ps5-lsfg",             "ps5-framegen-logs/keep",
                                       "ps5-fg-fsr3-nofillfix"};
    for (size_t i = 0; i < sizeof(GONE) / sizeof(GONE[0]); i++)
        mk(GONE[i]);
    for (size_t i = 0; i < sizeof(STAY) / sizeof(STAY[0]); i++)
        mk(STAY[i]);
    mkfile("ps5-fg-uidesc.txt", "fbe3be00 c3800000 021bc3bf 91b00fac 00000000 00700000 006b0000 00fbe5bc\n"); /* gone */
    mkfile("ps5-fg-pad.txt", "press 4000 100\n");                                                         /* stays */
    mkfile("ps5-fg-uimask-ok.txt", "fbe75a00 c3800000 sdr\n");                                             /* stays */
    mk("ps5-fg-replay"); /* not empty: left, and said so */
    mkfile("ps5-fg-replay/set.bin", "x");
    fg_cleanup();
    for (size_t i = 0; i < sizeof(GONE) / sizeof(GONE[0]); i++) {
        char what[96];
        snprintf(what, sizeof(what), "removed: %s", GONE[i]);
        CHECK(!has(GONE[i]), what);
    }
    for (size_t i = 0; i < sizeof(STAY) / sizeof(STAY[0]); i++) {
        char what[96];
        snprintf(what, sizeof(what), "kept: %s", STAY[i]);
        CHECK(has(STAY[i]), what);
    }
    CHECK(!has("ps5-fg-uidesc.txt"), "removed: the uidesc.txt file");
    CHECK(has("ps5-fg-pad.txt") && has("ps5-fg-uimask-ok.txt"), "kept: the pad and UI-mask files");
    CHECK(has("ps5-fg-replay/set.bin"), "kept: a folder with files in it");
    CHECK(strstr(g_out, "cleanup: removed what earlier tests left in /data:") != NULL, "one removed line");
    CHECK(strstr(g_out, " hidegens") && strstr(g_out, " ps5-mv-calib") && strstr(g_out, " uidesc.txt") &&
              strstr(g_out, " profile-s30"),
          "the removed line names them");
    CHECK(strstr(g_out, "cleanup: could not remove: replay (") != NULL, "the folder with files is named");
    g_out[0] = 0;
    fg_cleanup();
    CHECK(!strstr(g_out, "cleanup: removed"), "the next start removes nothing more");

    printf("\ncleanup_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail != 0;
}
