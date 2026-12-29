/*
 * update_switch.c: a Switch program that renews itself. It knows nothing of the game: its name, folder, version, address and what an update keeps are in app.h, which build-switch.sh makes.
 *
 * While the game is played, latest.txt is fetched once from the address, and kept as update-found.txt if it names a newer version.
 * The next start then asks. What is fetched is compared with its SHA-256 after it is on the card, takes the program's place,
 * which stays as <program>.old, and is started. The saves are never touched.
 *
 *   latest.txt           version, bytes, SHA-256, file (beside latest.txt), and a line of what is new: build-switch.sh makes it
 *   update-address.txt   in the program's folder: another address than the one built in. With neither, nothing is fetched
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <switch.h>

#include "app.h"

#define IN_FOLDER(name) "sdmc:/switch/" APP_ID "/" name
#define PAGE_LEAVE BIT(63)
enum { NOTE_BYTES = 1024, MOST_BYTES = 256 << 20 };

/* pages_switch.c */
void page_show(const char *title, const char *text, const char *keys, const char *says, double done);
u64 page_pressed(void);
u64 page_wait(u64 keys);

/* ---- what is fetched ---- */
#define UPDATING "Updating *" APP_NAME "*"
typedef struct Update { char version[16], sum[65], file[64], news[256]; u32 bytes; } Update;
typedef struct Fetch { u8 *to; size_t room, got; bool page, bar; } Fetch;      /* page: one is shown, and keeps moving */

static volatile bool ends;              /* the game ends: so does a check that is under way */

static bool read_note(const char *text, Update *u)
{
    memset(u, 0, sizeof *u);
    return sscanf(text, "%15[0-9.] %u %64[0-9a-f] %63[A-Za-z0-9._-] %255[^\r\n]", u->version, &u->bytes, u->sum, u->file, u->news) >= 4
        && strlen(u->sum) == 64 && u->file[0] != '.' && u->bytes != 0 && u->bytes <= MOST_BYTES;
}

static bool newer(const char *version)
{
    unsigned a[3] = { 0 }, b[3] = { 0 };
    int k;

    if (sscanf(version, "%u.%u.%u", &a[0], &a[1], &a[2]) != 3)
        return false;
    sscanf(APP_VERSION, "%u.%u.%u", &b[0], &b[1], &b[2]);
    for (k = 0; k < 2 && a[k] == b[k]; k++) {}
    return a[k] > b[k];
}

static size_t load(const char *path, void *to, size_t room)
{
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(to, 1, room, f) : 0;

    if (f)
        fclose(f);
    return n;
}

static bool save(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(p, 1, n, f) == n;

    return (f && fclose(f) == 0) && ok;
}

/* the address of a file: update-address.txt's, or the one built in; false: there is none */
static bool address(const char *file, char *out, size_t bytes)
{
    char own[256] = "";

    own[load(IN_FOLDER("update-address.txt"), own, sizeof own - 1)] = 0;
    own[strcspn(own, "\r\n")] = 0;
    if (!own[0])
        snprintf(own, sizeof own, "%s", APP_UPDATES);
    snprintf(out, bytes, "%s/%s", own, file);
    return own[0] != 0;
}

static size_t arrives(char *p, size_t one, size_t n, void *ctx)
{
    Fetch *f = ctx;

    n *= one;
    if (n > f->room - f->got)
        return 0;
    memcpy(f->to + f->got, p, n);
    f->got += n;
    return n;
}

static int goes_on(void *ctx, curl_off_t all, curl_off_t now, curl_off_t up_all, curl_off_t up_now)
{
    Fetch *f = ctx;

    (void)all; (void)now; (void)up_all; (void)up_now;
    if (!f->page)
        return ends;
    if (f->bar)
        page_show(UPDATING, "Downloading. The game you have stays as it is until this is done.", "B:Cancel", "INCOMING!",
                  (double)f->got / (double)f->room);
    return (page_pressed() & (HidNpadButton_B | PAGE_LEAVE)) != 0;
}

static bool fetch(const char *file, Fetch *f, char why[CURL_ERROR_SIZE])
{
    char url[400];
    CURL *c;
    CURLcode r;

    strcpy(why, "no address");
    if (!address(file, url, sizeof url) || (c = curl_easy_init()) == NULL)
        return false;
    why[0] = 0;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, APP_ID "/" APP_VERSION);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1000L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 15L);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, why);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, arrives);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, goes_on);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, f);
    r = curl_easy_perform(c);
    curl_easy_cleanup(c);
    if (r == CURLE_ABORTED_BY_CALLBACK)
        why[0] = 0;
    else if (r != CURLE_OK && !why[0])
        snprintf(why, CURL_ERROR_SIZE, "%s", curl_easy_strerror(r));
    return r == CURLE_OK;
}

/* the newest version there is; false, with the reason in `why` */
static bool fetch_note(char text[NOTE_BYTES], Update *u, bool page, char why[CURL_ERROR_SIZE])
{
    Fetch f = { (u8 *)text, NOTE_BYTES - 1, 0, page, false };
    bool ok = fetch("latest.txt", &f, why);

    text[f.got] = 0;
    if (ok && !read_note(text, u)) {
        strcpy(why, "latest.txt cannot be read");
        ok = false;
    }
    return ok;
}

/* ---- the check, while the game is played ---- */
static Thread checker;
static bool checks;

static void check(void *unused)
{
    char text[NOTE_BYTES], why[CURL_ERROR_SIZE];
    Update u;
    int k;

    (void)unused;
    /* the start has the console for itself, and after a sleep the wifi takes a while */
    for (k = 0; k < 100 && !ends; k++)
        svcSleepThread(100000000);
    if (ends || R_FAILED(socketInitializeDefault()))
        return;
    if (!fetch_note(text, &u, false, why))
        fprintf(stderr, "update: not checked: %s\n", why);
    else if (!newer(u.version))
        fprintf(stderr, "update: %s is the newest\n", APP_VERSION);
    else if (save(IN_FOLDER("update-found.txt"), text, strlen(text)))
        fprintf(stderr, "update: %s is there, the next start asks\n", u.version);
    socketExit();
}

void update_check(void)
{
    char url[400];

    ends = false;
    checks = address("", url, sizeof url) && R_SUCCEEDED(threadCreate(&checker, check, NULL, NULL, 0x40000, 0x3B, 0));
    if (checks)
        threadStart(&checker);
}

void update_check_end(void)
{
    if (!checks)
        return;
    ends = true;
    threadWaitForExit(&checker);
    threadClose(&checker);
    checks = false;
}

/* ---- the update ---- */
static bool sum_is(const void *p, size_t n, const char *sum)
{
    char hex[65];
    u8 is[32];
    int k;

    sha256CalculateHash(is, p, n);
    for (k = 0; k < 32; k++)
        sprintf(hex + 2 * k, "%02x", is[k]);
    return strcmp(hex, sum) == 0;
}

/* What was fetched takes the program's place, once it is whole on the card: only two renames are left to go wrong. */
static const char *put_in_place(const char *program, u8 *p, const Update *u)
{
    char made[320], old[320];

    snprintf(made, sizeof made, "%s.new", program);
    snprintf(old, sizeof old, "%s.old", program);
    remove(made);
    if (!sum_is(p, u->bytes, u->sum) || memcmp(p + 16, "NRO0", 4) != 0)
        return "What arrived is not what was sent.";
    if (!save(made, p, u->bytes))
        return "It could not be written. Is there room left on the card?";
    memset(p, 0, u->bytes);
    if (load(made, p, u->bytes) != u->bytes || !sum_is(p, u->bytes, u->sum))
        return "The card did not keep what was written.";
    remove(old);
    if (rename(program, old) != 0)
        return "The program could not be replaced.";
    if (rename(made, program) != 0) {
        rename(old, program);
        return "The program could not be replaced.";
    }
    return NULL;
}

/* NULL: done; "": cancelled */
static const char *renew(const char *program, char why[CURL_ERROR_SIZE])
{
    char text[NOTE_BYTES];
    const char *bad;
    Update u;
    Fetch f = { .page = true, .bar = true };

    page_show(UPDATING, "Looking for it.", "B:Cancel", "HELLO?", -1);
    if (!fetch_note(text, &u, true, why))
        return why;
    if (!newer(u.version)) {
        remove(IN_FOLDER("update-found.txt"));
        return "It is no longer offered.";
    }
    f.room = u.bytes;
    if (u.bytes < 32 || (f.to = malloc(f.room)) == NULL)
        return "There is no room for it.";
    bad = fetch(u.file, &f, why) ? f.got != f.room ? "It ended too early." : put_in_place(program, f.to, &u) : why;
    free(f.to);
    return bad;
}

bool update_offer(const char *program)
{
    char text[NOTE_BYTES], title[64], say[768], why[CURL_ERROR_SIZE], quoted[320];
    const char *bad;
    Update u;
    u64 k;

    text[load(IN_FOLDER("update-found.txt"), text, sizeof text - 1)] = 0;
    if (!text[0])
        return true;
    if (!read_note(text, &u) || !newer(u.version)) {
        remove(IN_FOLDER("update-found.txt"));
        return true;
    }
    snprintf(title, sizeof title, APP_NAME " *%s* is here", u.version);
    snprintf(say, sizeof say, "You have version " APP_VERSION ". The download is %u MB.\n" APP_KEEPS "%s%s",
             (u.bytes + (1 << 20) - 1) >> 20, u.news[0] ? "\n\nWhat is new: " : "", u.news);
    page_show(title, say, "A:Update|B:Not now", "NEW!", -1);
    k = page_wait(HidNpadButton_A | HidNpadButton_B);
    if (!(k & HidNpadButton_A))
        return !(k & PAGE_LEAVE);

    strcpy(why, "There is no network.");
    if (R_SUCCEEDED(socketInitializeDefault())) {
        bad = renew(program, why);
        socketExit();
    } else {
        bad = why;
    }
    if (bad) {
        fprintf(stderr, "update: not done: %s\n", bad[0] ? bad : "cancelled");
        if (!bad[0])
            return true;
        snprintf(say, sizeof say, "%s\n\nThe game you have is as it was, and so are your saved games.", bad);
        page_show("The update did *not finish*", say, "A:Play", "OOPS!", -1);
        return !(page_wait(HidNpadButton_A) & PAGE_LEAVE);
    }
    remove(IN_FOLDER("update-found.txt"));
    snprintf(quoted, sizeof quoted, "\"%s\"", program);
    if (!envHasNextLoad() || R_FAILED(envSetNextLoad(program, quoted))) {
        page_show("The update is *done*", "Start the game again to play the new version.", "A:Close", "YES!", -1);
        page_wait(HidNpadButton_A);
    }
    return false;
}
