#include "castplay.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/system/core/config.h"
#include "src/system/core/utils.h"
#include "src/system/decode/growfile.h"

// How often the renderer is asked where it is. Overridden by the tests.
#ifndef CASTPLAY_POLL_MS
#define CASTPLAY_POLL_MS 1000
#endif
#define POLLS(n) ((int64_t)(n) * CASTPLAY_POLL_MS)

// How long before the end the next track is handed over.
#define NEXT_LEAD_SECS 25
// How close to the end a stop still counts as the end of the track.
#define END_SLACK_SECS 8
// How long a renderer gets to start playing: some buffer a whole track first.
#define START_TIMEOUT POLLS(30)
// How long its answers are ignored after a command: they still describe the
// moment before it.
#define SETTLE_TIME POLLS(2)
// Silence for this long is a renderer that is gone.
#define LOST_TIMEOUT POLLS(30)
// Nothing playing for this long ends the session, and lets the player sleep.
#define IDLE_TIMEOUT POLLS(15 * 60)

typedef enum { ASK_NOTHING, ASK_PLAY, ASK_PAUSE, ASK_STOP } ask_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static void (*event_hook)(void);

// Everything below is guarded by `lock`.
static unsigned session;		// counts sessions: a thread outliving its own touches nothing
static bool active;
static bool local_only_stop;	// ended without a word to the renderer
static unsigned events;			// one bit per castplay_event_t
static char renderer_name[DLNA_CAST_NAME_MAX];
static char message[96];
static char saved_location[DLNA_CAST_URL_MAX];

static char track_path[1024];
static dlna_cast_tags_t track_tags;
static double track_start;
static unsigned track_serial; // grows with every track sent here
static bool load_wanted;
static bool announced; // CASTPLAY_EVENT_STARTED was raised
static bool advancing; // the queue is moving on by itself, nobody pressed anything
static bool wake_wanted; // play was pressed: a receiver in standby is switched on for it
static bool moved; // the renderer is already on this track, the queue not yet

static char next_path[1024];
static dlna_cast_tags_t next_tags;
static bool next_wanted;

static ask_t ask;
static int seek_wanted = -1;
static int volume_wanted = -1;

static castplay_status_t status;
static double position;
static int64_t position_ms; // when `position` was right
static double duration;
static bool running; // it has started: until then the clock stands still
static int volume = -1;
static int64_t settle_until; // see SETTLE_TIME
static int64_t idle_since;

static int64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// --- with the lock held ---

static void raise_event(castplay_event_t event) { events |= 1u << event; }

static double position_now(void) {
	double at = position;
	if (status == CASTPLAY_PLAYING && running) at += (double)(now_ms() - position_ms) / 1000.0;
	return duration > 0 && at > duration ? duration : at;
}

static void set_position(double seconds) {
	position = seconds > 0 ? seconds : 0;
	position_ms = now_ms();
}

static void set_status(castplay_status_t value) {
	set_position(position_now()); // the clock starts or stops here
	if (value != CASTPLAY_PLAYING && status == CASTPLAY_PLAYING) idle_since = now_ms();
	status = value;
}

static void set_track(const char *path, const dlna_cast_tags_t *tags, double start) {
	snprintf(track_path, sizeof(track_path), "%s", path);
	track_tags = tags ? *tags : (dlna_cast_tags_t){0};
	track_start = start > 0 ? start : 0;
	track_serial++;
	next_wanted = false;
	next_path[0] = '\0';
	seek_wanted = -1;
	ask = ASK_NOTHING;
	duration = 0;
	running = false;
	set_position(track_start);
}

static void end_session(const char *why) {
	if (!active) return;
	set_position(position_now());
	active = false;
	status = CASTPLAY_STOPPED;
	volume = -1;
	snprintf(message, sizeof(message), "%s", why ? why : "");
	events = 0;
	raise_event(CASTPLAY_EVENT_ENDED);
	pthread_cond_broadcast(&wake);
}

// ---------------------------------------------------------------------------
// The session's thread
// ---------------------------------------------------------------------------

typedef struct {
	unsigned session;
	dlna_cast_renderer_t target;
	char location[DLNA_CAST_URL_MAX]; // to be opened first; empty when `target` is filled in
} worker_t;

// What the thread knows about the track the renderer has.
typedef struct {
	char uri[256];
	char next_uri[256]; // the one it was given to go on with, "" for none
	unsigned serial;	// which track_serial this is
	bool loaded;		// false once it stopped: play has to send it again
	bool started;		// it was seen playing
	bool named;			// it was seen reporting `uri` as its own
	int64_t since;		// when it was sent
	int last_position;	// the last one it reported, -1 for none
	int stops;			// polls in a row that found it stopped
	double seek_first;	// where to go once it plays
	bool next_asked;
} loaded_t;

static bool same_track(const char *reported, const char *uri) { return uri[0] && strcmp(reported, uri) == 0; }

static void send_track(worker_t *w, loaded_t *now) {
	char path[1024];
	dlna_cast_tags_t tags;
	pthread_mutex_lock(&lock);
	snprintf(path, sizeof(path), "%s", track_path);
	tags = track_tags;
	double start = position;
	unsigned serial = track_serial;
	bool by_hand = wake_wanted;
	wake_wanted = false;
	running = false;
	pthread_mutex_unlock(&lock);

	// Play switches a receiver on. The next track of an album does not: it was
	// switched off between the two, and by somebody.
	if (by_hand) dlna_cast_wake(&w->target);
	else if (dlna_cast_get_power(&w->target) == DLNA_CAST_POWER_OFF) {
		pthread_mutex_lock(&lock);
		if (active && session == w->session && track_serial == serial) {
			local_only_stop = true;
			end_session("cast_turned_off");
		}
		pthread_mutex_unlock(&lock);
		return;
	}
	pthread_mutex_lock(&lock);
	bool history = !active || session != w->session || track_serial != serial;
	pthread_mutex_unlock(&lock);
	if (history) return;

	// A track still coming down from a server: its size is not final, and the
	// size is the first thing a renderer is told.
	while (growfile_is_growing(path)) {
		struct timespec pause = {0, 200 * 1000 * 1000};
		nanosleep(&pause, NULL);
		pthread_mutex_lock(&lock);
		bool stale = !active || session != w->session || track_serial != serial;
		pthread_mutex_unlock(&lock);
		if (stale) return; // the next round of the loop sees to it
	}

	const char *error = NULL;
	*now = (loaded_t){.serial = serial, .since = now_ms(), .last_position = -1, .seek_first = start};
	now->loaded = dlna_cast_load(&w->target, path, &tags, now->uri, sizeof(now->uri), &error);
	now->since = now_ms();

	pthread_mutex_lock(&lock);
	if (active && session == w->session && track_serial == serial) {
		if (!now->loaded) {
			fprintf(stderr, "castplay: %s\n", error ? error : "not sent");
			end_session("cast_track_refused");
		} else settle_until = now->since + SETTLE_TIME;
	}
	pthread_mutex_unlock(&lock);
}

// Reads the renderer's answer against what it was asked to do. True when the
// loop should go on to a seek that was waiting for the track to start.
static bool follow(worker_t *w, loaded_t *now, const dlna_cast_transport_t *t, unsigned serial) {
	bool seek = false;
	pthread_mutex_lock(&lock);
	if (!active || session != w->session || track_serial != serial || load_wanted || now->serial != serial) {
		pthread_mutex_unlock(&lock);
		return false; // about a track that is history
	}
	int64_t at = now_ms();
	bool settled = at >= settle_until;
	bool ours = same_track(t->uri, now->uri);
	bool handed = same_track(t->uri, now->next_uri);
	// Renderers that do not name what they play: the place jumping back from
	// the end to the start says the same.
	if (!t->uri[0] && now->next_uri[0] && t->state == DLNA_CAST_PLAYING && t->position >= 0 && duration > 0 &&
		now->last_position >= duration - 2 * END_SLACK_SECS && t->position + END_SLACK_SECS < now->last_position) {
		handed = true;
	}

	if (handed && t->state != DLNA_CAST_STOPPED) {
		char path[sizeof(next_path)];
		snprintf(path, sizeof(path), "%s", next_path);
		dlna_cast_tags_t tags = next_tags;
		set_track(path, &tags, t->position);
		duration = t->duration;
		moved = running = advancing = true;
		raise_event(CASTPLAY_EVENT_FINISHED);
		loaded_t next = {.serial = track_serial, .loaded = true, .started = true, .named = t->uri[0] != '\0', .since = at,
						 .last_position = t->position};
		snprintf(next.uri, sizeof(next.uri), "%s", now->next_uri);
		*now = next;
	} else if (now->loaded && now->named && t->uri[0] && !ours && !handed) {
		// Somebody else's music: the renderer's own remote or another phone.
		local_only_stop = true;
		end_session("cast_taken_over");
	} else if (now->loaded) {
		if (ours) now->named = true;
		if (t->duration > 0) duration = t->duration;
		if (t->state == DLNA_CAST_PLAYING) {
			// Until it names the new track, it may still be on the one before.
			if (!now->started && (ours || !t->uri[0] || at - now->since > POLLS(3))) {
				now->started = running = true;
				set_position(position);
				idle_since = at;
				if (!announced) raise_event(CASTPLAY_EVENT_STARTED);
				announced = true;
				if (now->seek_first >= 1) seek = true;
			}
			now->stops = 0;
			if (now->started && settled) {
				if (status != CASTPLAY_PLAYING) set_status(CASTPLAY_PLAYING);
				if (t->position >= 0) set_position(t->position);
			}
			if (now->started && t->position >= 0) now->last_position = t->position;
			if (now->started && !now->next_asked && duration > 0 && duration - position_now() < NEXT_LEAD_SECS) {
				now->next_asked = true;
				raise_event(CASTPLAY_EVENT_WANT_NEXT);
			}
		} else if (t->state == DLNA_CAST_PAUSED) {
			now->stops = 0;
			if (settled && status == CASTPLAY_PLAYING) set_status(CASTPLAY_PAUSED);
			if (settled && t->position >= 0) set_position(t->position);
		} else if (t->state == DLNA_CAST_STOPPED && now->started && settled && ++now->stops >= 2) {
			// Twice, because some pass through "stopped" on their way to the
			// next track.
			now->loaded = false;
			bool finished = now->last_position < 0 || duration <= 0 || now->last_position >= duration - END_SLACK_SECS;
			if (finished) {
				set_status(CASTPLAY_STOPPED);
				advancing = true;
				raise_event(CASTPLAY_EVENT_FINISHED);
			} else {
				// Stopped at the renderer, halfway: the same as a pause here.
				set_status(CASTPLAY_PAUSED);
				set_position(now->last_position);
			}
		}
		if (active && !now->started && at - now->since > START_TIMEOUT) end_session("cast_did_not_start");
	}
	pthread_mutex_unlock(&lock);
	return seek;
}

static void notify(void) {
	pthread_mutex_lock(&lock);
	bool something = events != 0;
	pthread_mutex_unlock(&lock);
	if (something && event_hook) event_hook();
}

static void *worker(void *arg) {
	worker_t w = *(worker_t *)arg;
	free(arg);
	thread_be_low_priority("castplay");

	if (w.location[0] && !dlna_cast_open(w.location, &w.target)) {
		pthread_mutex_lock(&lock);
		if (session == w.session) end_session("cast_not_found");
		pthread_mutex_unlock(&lock);
		notify();
		return NULL;
	}

	loaded_t now = {.last_position = -1};
	int64_t heard = now_ms(), volume_due = 0;
	bool quiet = false;
	pthread_mutex_lock(&lock);
	if (session == w.session) {
		snprintf(renderer_name, sizeof(renderer_name), "%s", w.target.name);
		snprintf(saved_location, sizeof(saved_location), "%s", w.target.location);
	}
	for (;;) {
		// --- what is wanted ---
		if (!active || session != w.session) {
			quiet = local_only_stop || session != w.session;
			break;
		}
		bool load = load_wanted;
		load_wanted = false;
		ask_t what = load ? ASK_NOTHING : ask;
		ask = ASK_NOTHING;
		int seek = load ? -1 : seek_wanted;
		seek_wanted = -1;
		int level = volume_wanted;
		volume_wanted = -1;
		bool give_next = !load && next_wanted;
		next_wanted = false;
		char path[sizeof(next_path)];
		snprintf(path, sizeof(path), "%s", next_path);
		dlna_cast_tags_t tags = next_tags;
		unsigned serial = track_serial;
		pthread_mutex_unlock(&lock);

		if (level >= 0) {
			dlna_cast_set_volume(&w.target, level);
			volume_due = now_ms() + POLLS(4); // it may take a moment to say so
		}
		if (what == ASK_PLAY && (!now.loaded || now.serial != serial)) load = true;
		// Switched off while paused: it has to be woken, and has forgotten the track.
		if (what == ASK_PLAY && !load && dlna_cast_get_power(&w.target) == DLNA_CAST_POWER_OFF) load = true;
		if (load) {
			send_track(&w, &now);
		} else if (what == ASK_PLAY) {
			pthread_mutex_lock(&lock);
			wake_wanted = false; // awake already
			pthread_mutex_unlock(&lock);
			dlna_cast_command(&w.target, "Play");
		} else if (what == ASK_PAUSE && now.loaded && !dlna_cast_command(&w.target, "Pause")) {
			// Pausing is optional too. Stopped, and sent again from here later.
			dlna_cast_command(&w.target, "Stop");
			now.loaded = false;
		} else if (what == ASK_STOP && now.loaded) {
			dlna_cast_command(&w.target, "Stop");
			now.loaded = false;
		}
		if (seek >= 0) {
			if (now.started && now.loaded) dlna_cast_seek(&w.target, seek);
			else now.seek_first = seek;
			now.last_position = seek;
		}
		if (give_next && now.loaded && !growfile_is_growing(path)) {
			char uri[sizeof(now.next_uri)] = "";
			bool taken = dlna_cast_load_next(&w.target, path, &tags, now.uri, uri, sizeof(uri));
			snprintf(now.next_uri, sizeof(now.next_uri), "%s", taken ? uri : "");
		}

		// --- where it is ---
		dlna_cast_transport_t t;
		if (dlna_cast_transport(&w.target, &t)) {
			heard = now_ms();
			if (follow(&w, &now, &t, serial)) {
				dlna_cast_seek(&w.target, (int)now.seek_first);
				now.last_position = (int)now.seek_first;
				pthread_mutex_lock(&lock);
				if (track_serial == serial) {
					set_position(now.seek_first);
					settle_until = now_ms() + SETTLE_TIME;
				}
				pthread_mutex_unlock(&lock);
			}
		}
		if (now_ms() >= volume_due) {
			volume_due = now_ms() + POLLS(4);
			int read = dlna_cast_get_volume(&w.target);
			pthread_mutex_lock(&lock);
			if (active && session == w.session && volume_wanted < 0 && read != volume) {
				volume = read;
				raise_event(CASTPLAY_EVENT_VOLUME);
			}
			pthread_mutex_unlock(&lock);
		}

		pthread_mutex_lock(&lock);
		if (active && session == w.session) {
			if (now_ms() - heard > LOST_TIMEOUT) end_session("cast_lost");
			else if (status != CASTPLAY_PLAYING && now_ms() - idle_since > IDLE_TIMEOUT) end_session("");
		}
		pthread_mutex_unlock(&lock);
		notify();

		pthread_mutex_lock(&lock);
		// Paused, there is little to miss: asking less often saves the radio.
		struct timespec until;
		int64_t wait = POLLS(active && status != CASTPLAY_PLAYING && now.started && now_ms() >= settle_until ? 3 : 1);
		deadline_in_ms(&until, (int)wait);
		while (active && session == w.session && !load_wanted && ask == ASK_NOTHING && seek_wanted < 0 &&
			   volume_wanted < 0 && !next_wanted) {
			if (pthread_cond_timedwait(&wake, &lock, &until) != 0) break;
		}
	}
	bool newer = session != w.session;
	pthread_mutex_unlock(&lock);

	if (!quiet) dlna_cast_command(&w.target, "Stop");
	if (!newer) dlna_cast_withdraw();
	notify();
	return NULL;
}

// ---------------------------------------------------------------------------
// The interface
// ---------------------------------------------------------------------------

bool castplay_get_enabled(void) { return config_get_bool("dlna", "cast_albums", false); }

void castplay_set_enabled(bool on) {
	config_set_bool("dlna", "cast_albums", on);
	config_save();
	if (!on) castplay_stop();
}

static bool find_renderer(worker_t *w) {
	if (dlna_cast_selected_renderer(&w->target)) return true;
	snprintf(w->location, sizeof(w->location), "%s", config_get("dlna", "cast_location", ""));
	return w->location[0] != '\0';
}

bool castplay_can_start(void) {
	worker_t w = {0};
	return find_renderer(&w);
}

bool castplay_start(const char *path, const dlna_cast_tags_t *tags, double start) {
	worker_t *w = calloc(1, sizeof(*w));
	if (!w || !path || !path[0] || !find_renderer(w)) {
		free(w);
		return false;
	}
	pthread_mutex_lock(&lock);
	w->session = ++session;
	active = true;
	local_only_stop = false;
	events = 0;
	announced = false;
	message[0] = '\0';
	snprintf(renderer_name, sizeof(renderer_name), "%s", w->target.name);
	saved_location[0] = '\0';
	set_track(path, tags, start);
	load_wanted = wake_wanted = true;
	moved = advancing = false;
	volume = volume_wanted = -1;
	status = CASTPLAY_PLAYING;
	set_position(start);
	settle_until = 0;
	idle_since = now_ms();
	pthread_cond_broadcast(&wake);
	pthread_mutex_unlock(&lock);

	pthread_t thread;
	if (pthread_create(&thread, NULL, worker, w) != 0) {
		free(w);
		pthread_mutex_lock(&lock);
		active = false;
		pthread_mutex_unlock(&lock);
		return false;
	}
	pthread_detach(thread);
	return true;
}

void castplay_stop(void) {
	pthread_mutex_lock(&lock);
	end_session("");
	pthread_mutex_unlock(&lock);
}

bool castplay_active(void) {
	pthread_mutex_lock(&lock);
	bool on = active;
	pthread_mutex_unlock(&lock);
	return on;
}

bool castplay_play(const char *path, const dlna_cast_tags_t *tags, double start) {
	pthread_mutex_lock(&lock);
	bool on = active;
	if (on && moved && start <= 0 && strcmp(path, track_path) == 0) {
		moved = false; // it is there already
	} else if (on) {
		moved = false;
		set_track(path, tags, start);
		load_wanted = true;
		if (!advancing) wake_wanted = true;
		status = CASTPLAY_PLAYING;
		set_position(track_start);
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
	return on;
}

bool castplay_hold(const char *path, const dlna_cast_tags_t *tags) {
	pthread_mutex_lock(&lock);
	bool on = active;
	if (on) {
		moved = false;
		load_wanted = false;
		set_status(CASTPLAY_PAUSED);
		set_track(path, tags, 0);
		ask = ASK_STOP;
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
	return on;
}

void castplay_offer_next(const char *path, const dlna_cast_tags_t *tags) {
	pthread_mutex_lock(&lock);
	if (active && !moved && path && path[0]) {
		snprintf(next_path, sizeof(next_path), "%s", path);
		next_tags = tags ? *tags : (dlna_cast_tags_t){0};
		next_wanted = true;
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
}

void castplay_settle(void) {
	pthread_mutex_lock(&lock);
	advancing = false;
	if (active && moved) {
		moved = false;
		ask = ASK_STOP;
		set_status(CASTPLAY_STOPPED);
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
}

bool castplay_toggle(void) {
	pthread_mutex_lock(&lock);
	bool done = active && status != CASTPLAY_STOPPED;
	if (done) {
		bool pause = status == CASTPLAY_PLAYING;
		set_status(pause ? CASTPLAY_PAUSED : CASTPLAY_PLAYING);
		ask = pause ? ASK_PAUSE : ASK_PLAY;
		if (!pause) wake_wanted = true;
		if (pause && load_wanted) {
			load_wanted = false; // not sent yet: play will send it
		}
		settle_until = now_ms() + SETTLE_TIME;
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
	return done;
}

void castplay_seek(double seconds) {
	pthread_mutex_lock(&lock);
	if (active) {
		set_position(seconds);
		if (!load_wanted) seek_wanted = (int)position; // else it is sent from there
		settle_until = now_ms() + SETTLE_TIME;
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
}

castplay_status_t castplay_state(double *position_out, double *duration_out) {
	pthread_mutex_lock(&lock);
	castplay_status_t out = status;
	if (position_out) *position_out = position_now();
	if (duration_out) *duration_out = duration;
	pthread_mutex_unlock(&lock);
	return out;
}

int castplay_volume(void) {
	pthread_mutex_lock(&lock);
	int out = active ? volume : -1;
	pthread_mutex_unlock(&lock);
	return out;
}

bool castplay_change_volume(int delta) {
	pthread_mutex_lock(&lock);
	bool ours = active && volume >= 0;
	if (ours && delta) {
		// One at a time, whatever the step for headphones is: on a receiver one
		// is a whole decibel, and it is driving loudspeakers.
		int level = volume + (delta > 0 ? 1 : -1);
		volume = level < 0 ? 0 : level > 100 ? 100 : level;
		volume_wanted = volume;
		pthread_cond_broadcast(&wake);
	}
	pthread_mutex_unlock(&lock);
	return ours;
}

const char *castplay_name(void) {
	static _Thread_local char out[DLNA_CAST_NAME_MAX];
	pthread_mutex_lock(&lock);
	snprintf(out, sizeof(out), "%s", renderer_name);
	pthread_mutex_unlock(&lock);
	return out;
}

const char *castplay_message(void) {
	static _Thread_local char out[sizeof(message)];
	pthread_mutex_lock(&lock);
	snprintf(out, sizeof(out), "%s", message);
	pthread_mutex_unlock(&lock);
	return out;
}

void castplay_set_event_hook(void (*hook)(void)) { event_hook = hook; }

castplay_event_t castplay_take_event(void) {
	castplay_event_t out = CASTPLAY_EVENT_NONE;
	char location[sizeof(saved_location)] = "";
	pthread_mutex_lock(&lock);
	for (int i = CASTPLAY_EVENT_STARTED; i <= CASTPLAY_EVENT_ENDED; i++) {
		if (events & (1u << i)) {
			events &= ~(1u << i);
			out = (castplay_event_t)i;
			break;
		}
	}
	if (out == CASTPLAY_EVENT_STARTED) snprintf(location, sizeof(location), "%s", saved_location);
	pthread_mutex_unlock(&lock);

	// Remembered once it has really played something.
	if (location[0] && strcmp(location, config_get("dlna", "cast_location", "")) != 0) {
		config_set("dlna", "cast_location", location);
		config_save();
	}
	return out;
}
