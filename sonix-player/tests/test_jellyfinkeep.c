// Lists kept on the card (jellyfinkeep.c), against a server, a cache and a
// playlist store that live in this file. The card is a real folder.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/core/config.h"
#include "src/system/device/sysinfo.h"
#include "src/system/device/system.h"
#include "src/system/library/playlists.h"
#include "src/system/streaming/jellyfin.h"
#include "src/system/streaming/jellyfincache.h"
#include "src/system/streaming/jellyfinkeep.h"
#include "src/system/streaming/streamkeep.h"

static char card[] = "/tmp/jfkeep-XXXXXX";

// --- settings ---
static struct { char key[32], value[300]; } conf[64];
static int confs;
static char *conf_at(const char *key, bool make) {
	for (int i = 0; i < confs; i++) if (!strcmp(conf[i].key, key)) return conf[i].value;
	if (!make) return NULL;
	snprintf(conf[confs].key, sizeof(conf[0].key), "%s", key);
	return conf[confs++].value;
}
const char *config_get(const char *s, const char *k, const char *f) { (void)s; char *v = conf_at(k, false); return v ? v : f; }
void config_set(const char *s, const char *k, const char *v) { (void)s; snprintf(conf_at(k, true), 300, "%s", v); }
bool config_get_bool(const char *s, const char *k, bool f) { (void)s; char *v = conf_at(k, false); return v ? *v == '1' : f; }
void config_set_bool(const char *s, const char *k, bool v) { config_set(s, k, v ? "1" : "0"); }
bool config_save(void) { return true; }

// --- the card ---
static bool writable = true;
static unsigned long long room = 10ULL << 30;
const char *storage_sd_root(void) { return card; }
bool storage_sd_writable(void) { return writable; }
bool sysinfo_sd_usage(sysinfo_storage_t *out) { memset(out, 0, sizeof(*out)); out->present = true; out->free = room; return true; }

// --- the server: playlist "p1" has tracks 0..p1_count-1, the favourites 1000.. ---
static int p1_count = 120, fav_count = 2, first = 0;
static bool online = true;
static int browses;
int jellyfin_browse(jellyfin_browse_t browse, const char *id, int offset, jellyfin_entry_t *e, int limit, bool *more,
					char *error, size_t size) {
	browses++;
	if (!online) { snprintf(error, size, "offline"); return -1; }
	int base = first, count = p1_count;
	if (browse == JELLYFIN_BROWSE_FAVORITES) base = 1000, count = fav_count;
	else if (strcmp(id, "p1") != 0) { snprintf(error, size, "gone"); return -1; }
	int n = 0;
	for (; n < limit && offset + n < count; n++) {
		memset(&e[n], 0, sizeof(e[n]));
		// An album among the favourites is not a track.
		e[n].kind = browse == JELLYFIN_BROWSE_FAVORITES && n == 0 ? JELLYFIN_ITEM_ALBUM : JELLYFIN_ITEM_TRACK;
		snprintf(e[n].id, sizeof(e[n].id), "t%d", base + offset + n);
	}
	*more = offset + n < count;
	return n;
}

// --- cache and keep ---
static int fetched, dropped, broken = -1;
static char cached_before[32] = "", kept[768], keep_error[64];
bool jellyfincache_find_playable(const char *id, char *out, size_t n) { (void)out; (void)n; return !strcmp(id, cached_before); }
bool jellyfincache_get(const jellyfin_entry_t *t, bool wait, char *out, size_t n, char *error, size_t en) {
	assert(wait);
	fetched++;
	if (atoi(t->id + 1) == broken) { snprintf(error, en, "broken"); return false; }
	snprintf(out, n, "cache/%s", t->id);
	return true;
}
void jellyfincache_drop(const char *path) { (void)path; dropped++; }
bool streamkeep_busy(void) { return false; }
bool streamkeep_keep(const char *path, bool notify) {
	assert(!notify);
	snprintf(kept, sizeof(kept), "%s/%s.flac", card, path + 6);
	FILE *f = fopen(kept, "w");
	fputs("x", f);
	fclose(f);
	return true;
}
bool streamkeep_last_error(char *out, size_t n) { snprintf(out, n, "%s", keep_error); return out[0]; }
bool streamkeep_last_path(char *out, size_t n) { snprintf(out, n, "%s", kept); return true; }

// --- playlists: one at a time is enough ---
static char pl_name[256];
static char *pl[4096];
static int pl_count, pl_writes;
bool playlists_exists(const char *name) { return !strcmp(name, pl_name); }
bool playlists_create(const char *name) { snprintf(pl_name, sizeof(pl_name), "%s", name); pl_count = 0; pl_writes++; return true; }
bool playlists_delete(const char *name) { assert(playlists_exists(name)); pl_name[0] = '\0'; return true; }
int playlists_load(const char *name, char ***paths, char ***a, char ***b) {
	assert(playlists_exists(name) && !a && !b);
	*paths = pl;
	return pl_count;
}
void playlists_free_list(char **list, int count) { (void)list; (void)count; }
int playlists_add_tracks(const char *name, const char *const *paths, int count, bool dup, int *skipped, int *failed) {
	assert(playlists_exists(name) && dup);
	*skipped = *failed = 0;
	for (int i = 0; i < count; i++) pl[pl_count++] = strdup(paths[i]);
	return count;
}

static int allowed;
static bool some(void) { return allowed-- > 0; }

static jellyfinkeep_result_t run(bool (*go_on)(void)) {
	jellyfinkeep_result_t r;
	fetched = dropped = 0;
	jellyfinkeep_run(go_on, &r);
	return r;
}

int main(void) {
	assert(mkdtemp(card));
	assert(!jellyfinkeep_get_enabled() && jellyfinkeep_count() == 0);
	assert(jellyfinkeep_choose("p1", "Road / trip\n2", true) && jellyfinkeep_has("p1") && !jellyfinkeep_has("p2"));
	assert(strcmp(config_get("", "keep_0", ""), "+p1 Road / trip 2") == 0);

	// Stopped half way: nothing is lost, and there is no half playlist.
	allowed = 31; // the list itself, and thirty tracks
	jellyfinkeep_result_t r = run(some);
	assert(r.stopped && r.saved == 30 && pl_writes == 0);

	// Goes on where it was, through all three pages.
	strcpy(cached_before, "t40");
	r = run(NULL);
	assert(!r.stopped && r.saved == 90 && fetched == 90 && dropped == 89 && pl_count == 120);
	assert(strcmp(pl_name, "Road - trip 2 (Jellyfin)") == 0 && strstr(pl[119], "/t119.flac"));
	assert(config_get("", "keep_0", "")[0] == 'p'); // no longer fresh

	// Nothing new: nothing fetched, the playlist left alone.
	r = run(NULL);
	assert(r.saved == 0 && fetched == 0 && pl_writes == 1);

	// Two added on the server, one that will not come down.
	p1_count = 122;
	broken = 121;
	r = run(NULL);
	assert(r.saved == 1 && r.failed == 1 && pl_count == 121);
	broken = -1;
	r = run(NULL);
	assert(r.saved == 1 && r.failed == 0 && pl_count == 122);

	// Taken off the list: off the playlist, still on the card.
	first = 1;
	p1_count = 121;
	char path[300];
	snprintf(path, sizeof(path), "%s/t0.flac", card);
	r = run(NULL);
	assert(fetched == 0 && pl_count == 121 && access(path, F_OK) == 0);

	// Deleted by hand: not fetched again, until the list is chosen anew.
	snprintf(path, sizeof(path), "%s/t5.flac", card);
	unlink(path);
	r = run(NULL);
	assert(fetched == 0 && pl_count == 120);
	jellyfinkeep_choose("p1", "", false);
	assert(jellyfinkeep_count() == 0 && !config_get("", "keep_0", "x")[0]);
	jellyfinkeep_choose("p1", "Road", true);
	r = run(NULL);
	assert(r.saved == 1 && access(path, F_OK) == 0);

	// A line cut short by the power going costs one track, not the record.
	snprintf(path, sizeof(path), "%s/.local/jellyfin-kept.txt", card);
	FILE *f = fopen(path, "a");
	fputs("t500\tcut sho", f);
	fclose(f);
	p1_count = 122;
	r = run(NULL);
	assert(r.saved == 1);
	r = run(NULL);
	assert(fetched == 0);

	// No server: the playlist stays as it was. No room, or a read-only card: no tracks.
	int before = pl_count;
	online = false;
	r = run(NULL);
	assert(r.unreachable && pl_count == before);
	online = true;
	p1_count = 130;
	room = 1ULL << 29;
	r = run(NULL);
	assert(r.card_full && fetched == 0);
	room = 10ULL << 30;
	writable = false;
	browses = 0;
	r = run(NULL);
	assert(browses == 0);
	writable = true;

	// The favourites, and a list that is gone from the server beside them.
	jellyfinkeep_forget();
	assert(jellyfinkeep_choose("gone", "Gone", true) && jellyfinkeep_choose(JELLYFINKEEP_FAVORITES, "Favourites", true));
	r = run(NULL);
	assert(r.unreachable && r.saved == 1 && pl_count == 1 && strcmp(pl_name, "Favourites (Jellyfin)") == 0);

	// A long name is cut between two letters, never through one.
	jellyfinkeep_forget();
	char wide[JELLYFIN_TITLE_MAX] = "x";
	while (strlen(wide) < 180) strcat(wide, "\xD5\xA1");
	jellyfinkeep_choose("p1", wide, true);
	run(NULL);
	assert(strlen(pl_name) == 149 + strlen(" (Jellyfin)"));
	jellyfinkeep_forget();
	jellyfinkeep_choose("gone", "Gone", true);
	jellyfinkeep_choose(JELLYFINKEEP_FAVORITES, "Favourites", true);

	char id[16];
	for (int i = 0; i < JELLYFINKEEP_MAX_LISTS - 2; i++) {
		snprintf(id, sizeof(id), "x%d", i);
		assert(jellyfinkeep_choose(id, "x", true));
	}
	assert(!jellyfinkeep_choose("one-more", "x", true) && jellyfinkeep_choose("x3", "x", true));

	char cmd[300];
	snprintf(cmd, sizeof(cmd), "rm -r '%s'", card);
	assert(system(cmd) == 0);
	puts("jellyfinkeep: ok");
	return 0;
}
