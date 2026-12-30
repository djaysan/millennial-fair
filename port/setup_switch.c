/*
 * setup_switch.c: the first launch on the Switch. The game's data is made once from the player's two ROMs, which are looked
 * for on the card. Two more files add to it, then or at any later start: the PlayStation version's disc has movies, and the
 * restored script takes the Nintendo DS version's texts. The work and most of the words are the author's, the same as on the
 * other systems (chronotrigger/native/ct/setup); the pages are pages_switch.c's. The saves are where they always were.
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
#define EXTRAS_TEXT "The movies come from the Chrono Trigger disc of Final Fantasy Chronicles (USA, Rev 1), as a .bin. The " \
                    "restored English script comes from Chrono Trigger (USA) (En,Fr) for the Nintendo DS, as a .nds."
#define DONE_TEXT "Your ROMs are no longer needed, for playing or for updates. You can remove them from the card."
#define WHERE_TEXT "Put them on the SD card, in " HOME " or in /roms."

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

/* What the last setup gave, by its own note. */
static bool made[SETUP_FILES];

/* A build without the DS version's ROM has no restored script to make (build-switch.sh). */
static bool offers(int file) { return file != SETUP_DS || GAME_RESTORED_BYTES > 0; }
static bool lacks_extras(void) { return !made[SETUP_DISC] || (offers(SETUP_DS) && !made[SETUP_DS]); }

/* for the pause screen: whether it has Add Files */
bool own_files_can_be_added(void) { return lacks_extras(); }

/* The last setup's data is this version's. Its sum was compared then: here that would hold up every start. */
static bool is_made(void)
{
    char path[SU_PATH], said[256] = "";
    uint64_t size;
    FILE *f;
    bool is;

    setup_data_path("setup.txt", path, sizeof path);
    if ((f = fopen(path, "rb")) != NULL) {
        said[fread(said, 1, sizeof said - 1, f)] = 0;
        fclose(f);
    }
    setup_data_path("game.dat", path, sizeof path);
    size = su_file_size(path);
    is = (strstr(said, "game.dat " GAME_MD5 "\n") && size == GAME_BYTES)
        || (strstr(said, "game.dat " GAME_RESTORED_MD5 "\n") && size == GAME_RESTORED_BYTES);
    made[SETUP_US] = made[SETUP_JP] = is;
    made[SETUP_DISC] = is && strstr(said, "movies yes") != NULL;
    made[SETUP_DS] = is && strstr(said, "restored yes") != NULL;
    return is;
}

/* ---- the player's files on the card ---- */
static char rom[SETUP_FILES][SU_PATH];
static char other[SU_PATH];             /* in the game's own folder, and none of them */
static bool only_extras;                /* the ROMs are not looked for */

static bool ends_in(const char *name, const char *a, const char *b)
{
    const char *end = strrchr(name, '.');

    return end && (!strcasecmp(end, a) || !strcasecmp(end, b));
}

static bool have(int file) { return !offers(file) || rom[file][0] || made[file] || setup_has(file); }

static int look_at(void *home, const char *path, const char *name)
{
    uint64_t size = su_file_size(path);
    bool cartridge = !only_extras && ends_in(name, ".sfc", ".smc"), extra = ends_in(name, ".bin", ".nds");
    const char *own = strrchr(name, '/');
    int file = -1;

    if ((own ? own[1] : name[0]) == '.')        /* "._name": what a Mac leaves beside each file it copies */
        return 1;
    if ((cartridge && (size == 4 << 20 || size == (4 << 20) + 512)) || (extra && size > 64 << 20))
        file = setup_file_of(path);
    if (file >= 0) {
        if (offers(file) && !made[file])
            snprintf(rom[file], sizeof rom[file], "%s", path);
    } else if (home && !strchr(name, '/') && (cartridge || (only_extras && (extra || ends_in(name, ".chd", ".chd")))
                                            || ends_in(name, ".zip", ".7z")))
        snprintf(other, sizeof other, "%s", path);
    /* all of the game's own folder, and of the others until there is enough */
    return home || !(have(SETUP_US) && have(SETUP_JP) && (!only_extras || (have(SETUP_DISC) && have(SETUP_DS))));
}

static void look(bool extras, bool everywhere)
{
    memset(rom, 0, sizeof rom);
    other[0] = 0;
    only_extras = extras;
    su_each_file(HOME, "", look_at, rom);
    if (everywhere && look_at(NULL, "", ""))
        su_each_file("/roms", "", look_at, NULL);
}

/* false: the player leaves */
static bool find_roms(void)
{
    static char say[2048];
    static SetupCheck check;
    size_t n;

    for (;;) {
        page_show("*" APP_NAME "*", "Looking for your ROMs on the card.", "", "HELLO!", -1);
        look(false, true);
        if (have(SETUP_US) && have(SETUP_JP))
            return true;
        n = (size_t)snprintf(say, sizeof say, "%s\n\n" WHERE_TEXT "\n\n%s\n%s",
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
    bool chosen, ok, left;              /* left: closed from the HOME Menu */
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
    const char *files[SETUP_FILES] = { rom[SETUP_US], rom[SETUP_JP], rom[SETUP_DISC], rom[SETUP_DS] };

    (void)unused;
    job.ok = setup_work(job.chosen ? files : NULL, progress, NULL, &job.cancel, job.error, sizeof job.error);
    job.over = true;
}

static bool work(bool chosen)
{
    static char say[256];
    const bool adds = chosen && only_extras, disc = chosen && rom[SETUP_DISC][0];
    Thread t;
    u64 keys;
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
        snprintf(say, sizeof say, "%s.\nThis is done once and takes %s.", job.status, disc ? "a few minutes" : "about a minute");
        page_show(adds ? "*Adding* to your game" : chosen ? "Setting up *" APP_NAME "*" : "Updating *" APP_NAME "*", say,
                  adds ? "B:Cancel" : "", "COOKING!", job.done);
        keys = page_pressed();
        if (keys & PAGE_LEAVE)
            job.left = true;
        if (job.left || (adds && (keys & HidNpadButton_B)))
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

/* The page about the two files that add to the game. `asked`: the player chose Add Files on the pause screen; otherwise it
   comes when one of them lies in the game's folder. Whatever goes wrong, the game is as it was. false: the player leaves */
static bool add_extras(bool asked)
{
    static const char *const what[SETUP_FILES] = { [SETUP_DISC] = "The movies", [SETUP_DS] = "The restored script" };
    static char say[2048];
    static SetupCheck check;
    bool found;
    size_t n;
    u64 key;
    int file;

    for (;;) {
        if (asked)                      /* the game's own folder is looked through at once */
            page_show("*" APP_NAME "*", "Looking for your files on the card.", "", "HELLO!", -1);
        look(true, asked);
        found = rom[SETUP_DISC][0] || rom[SETUP_DS][0];
        if (!found && !asked)
            return true;
        n = (size_t)snprintf(say, sizeof say, "%s", found ? "" : EXTRAS_TEXT "\n\n" WHERE_TEXT "\n\n");
        for (file = SETUP_DISC; file <= SETUP_DS; file++)
            if (offers(file))
                n += (size_t)snprintf(say + n, sizeof say - n, "%s %s %s\n", have(file) ? "+" : "-", what[file],
                                      made[file] ? "can be played already" : rom[file][0] ? "can be added now" : "can be added later");
        if (!found && other[0]) {
            page_show("*" APP_NAME "*", "Checking a file on the card. That can take a minute.", "", "HMM...", -1);
            setup_check(other, ends_in(other, ".nds", ".nds") ? SETUP_DS : SETUP_DISC, &check, NULL, NULL, NULL);
            snprintf(say + n, sizeof say - n, "\n%s: %s", strrchr(other, '/') + 1, check.note);
        }
        page_show("*Add* to your game", say, found ? "A:Add|+:Not now" : "A:Look again|+:Play", found ? "OOH!" : "GOT MORE?", -1);
        key = page_wait(HidNpadButton_A | HidNpadButton_Plus);
        if (key & PAGE_LEAVE)
            return false;
        if (key & HidNpadButton_Plus) {
            setup_want_no_files();
            return true;
        }
        if (!found)
            continue;
        setup_look();                   /* what is there already, for the work */
        if (work(true)) {
            is_made();
            page_show("*Added* to your game", "The files are no longer needed, for playing or for updates. You can remove them from the card.\n\n"
                      "A skips a movie. Language in the port menu changes the script.", "A:Play", "LET'S GO!", -1);
            return !(page_wait(HidNpadButton_A) & PAGE_LEAVE);
        }
        if (job.left)
            return false;
        if (!job.cancel) {
            snprintf(say, sizeof say, "%s\n\nThe game you have is as it was, and so are your saved games.", job.error);
            page_show("That did *not work*", say, "A:Go on", "OOPS!", -1);
            if (page_wait(HidNpadButton_A) & PAGE_LEAVE)
                return false;
        }
    }
}

/* false: the player leaves */
bool setup_first(void)
{
    char path[SU_PATH];
    int todo;

    setup_begin_phone(HOME);
    setup_data_path("add-files.txt", path, sizeof path);        /* setup.c's note of Add Files */
    if (is_made())
        return !lacks_extras() || add_extras(su_exists(path));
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
            is_made();
            page_show(APP_NAME " is *ready*", lacks_extras() ? DONE_TEXT "\n\nDo you have the PlayStation or the Nintendo DS version too? "
                      "Add Files in the port menu adds the movies and the restored English script." : DONE_TEXT, "A:Play", "LET'S GO!", -1);
            return !(page_wait(HidNpadButton_A) & PAGE_LEAVE);
        }
    }
    is_made();
    return true;
}
