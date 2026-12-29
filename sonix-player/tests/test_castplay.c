// An album cast (castplay.c) against a renderer that does what the test says.
// Its polls run every 20 ms here instead of every second.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "src/system/core/config.h"
#include "src/system/core/utils.h"
#include "src/system/decode/growfile.h"
#include "src/system/remote/castplay.h"

// --- the renderer ---

static pthread_mutex_t rlock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	bool chosen, reachable, takes_next, names_tracks, can_pause;
	dlna_cast_state_t state;
	int position, duration, volume;
	char uri[256], next[256];
	bool switchable, off;
	int wakes;
	int loads, nexts, plays, pauses, stops, seeks, last_seek, volumes, withdrawn;
	char title[256];
} r;
static int serial;
static bool growing;

bool growfile_is_growing(const char *path) { (void)path; return growing; }
void thread_be_low_priority(const char *name) { (void)name; }
void deadline_in_ms(struct timespec *out, unsigned int ms) {
	clock_gettime(CLOCK_REALTIME, out);
	out->tv_nsec += (long)(ms % 1000) * 1000000;
	out->tv_sec += ms / 1000 + out->tv_nsec / 1000000000;
	out->tv_nsec %= 1000000000;
}

static bool opt;
static char location[256];
bool config_get_bool(const char *s, const char *k, bool f) { (void)s; (void)k; (void)f; return opt; }
void config_set_bool(const char *s, const char *k, bool v) { (void)s; (void)k; opt = v; }
const char *config_get(const char *s, const char *k, const char *f) { (void)s; (void)k; return location[0] ? location : f; }
void config_set(const char *s, const char *k, const char *v) { (void)s; (void)k; snprintf(location, sizeof(location), "%s", v); }
bool config_save(void) { return true; }

#define LOCKED(expr) ({ pthread_mutex_lock(&rlock); __auto_type v_ = (expr); pthread_mutex_unlock(&rlock); v_; })

bool dlna_cast_selected_renderer(dlna_cast_renderer_t *out) {
	if (!r.chosen) return false;
	memset(out, 0, sizeof(*out));
	strcpy(out->name, "Receiver");
	strcpy(out->location, "http://receiver/desc.xml");
	return true;
}
bool dlna_cast_open(const char *where, dlna_cast_renderer_t *out) {
	memset(out, 0, sizeof(*out));
	strcpy(out->name, "Receiver");
	snprintf(out->location, sizeof(out->location), "%s", where);
	return LOCKED(r.reachable);
}
bool dlna_cast_load(const dlna_cast_renderer_t *t, const char *path, const dlna_cast_tags_t *tags, char *uri, size_t n,
					const char **error) {
	(void)t;
	if (strstr(path, "missing")) { *error = "This track cannot be shared over DLNA"; return false; }
	pthread_mutex_lock(&rlock);
	snprintf(r.uri, sizeof(r.uri), "http://player/%d%s", ++serial, path);
	snprintf(uri, n, "%s", r.uri);
	snprintf(r.title, sizeof(r.title), "%s", tags->title);
	r.next[0] = '\0';
	r.state = DLNA_CAST_PLAYING;
	r.position = 0;
	r.loads++;
	pthread_mutex_unlock(&rlock);
	*error = NULL;
	return true;
}
bool dlna_cast_load_next(const dlna_cast_renderer_t *t, const char *path, const dlna_cast_tags_t *tags,
						 const char *playing, char *uri, size_t n) {
	(void)t; (void)tags;
	pthread_mutex_lock(&rlock);
	assert(strcmp(playing, r.uri) == 0);
	bool ok = r.takes_next;
	if (ok) {
		snprintf(r.next, sizeof(r.next), "http://player/%d%s", ++serial, path);
		snprintf(uri, n, "%s", r.next);
	}
	r.nexts++;
	pthread_mutex_unlock(&rlock);
	return ok;
}
bool dlna_cast_command(const dlna_cast_renderer_t *t, const char *action) {
	(void)t;
	bool ok = true;
	pthread_mutex_lock(&rlock);
	if (!strcmp(action, "Play")) r.plays++, r.state = DLNA_CAST_PLAYING;
	else if (!strcmp(action, "Stop")) r.stops++, r.state = DLNA_CAST_STOPPED;
	else if ((ok = r.can_pause)) r.pauses++, r.state = DLNA_CAST_PAUSED;
	pthread_mutex_unlock(&rlock);
	return ok;
}
bool dlna_cast_seek(const dlna_cast_renderer_t *t, int seconds) {
	(void)t;
	pthread_mutex_lock(&rlock);
	r.seeks++;
	r.last_seek = r.position = seconds;
	pthread_mutex_unlock(&rlock);
	return true;
}
bool dlna_cast_transport(const dlna_cast_renderer_t *t, dlna_cast_transport_t *out) {
	(void)t;
	pthread_mutex_lock(&rlock);
	*out = (dlna_cast_transport_t){.state = r.state, .position = r.position, .duration = r.duration};
	if (r.names_tracks) snprintf(out->uri, sizeof(out->uri), "%s", r.uri);
	bool ok = r.reachable;
	pthread_mutex_unlock(&rlock);
	return ok;
}
int dlna_cast_get_volume(const dlna_cast_renderer_t *t) { (void)t; return LOCKED(r.volume); }
bool dlna_cast_set_volume(const dlna_cast_renderer_t *t, int percent) {
	(void)t;
	pthread_mutex_lock(&rlock);
	r.volume = percent;
	r.volumes++;
	pthread_mutex_unlock(&rlock);
	return true;
}
dlna_cast_power_t dlna_cast_get_power(const dlna_cast_renderer_t *t) {
	(void)t;
	return LOCKED(!r.switchable ? DLNA_CAST_POWER_UNKNOWN : r.off ? DLNA_CAST_POWER_OFF : DLNA_CAST_POWER_ON);
}
void dlna_cast_wake(const dlna_cast_renderer_t *t) {
	(void)t;
	pthread_mutex_lock(&rlock);
	if (r.switchable && r.off) r.off = false, r.wakes++;
	pthread_mutex_unlock(&rlock);
}
void dlna_cast_withdraw(void) { (void)LOCKED(r.withdrawn++); }

// --- the test's side ---

static void nap(int ms) { nanosleep(&(struct timespec){ms / 1000, ms % 1000 * 1000000L}, NULL); }

#define WAIT(cond) do { int n_ = 0; while (!(cond)) { nap(5); if (++n_ >= 600) { \
	fprintf(stderr, "line %d: never: %s\n", __LINE__, #cond); assert(0); } } } while (0)

// Waits for one event, passing over the volume's.
static castplay_event_t next_event(void) {
	castplay_event_t e;
	for (int n = 0; n < 600; n++, nap(5))
		if ((e = castplay_take_event()) != CASTPLAY_EVENT_NONE && e != CASTPLAY_EVENT_VOLUME) return e;
	return CASTPLAY_EVENT_NONE;
}
static castplay_event_t no_event(int ms) {
	castplay_event_t e;
	for (int n = 0; n < ms / 5; n++, nap(5))
		if ((e = castplay_take_event()) != CASTPLAY_EVENT_NONE && e != CASTPLAY_EVENT_VOLUME) return e;
	return CASTPLAY_EVENT_NONE;
}

static dlna_cast_tags_t tags(const char *title) {
	dlna_cast_tags_t t = {0};
	snprintf(t.title, sizeof(t.title), "%s", title);
	return t;
}
static bool play(const char *path) { dlna_cast_tags_t t = tags(path); return castplay_play(path, &t, -1); }
static void put(dlna_cast_state_t state, int position) {
	pthread_mutex_lock(&rlock);
	r.state = state;
	r.position = position;
	pthread_mutex_unlock(&rlock);
}
static void begin(double from) {
	castplay_stop();
	nap(120);
	while (castplay_take_event() != CASTPLAY_EVENT_NONE) {}
	pthread_mutex_lock(&rlock);
	memset(&r, 0, sizeof(r));
	r.chosen = r.reachable = r.takes_next = r.names_tracks = r.can_pause = true;
	r.duration = 200;
	r.volume = 38;
	pthread_mutex_unlock(&rlock);
	dlna_cast_tags_t t = tags("One");
	assert(castplay_start("/1.flac", &t, from));
	assert(next_event() == CASTPLAY_EVENT_STARTED);
}
static castplay_status_t state(void) { return castplay_state(NULL, NULL); }

static void test_goes_on_by_itself(void) {
	begin(0);
	assert(strcmp(r.title, "One") == 0);
	assert(no_event(100) == CASTPLAY_EVENT_NONE); // nothing is asked in the middle of a track
	put(DLNA_CAST_PLAYING, 185);
	assert(next_event() == CASTPLAY_EVENT_WANT_NEXT);
	dlna_cast_tags_t t = tags("Two");
	castplay_offer_next("/2.flac", &t);
	WAIT(r.next[0] != 0);
	// The renderer steps over to it.
	pthread_mutex_lock(&rlock);
	strcpy(r.uri, r.next);
	r.position = 0;
	pthread_mutex_unlock(&rlock);
	assert(next_event() == CASTPLAY_EVENT_FINISHED);
	assert(play("/2.flac"));
	castplay_settle();
	nap(100);
	assert(LOCKED(r.loads) == 1 && LOCKED(r.stops) == 0 && state() == CASTPLAY_PLAYING); // not sent twice
}

static void test_queue_changed_its_mind(void) {
	test_goes_on_by_itself();
	put(DLNA_CAST_PLAYING, 190);
	assert(next_event() == CASTPLAY_EVENT_WANT_NEXT);
	dlna_cast_tags_t t = tags("Three");
	castplay_offer_next("/3.flac", &t);
	WAIT(strstr(r.next, "/3.flac"));
	pthread_mutex_lock(&rlock);
	strcpy(r.uri, r.next);
	r.position = 1;
	pthread_mutex_unlock(&rlock);
	assert(next_event() == CASTPLAY_EVENT_FINISHED);
	castplay_settle(); // the queue had nothing more: it must not play on
	WAIT(LOCKED(r.stops) == 1);
	assert(castplay_active() && state() == CASTPLAY_STOPPED);
}

static void test_without_a_next(void) {
	begin(0);
	pthread_mutex_lock(&rlock); r.takes_next = r.names_tracks = false; pthread_mutex_unlock(&rlock);
	put(DLNA_CAST_PLAYING, 190);
	assert(next_event() == CASTPLAY_EVENT_WANT_NEXT);
	castplay_offer_next("/2.flac", NULL);
	WAIT(LOCKED(r.nexts) == 1);
	put(DLNA_CAST_PLAYING, 199);
	nap(60);
	put(DLNA_CAST_STOPPED, 0);
	assert(next_event() == CASTPLAY_EVENT_FINISHED);
	assert(state() == CASTPLAY_STOPPED && !castplay_toggle());
	assert(play("/2.flac"));
	WAIT(LOCKED(r.loads) == 2);
	nap(100);
	assert(state() == CASTPLAY_PLAYING);
	// And one that takes it, but never says what it is playing.
	pthread_mutex_lock(&rlock); r.takes_next = true; pthread_mutex_unlock(&rlock);
	put(DLNA_CAST_PLAYING, 190);
	assert(next_event() == CASTPLAY_EVENT_WANT_NEXT);
	castplay_offer_next("/3.flac", NULL);
	WAIT(LOCKED(r.nexts) == 2);
	nap(60);
	put(DLNA_CAST_PLAYING, 1);
	assert(next_event() == CASTPLAY_EVENT_FINISHED);
}

static void test_pause_seek_and_stop_at_the_renderer(void) {
	begin(0);
	assert(castplay_toggle() && state() == CASTPLAY_PAUSED);
	WAIT(LOCKED(r.pauses) == 1);
	castplay_seek(50);
	WAIT(LOCKED(r.last_seek) == 50);
	assert(castplay_toggle());
	WAIT(LOCKED(r.plays) == 1);
	nap(100);
	// Stopped with its own remote, halfway: a pause here, no next track.
	put(DLNA_CAST_PLAYING, 60);
	nap(60);
	put(DLNA_CAST_STOPPED, 0);
	WAIT(state() == CASTPLAY_PAUSED);
	double at = 0;
	castplay_state(&at, NULL);
	assert(at == 60 && no_event(60) == CASTPLAY_EVENT_NONE);
	assert(castplay_toggle()); // sent again, from there
	WAIT(LOCKED(r.loads) == 2);
	WAIT(LOCKED(r.last_seek) == 60);
}

static void test_starts_where_the_player_was(void) {
	begin(75);
	WAIT(LOCKED(r.last_seek) == 75);
	double at = 0;
	castplay_state(&at, NULL);
	assert(at >= 75 && at < 80);
}

static void test_changing_track_while_paused(void) {
	begin(0);
	assert(play("/2.flac"));
	assert(castplay_toggle()); // before the new track was sent
	nap(100);
	assert(castplay_toggle());
	WAIT(strstr(r.uri, "/2.flac"));
}

static void test_volume(void) {
	begin(0);
	WAIT(castplay_volume() == 38);
	assert(castplay_change_volume(10) && castplay_volume() == 39); // one at a time, always
	WAIT(LOCKED(r.volume) == 39);
	for (int i = 0; i < 100; i++) castplay_change_volume(-5);
	WAIT(LOCKED(r.volume) == 0);
	assert(LOCKED(r.volumes) < 60); // held keys are not sent one by one
	pthread_mutex_lock(&rlock); r.volume = 20; pthread_mutex_unlock(&rlock); // its own remote
	WAIT(castplay_volume() == 20);
	pthread_mutex_lock(&rlock); r.volume = -1; pthread_mutex_unlock(&rlock);
	WAIT(castplay_volume() == -1);
	assert(!castplay_change_volume(1));
}

static void test_endings(void) {
	// By hand: the renderer is told, and nothing is said about it.
	begin(0);
	castplay_stop();
	assert(next_event() == CASTPLAY_EVENT_ENDED && !castplay_message()[0]);
	WAIT(LOCKED(r.stops) == 1 && LOCKED(r.withdrawn) >= 1);
	assert(!castplay_active() && !play("/2.flac") && castplay_volume() == -1 && !castplay_toggle());

	// Another phone took the renderer: it is left alone.
	begin(0);
	nap(60);
	pthread_mutex_lock(&rlock); strcpy(r.uri, "http://elsewhere/song"); pthread_mutex_unlock(&rlock);
	assert(next_event() == CASTPLAY_EVENT_ENDED && strcmp(castplay_message(), "cast_taken_over") == 0);
	nap(60);
	assert(LOCKED(r.stops) == 0);

	begin(0);
	pthread_mutex_lock(&rlock); r.reachable = false; pthread_mutex_unlock(&rlock);
	assert(next_event() == CASTPLAY_EVENT_ENDED && strcmp(castplay_message(), "cast_lost") == 0);

	begin(0);
	assert(play("/missing.flac"));
	assert(next_event() == CASTPLAY_EVENT_ENDED && castplay_message()[0]);
}

static void test_remembers_the_renderer(void) {
	begin(0);
	assert(strcmp(location, "http://receiver/desc.xml") == 0);
	castplay_stop();
	assert(next_event() == CASTPLAY_EVENT_ENDED);
	r.chosen = false;
	assert(castplay_can_start() && castplay_start("/1.flac", NULL, 0));
	assert(next_event() == CASTPLAY_EVENT_STARTED && strcmp(castplay_name(), "Receiver") == 0);
	castplay_stop();
	assert(next_event() == CASTPLAY_EVENT_ENDED);
	r.reachable = false;
	assert(castplay_start("/1.flac", NULL, 0));
	assert(next_event() == CASTPLAY_EVENT_ENDED && strcmp(castplay_message(), "cast_not_found") == 0);
	location[0] = '\0';
	assert(!castplay_can_start() && !castplay_start("/1.flac", NULL, 0) && !castplay_active());
}

static void switch_off(void) {
	pthread_mutex_lock(&rlock);
	r.switchable = r.off = true;
	r.state = DLNA_CAST_STOPPED;
	pthread_mutex_unlock(&rlock);
}

// A receiver that can be switched: play wakes it, an album going on does not.
static void test_receiver_power(void) {
	begin(0);
	castplay_stop();
	assert(next_event() == CASTPLAY_EVENT_ENDED);
	switch_off();
	assert(castplay_start("/1.flac", NULL, 0));
	assert(next_event() == CASTPLAY_EVENT_STARTED && LOCKED(r.wakes) == 1);

	// Switched off while paused: play wakes it and sends the track again.
	put(DLNA_CAST_PLAYING, 60);
	WAIT(({ double at = 0; castplay_state(&at, NULL); at >= 60; }));
	assert(castplay_toggle());
	WAIT(LOCKED(r.pauses) == 1);
	int loads = LOCKED(r.loads);
	switch_off();
	assert(castplay_toggle());
	WAIT(LOCKED(r.wakes) == 2 && LOCKED(r.loads) == loads + 1);

	// A track picked by hand wakes it too.
	nap(100);
	switch_off();
	assert(play("/2.flac"));
	WAIT(LOCKED(r.wakes) == 3 && strstr(r.uri, "/2.flac"));

	// Switched off as a track ended: the next one leaves it off.
	nap(100);
	put(DLNA_CAST_PLAYING, 198);
	nap(100);
	switch_off();
	castplay_event_t e = next_event();
	if (e == CASTPLAY_EVENT_WANT_NEXT) e = next_event();
	assert(e == CASTPLAY_EVENT_FINISHED);
	assert(play("/3.flac"));
	castplay_settle();
	assert(next_event() == CASTPLAY_EVENT_ENDED && strcmp(castplay_message(), "cast_turned_off") == 0);
	assert(LOCKED(r.wakes) == 3 && LOCKED(r.off) && !strstr(r.uri, "/3.flac"));
}

int main(void) {
	test_goes_on_by_itself();
	test_queue_changed_its_mind();
	test_without_a_next();
	test_pause_seek_and_stop_at_the_renderer();
	test_starts_where_the_player_was();
	test_changing_track_while_paused();
	test_volume();
	test_endings();
	test_remembers_the_renderer();
	test_receiver_power();
	puts("castplay: ok");
	return 0;
}
