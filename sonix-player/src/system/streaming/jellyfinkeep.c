#include "jellyfinkeep.h"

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
#include "src/system/streaming/streamkeep.h"

// Beyond this a list is a library, and belongs on the server.
#define KEEP_MAX_TRACKS 2000
#define KEEP_RECORD ".local/jellyfin-kept.txt"

typedef struct {
	char id[JELLYFIN_ID_MAX];
	char title[JELLYFIN_TITLE_MAX];
	bool fresh; // chosen since the last run: deleted tracks are fetched again
} keep_list_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t turn = PTHREAD_MUTEX_INITIALIZER;
static keep_list_t lists[JELLYFINKEEP_MAX_LISTS];
static int list_count = -1; // -1 until they were read from the settings

void jellyfinkeep_take_turn(void) { pthread_mutex_lock(&turn); }
void jellyfinkeep_end_turn(void) { pthread_mutex_unlock(&turn); }

// ---------------------------------------------------------------------------
// The chosen lists: [jellyfin] keep_0 = [+]<id> <title>
// ---------------------------------------------------------------------------

static void lists_load(void) {
	if (list_count >= 0) return;
	list_count = 0;
	for (int i = 0; i < JELLYFINKEEP_MAX_LISTS; i++) {
		char key[16];
		snprintf(key, sizeof(key), "keep_%d", i);
		const char *value = config_get("jellyfin", key, "");
		if (!value[0]) break;
		keep_list_t *list = &lists[list_count];
		list->fresh = value[0] == '+';
		value += list->fresh;
		size_t len = strcspn(value, " ");
		if (len == 0 || len >= sizeof(list->id)) continue;
		memcpy(list->id, value, len);
		list->id[len] = '\0';
		snprintf(list->title, sizeof(list->title), "%s", value[len] ? value + len + 1 : "");
		list_count++;
	}
}

static void lists_save(void) {
	for (int i = 0; i < JELLYFINKEEP_MAX_LISTS; i++) {
		char key[16], value[JELLYFIN_ID_MAX + JELLYFIN_TITLE_MAX + 4] = "";
		snprintf(key, sizeof(key), "keep_%d", i);
		if (i < list_count) {
			snprintf(value, sizeof(value), "%s%s %s", lists[i].fresh ? "+" : "", lists[i].id, lists[i].title);
		} else if (!config_get("jellyfin", key, "")[0]) {
			break;
		}
		config_set("jellyfin", key, value);
	}
	config_save();
}

static int list_find(const char *id) {
	lists_load();
	for (int i = 0; i < list_count; i++) {
		if (strcmp(lists[i].id, id) == 0) return i;
	}
	return -1;
}

bool jellyfinkeep_get_enabled(void) { return config_get_bool("jellyfin", "keep_lists", false); }

void jellyfinkeep_set_enabled(bool on) {
	config_set_bool("jellyfin", "keep_lists", on);
	config_save();
}

bool jellyfinkeep_has(const char *list_id) {
	if (!list_id || !list_id[0]) return false;
	pthread_mutex_lock(&lock);
	bool has = list_find(list_id) >= 0;
	pthread_mutex_unlock(&lock);
	return has;
}

int jellyfinkeep_count(void) {
	pthread_mutex_lock(&lock);
	lists_load();
	int count = list_count;
	pthread_mutex_unlock(&lock);
	return count;
}

bool jellyfinkeep_choose(const char *list_id, const char *title, bool keep) {
	if (!list_id || !list_id[0] || strchr(list_id, ' ') || strlen(list_id) >= JELLYFIN_ID_MAX) return false;
	pthread_mutex_lock(&lock);
	int at = list_find(list_id);
	bool ok = true;
	if (keep && at < 0) {
		ok = list_count < JELLYFINKEEP_MAX_LISTS;
		if (ok) {
			keep_list_t *list = &lists[list_count++];
			snprintf(list->id, sizeof(list->id), "%s", list_id);
			snprintf(list->title, sizeof(list->title), "%s", title ? title : "");
			for (char *p = list->title; *p; p++) {
				if ((unsigned char)*p < ' ') *p = ' '; // one line in the settings file
			}
			list->fresh = true;
		}
	} else if (!keep && at >= 0) {
		memmove(&lists[at], &lists[at + 1], (size_t)(list_count - at - 1) * sizeof(lists[0]));
		list_count--;
	}
	if (ok) lists_save();
	pthread_mutex_unlock(&lock);
	return ok;
}

void jellyfinkeep_forget(void) {
	pthread_mutex_lock(&lock);
	lists_load();
	list_count = 0;
	lists_save();
	pthread_mutex_unlock(&lock);
}

// ---------------------------------------------------------------------------
// What is on the card already: one line per track, "<id>\t<path on the card>".
// It lives on the card, so a second card is filled on its own account.
// ---------------------------------------------------------------------------

typedef struct {
	char id[JELLYFIN_ID_MAX];
	char *path; // relative to the card
} kept_t;

typedef struct {
	kept_t *items;
	int count, room;
	char card[256];
	char file[320];
} record_t;

static bool record_put(record_t *r, const char *id, const char *path) {
	for (int i = 0; i < r->count; i++) {
		if (strcmp(r->items[i].id, id) == 0) {
			char *copy = strdup(path);
			if (!copy) return false;
			free(r->items[i].path);
			r->items[i].path = copy;
			return true;
		}
	}
	if (r->count == r->room) {
		int room = r->room ? r->room * 2 : 128;
		kept_t *grown = realloc(r->items, (size_t)room * sizeof(*grown));
		if (!grown) return false;
		r->items = grown;
		r->room = room;
	}
	char *copy = strdup(path);
	if (!copy) return false;
	snprintf(r->items[r->count].id, sizeof(r->items[0].id), "%s", id);
	r->items[r->count++].path = copy;
	return true;
}

static void record_open(record_t *r, const char *card) {
	memset(r, 0, sizeof(*r));
	snprintf(r->card, sizeof(r->card), "%s", card);
	snprintf(r->file, sizeof(r->file), "%s/" KEEP_RECORD, card);
	FILE *f = fopen(r->file, "r");
	if (!f) return;
	char line[900];
	while (fgets(line, sizeof(line), f)) {
		char *tab = strchr(line, '\t');
		size_t len = strlen(line);
		// A line without its end was cut short by the power going.
		if (!tab || len == 0 || line[len - 1] != '\n' || tab - line >= JELLYFIN_ID_MAX) continue;
		line[len - 1] = *tab = '\0';
		record_put(r, line, tab + 1);
	}
	fclose(f);
}

static void record_close(record_t *r) {
	for (int i = 0; i < r->count; i++) free(r->items[i].path);
	free(r->items);
}

static const char *record_find(const record_t *r, const char *id) {
	for (int i = 0; i < r->count; i++) {
		if (strcmp(r->items[i].id, id) == 0) return r->items[i].path;
	}
	return NULL;
}

static void record_add(record_t *r, const char *id, const char *full_path) {
	size_t card_len = strlen(r->card);
	if (strncmp(full_path, r->card, card_len) != 0 || full_path[card_len] != '/') return;
	const char *path = full_path + card_len + 1;
	if (!record_put(r, id, path)) return;
	char dir[320];
	snprintf(dir, sizeof(dir), "%s/.local", r->card);
	mkdir(dir, 0755);
	FILE *f = fopen(r->file, "a");
	if (!f) return;
	fseek(f, 0, SEEK_END);
	// The line before may have been cut short: start on one of its own.
	fprintf(f, "%s%s\t%s\n", ftell(f) > 0 ? "\n" : "", id, path);
	fclose(f);
}

static bool full_path_of(const record_t *r, const char *path, char *out, size_t size) {
	struct stat st;
	return snprintf(out, size, "%s/%s", r->card, path) < (int)size && stat(out, &st) == 0 && S_ISREG(st.st_mode);
}

// ---------------------------------------------------------------------------
// The run
// ---------------------------------------------------------------------------

static jellyfin_entry_t *fetch_list(const char *id, int *count_out) {
	bool favorites = strcmp(id, JELLYFINKEEP_FAVORITES) == 0;
	jellyfin_entry_t *tracks = NULL;
	int count = 0, offset = 0;
	bool more = true;
	while (more && offset < KEEP_MAX_TRACKS) {
		jellyfin_entry_t *grown = realloc(tracks, (size_t)(count + JELLYFIN_PAGE_SIZE) * sizeof(*tracks));
		if (!grown) break;
		tracks = grown;
		char error[160] = "";
		more = false;
		int got = jellyfin_browse(favorites ? JELLYFIN_BROWSE_FAVORITES : JELLYFIN_BROWSE_PLAYLIST_ITEMS, favorites ? "" : id,
								  offset, tracks + count, JELLYFIN_PAGE_SIZE, &more, error, sizeof(error));
		if (got < 0) {
			// Half a list would take tracks off the playlist.
			fprintf(stderr, "jellyfinkeep: list not read: %s\n", error);
			free(tracks);
			return NULL;
		}
		if (got == 0) break;
		offset += got;
		int kept = count;
		for (int i = count; i < count + got; i++) {
			if (tracks[i].kind == JELLYFIN_ITEM_TRACK && tracks[i].id[0]) {
				if (kept != i) tracks[kept] = tracks[i];
				kept++;
			}
		}
		count = kept;
	}
	*count_out = count;
	return tracks;
}

// Download and copy. The copy streamed through the cache is dropped again,
// unless it was there before: two hundred tracks would push out everything the
// cache holds.
static bool save_track(const jellyfin_entry_t *track, char *path, size_t size) {
	char cached[512], error[160] = "";
	bool was_cached = jellyfincache_find_playable(track->id, cached, sizeof(cached));
	bool ok = jellyfincache_get(track, true, cached, sizeof(cached), error, sizeof(error));
	if (ok) {
		while (streamkeep_busy()) usleep(50 * 1000);
		ok = streamkeep_keep(cached, false);
		while (streamkeep_busy()) usleep(50 * 1000);
		if (streamkeep_last_error(error, sizeof(error))) ok = false;
		if (ok) ok = streamkeep_last_path(path, size);
		if (!was_cached) jellyfincache_drop(cached);
	}
	if (!ok) fprintf(stderr, "jellyfinkeep: '%s' not saved: %s\n", track->title, error);
	return ok;
}

static void write_playlist(const char *title, char **paths, int count) {
	char name[JELLYFIN_TITLE_MAX + 16];
	// A name of its own, so a list made on the player is never replaced.
	size_t len = strlen(title);
	if (len > 150) {
		len = 150;
		while (len > 0 && ((unsigned char)title[len] & 0xC0) == 0x80) len--; // not through a letter
	}
	snprintf(name, sizeof(name), "%.*s (Jellyfin)", (int)len, title);
	if (name[0] == '.') name[0] = '-'; // the player refuses such names
	for (char *p = name; *p; p++) {
		if (strchr("/\\:*?\"<>|", *p)) *p = '-';
	}
	char **now = NULL;
	int now_count = playlists_exists(name) ? playlists_load(name, &now, NULL, NULL) : -1;
	bool same = now_count == count;
	for (int i = 0; same && i < count; i++) same = strcmp(now[i], paths[i]) == 0;
	if (now) playlists_free_list(now, now_count);
	if (same || count == 0) return;
	if (now_count >= 0) playlists_delete(name);
	int skipped = 0, failed = 0;
	if (playlists_create(name)) {
		playlists_add_tracks(name, (const char *const *)paths, count, true, &skipped, &failed);
	}
}

static bool card_has_room(void) {
	sysinfo_storage_t usage;
	return !sysinfo_sd_usage(&usage) || !usage.present || usage.free > JELLYFINKEEP_MIN_FREE;
}

void jellyfinkeep_run(bool (*go_on)(void), jellyfinkeep_result_t *out) {
	memset(out, 0, sizeof(*out));
	const char *card = storage_sd_root();
	if (!card || !card[0] || !storage_sd_writable()) return;

	pthread_mutex_lock(&lock);
	lists_load();
	int count = list_count;
	keep_list_t *todo = malloc((size_t)(count ? count : 1) * sizeof(*todo));
	if (todo) memcpy(todo, lists, (size_t)count * sizeof(*todo));
	pthread_mutex_unlock(&lock);
	if (!todo) return;

	record_t record;
	record_open(&record, card);
	for (int l = 0; l < count && !out->stopped; l++) {
		if (go_on && !go_on()) {
			out->stopped = true;
			break;
		}
		int track_count = 0;
		jellyfin_entry_t *tracks = fetch_list(todo[l].id, &track_count);
		if (!tracks) {
			out->unreachable = true;
			continue; // it may just have been deleted on the server
		}
		char **paths = calloc((size_t)track_count + 1, sizeof(*paths));
		int path_count = 0, failed = 0;
		for (int i = 0; paths && i < track_count; i++) {
			char full[1024];
			const char *known = record_find(&record, tracks[i].id);
			bool there = known && full_path_of(&record, known, full, sizeof(full));
			if (!there && (!known || todo[l].fresh) && !out->card_full) {
				if (go_on && !go_on()) {
					out->stopped = true;
					break;
				}
				if (!card_has_room()) {
					out->card_full = true;
				} else {
					jellyfinkeep_take_turn();
					there = save_track(&tracks[i], full, sizeof(full));
					jellyfinkeep_end_turn();
					if (there) {
						out->saved++;
						record_add(&record, tracks[i].id, full);
					} else {
						failed++;
					}
				}
			}
			if (there && (paths[path_count] = strdup(full))) path_count++;
		}
		out->failed += failed;
		if (paths && !out->stopped) {
			write_playlist(todo[l].title, paths, path_count);
			if (failed == 0 && !out->card_full && todo[l].fresh) {
				pthread_mutex_lock(&lock);
				int at = list_find(todo[l].id);
				if (at >= 0) {
					lists[at].fresh = false;
					lists_save();
				}
				pthread_mutex_unlock(&lock);
			}
		}
		for (int i = 0; i < path_count; i++) free(paths[i]);
		free(paths);
		free(tracks);
	}
	record_close(&record);
	free(todo);
	fprintf(stderr, "jellyfinkeep: %d saved, %d failed%s%s%s\n", out->saved, out->failed, out->unreachable ? ", server not reached" : "",
			out->card_full ? ", card full" : "", out->stopped ? ", stopped" : "");
}
