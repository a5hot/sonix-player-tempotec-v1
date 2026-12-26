#ifndef CASTPLAY_H
#define CASTPLAY_H

#include <stdbool.h>
#include <stddef.h>

#include "src/system/remote/dlna_cast.h"

// Whole albums on a DLNA renderer.
//
// A plain cast (dlna_cast_play()) hands over one track and forgets about it.
// This keeps hold of the renderer instead: it follows what is playing there, so
// the player's own queue goes on by itself, the buttons work on the renderer
// and the volume keys move the renderer's volume.
//
// The queue stays where it always was. While a session is on, device_state.c
// sends each track here rather than to the decoder, and keeps the same track
// loaded and paused on the player: the screens go on showing it, and ending the
// session leaves it ready to go on through the headphones.
//
// All of the talking happens on a thread of its own. Nothing below waits for
// the network, and everything below is safe from any thread.

typedef enum {
	CASTPLAY_STOPPED, // the track ended and nothing followed it
	CASTPLAY_PLAYING,
	CASTPLAY_PAUSED,
} castplay_status_t;

typedef enum {
	CASTPLAY_EVENT_NONE,
	CASTPLAY_EVENT_STARTED,	 // the renderer took the first track
	CASTPLAY_EVENT_FINISHED, // the track is over: advance the queue, then castplay_settle()
	CASTPLAY_EVENT_WANT_NEXT, // the end is near: castplay_offer_next() if there is a next one
	CASTPLAY_EVENT_VOLUME,	 // the renderer's volume is known, or was moved
	CASTPLAY_EVENT_ENDED,	 // the session is over; castplay_message() says why
} castplay_event_t;

// The option, off by default: a cast sends one track, as it always did.
bool castplay_get_enabled(void);
void castplay_set_enabled(bool on);

// Starts a session with this track. The renderer is the one chosen on the DLNA
// page, or else the last one used. False when there is neither.
bool castplay_start(const char *path, const dlna_cast_tags_t *tags, double position);
bool castplay_can_start(void);
// Ends it: the renderer is told to stop.
void castplay_stop(void);
bool castplay_active(void);

// A track the queue moved to. False when no session is on, and then it is the
// decoder's. A track the renderer went on to by itself is not sent again.
bool castplay_play(const char *path, const dlna_cast_tags_t *tags, double position);
// The same, waiting for play.
bool castplay_hold(const char *path, const dlna_cast_tags_t *tags);
void castplay_offer_next(const char *path, const dlna_cast_tags_t *tags);
// After CASTPLAY_EVENT_FINISHED was handled: a renderer that went on by itself
// to a track the queue did not want is stopped.
void castplay_settle(void);

// Play or pause. False when there is nothing to resume: the track ended, or no
// session is on.
bool castplay_toggle(void);
void castplay_seek(double seconds);

// Where the renderer is. `duration` is 0 until it says.
castplay_status_t castplay_state(double *position, double *duration);

// The renderer's volume, -1 while unknown or when it has none to offer.
int castplay_volume(void);
// One step of the keys. False when the volume is not the renderer's.
bool castplay_change_volume(int delta);

const char *castplay_name(void);	// the renderer's name
const char *castplay_message(void); // why the last session ended, a text for tr(), or ""

// Called from the session's thread whenever castplay_take_event() has
// something: post it to the interface and take the events there.
void castplay_set_event_hook(void (*hook)(void));
castplay_event_t castplay_take_event(void);

#endif
