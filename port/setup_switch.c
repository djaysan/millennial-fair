/*
 * setup_switch.c: the first launch on the Switch. The game's data is made once from the player's two ROMs, which are looked
 * for on the card. The work and most of the words are the author's, the same as on the other systems
 * (chronotrigger/native/ct/setup); the pages are pages_switch.c's. The saves are where they always were.
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <switch.h>

#include "app.h"
#include "files.h"
#include "setup.h"
#include "sums.h"

#define HOME "/switch/" APP_ID          /* without "sdmc:", which files.c would take for a folder that is to be made */
#define PAGE_LEAVE BIT(63)
#define ASK_TEXT "The game's data is copyrighted, so it is not included. It is made once from your own two cartridges: a ROM " \
                 "of each (.sfc or .smc), since one game has both languages."

/* pages_switch.c */
void page_show(const char *title, const char *text, const char *keys, const char *says, double done);
u64 page_pressed(void);
u64 page_wait(u64 keys);

/* files.c is built with it for its rename, which is to go over a file that is there: the Switch's refuses that */
int rename_over(const char *from, const char *to)
{
    remove(to);
    return rename(from, to);
}

/* for the pause screen: the movies and the restored script are not in the Switch's version */
bool own_files_can_be_added(void) { return false; }

/* The last setup's data is this version's. Its sum was compared then: here that would hold up every start. */
static bool is_made(void)
{
    char path[SU_PATH], said[256] = "";
    FILE *f;

    setup_data_path("setup.txt", path, sizeof path);
    if ((f = fopen(path, "rb")) != NULL) {
        said[fread(said, 1, sizeof said - 1, f)] = 0;
        fclose(f);
    }
    setup_data_path("game.dat", path, sizeof path);
    return strstr(said, "game.dat " GAME_MD5 "\n") != NULL && su_file_size(path) == GAME_BYTES;
}

/* ---- the ROMs on the card ---- */
static char rom[SETUP_FILES][SU_PATH];
static char other[SU_PATH];             /* in the game's own folder, and none of the two */

static bool ends_in(const char *name, const char *a, const char *b)
{
    const char *end = strrchr(name, '.');

    return end && (!strcasecmp(end, a) || !strcasecmp(end, b));
}

static bool have(int file) { return rom[file][0] || setup_has(file); }

static int look_at(void *home, const char *path, const char *name)
{
    uint64_t size = su_file_size(path);
    int file = -1;

    if (ends_in(name, ".sfc", ".smc") && (size == 4 << 20 || size == (4 << 20) + 512))
        file = setup_file_of(path);
    if (file >= 0)
        snprintf(rom[file], sizeof rom[file], "%s", path);
    else if (home && !strchr(name, '/') && (ends_in(name, ".sfc", ".smc") || ends_in(name, ".zip", ".7z")))
        snprintf(other, sizeof other, "%s", path);
    return !(have(SETUP_US) && have(SETUP_JP));
}

/* false: the player leaves */
static bool find_roms(void)
{
    static char say[2048];
    static SetupCheck check;
    size_t n;

    for (;;) {
        memset(rom, 0, sizeof rom);
        other[0] = 0;
        page_show("*" APP_NAME "*", "Looking for your ROMs on the card.", "", "HELLO!", -1);
        if (su_each_file(HOME, "", look_at, rom))
            su_each_file("/roms", "", look_at, NULL);
        if (have(SETUP_US) && have(SETUP_JP))
            return true;
        n = (size_t)snprintf(say, sizeof say, "%s\n\nPut them on the SD card, in " HOME " or in /roms.\n\n%s\n%s",
                             setup_lost(SETUP_US) || setup_lost(SETUP_JP) ? SETUP_LOST_TEXT : ASK_TEXT, have(SETUP_US) ? "+ Chrono Trigger (USA)" : "- Chrono Trigger (USA) is not there yet",
                             have(SETUP_JP) ? "+ Chrono Trigger (Japan)" : "- Chrono Trigger (Japan) is not there yet");
        if (other[0]) {
            setup_check(other, have(SETUP_US) ? SETUP_JP : SETUP_US, &check, NULL, NULL, NULL);
            snprintf(say + n, sizeof say - n, "\n\n%s: %s", strrchr(other, '/') + 1, check.note);
        }
        page_show("Your *copies* of the game", say, "A:Look again|+:Leave", "GOT ROMS?", -1);
        if (page_wait(HidNpadButton_A | HidNpadButton_Plus) != HidNpadButton_A)
            return false;
    }
}

/* ---- the work, on a core of its own ---- */
static struct {
    bool chosen, ok;
    volatile bool over;
    volatile int cancel;
    volatile double done;
    const char *volatile status;
    char error[1024];
} job;

static void progress(void *unused, double done, const char *status)
{
    (void)unused;
    job.done = done;
    if (status)
        job.status = status;
}

static void work_main(void *unused)
{
    const char *files[SETUP_FILES] = { rom[SETUP_US], rom[SETUP_JP] };

    (void)unused;
    job.ok = setup_work(job.chosen ? files : NULL, progress, NULL, &job.cancel, job.error, sizeof job.error);
    job.over = true;
}

static bool work(bool chosen)
{
    static char say[256];
    Thread t;
    u64 from = armGetSystemTick();

    memset(&job, 0, sizeof job);
    job.chosen = chosen;
    job.status = "";
    if (R_FAILED(threadCreate(&t, work_main, NULL, NULL, SETUP_STACK, 0x2C, 1)) || R_FAILED(threadStart(&t))) {
        snprintf(job.error, sizeof job.error, "There is not enough memory. Start the game from its icon on the HOME Menu.");
        return false;
    }
    appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad);
    while (!job.over) {
        snprintf(say, sizeof say, "%s.\nThis is done once and takes about a minute.", job.status);
        page_show(chosen ? "Setting up *" APP_NAME "*" : "Updating *" APP_NAME "*", say, "", "COOKING!", job.done);
        if (page_pressed() & PAGE_LEAVE)
            job.cancel = 1;
        svcSleepThread(4000000);
    }
    threadWaitForExit(&t);
    threadClose(&t);
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    fprintf(stderr, "setup: %s after %u ms%s%s\n", job.ok ? "done" : "not done",
            (unsigned)(armTicksToNs(armGetSystemTick() - from) / 1000000), job.ok ? "" : ": ", job.cancel ? "cancelled" : job.error);
    return job.ok;
}

/* false: the player leaves */
bool setup_first(void)
{
    int todo;

    setup_begin_phone(HOME);
    if (is_made())
        return true;
    while ((todo = setup_look()) != SETUP_READY) {
        if (todo == SETUP_ASK && !find_roms())
            return false;
        if (!work(todo == SETUP_ASK)) {
            if (job.cancel)
                return false;
            page_show("The setup did *not finish*", job.error, "A:Try again|+:Leave", "OOPS!", -1);
            if (page_wait(HidNpadButton_A | HidNpadButton_Plus) != HidNpadButton_A)
                return false;
        } else if (todo == SETUP_ASK) {
            page_show(APP_NAME " is *ready*", "Your ROMs are no longer needed, for playing or for updates. You can remove them from the card.",
                      "A:Play", "LET'S GO!", -1);
            return !(page_wait(HidNpadButton_A) & PAGE_LEAVE);
        }
    }
    return true;
}
