#ifndef DLNA_CAST_H
#define DLNA_CAST_H

#include <stdbool.h>
#include <stddef.h>

#define DLNA_CAST_MAX_TARGETS 8
#define DLNA_CAST_NAME_MAX 96
#define DLNA_CAST_URL_MAX 1024
#define DLNA_CAST_CONTROL_MAX 1024

typedef struct {
	char name[DLNA_CAST_NAME_MAX];
} dlna_cast_target_t;

// A renderer as discovery recorded it: where it lives, what to call, and in
// which service's name to call it.
typedef struct {
	char name[DLNA_CAST_NAME_MAX];
	char location[DLNA_CAST_URL_MAX];
	char control_url[DLNA_CAST_CONTROL_MAX];
	char service_type[160];
	// ConnectionManager is optional, and it is the only place a renderer says
	// which mime types it accepts -- see choose_mime().
	char manager_url[DLNA_CAST_CONTROL_MAX];
	char manager_type[160];
	// RenderingControl, optional as well: the renderer's volume.
	char rendering_url[DLNA_CAST_CONTROL_MAX];
	char rendering_type[160];
	// Denon and Marantz receivers: "http://host:port" of the web interface their
	// own app switches them on and off with. Empty for everything else.
	char power_url[96];
} dlna_cast_renderer_t;

// Parses a device description -- the body fetched from a LOCATION -- into a
// renderer record. The MediaRenderer does not have to be the root device:
// every HEOS product and most AV receivers answer the search with a
// vendor-rooted description and carry the renderer inside <deviceList>
// (issue #583), so the element whose deviceType names a MediaRenderer is
// found wherever it sits, and its friendlyName and serviceList are the ones
// taken. Exposed for tests; discovery itself is dlna_cast_scan().
bool dlna_cast_parse_description(const char *xml, const char *location, dlna_cast_renderer_t *out);

// UPnP control-point side of DLNA. Kept separate from dlna.c, which remains
// the original receiver implementation.
void dlna_cast_scan(void);
bool dlna_cast_scan_running(void);
int dlna_cast_targets(dlna_cast_target_t *out, int max);
int dlna_cast_selected(void);
void dlna_cast_select(int index);

// Starts sending the given local file to the selected renderer. Network work
// happens on a worker thread; the caller may be the UI thread.
bool dlna_cast_play(const char *path);
void dlna_cast_stop(void);
void dlna_cast_status(char *out, size_t size);

// The chosen receiver's power, for the page: known only for a renderer with a
// power_url. Asking happens on a worker thread, so what is returned is what was
// last heard; call it as often as the page is drawn.
typedef enum {
	DLNA_CAST_POWER_UNKNOWN = -1, // not that kind of renderer, or no answer
	DLNA_CAST_POWER_OFF, // standby, with the network still listening
	DLNA_CAST_POWER_ON,
} dlna_cast_power_t;
dlna_cast_power_t dlna_cast_selected_power(void);
void dlna_cast_switch_selected(bool on);

// ---------------------------------------------------------------------------
// The pieces an album cast (castplay.c) is made of. Every call below talks to
// the renderer and waits for its answer: never from the UI thread.

typedef struct {
	char title[256];
	char artist[256];
	char album[256];
} dlna_cast_tags_t;

typedef enum {
	DLNA_CAST_STOPPED,
	DLNA_CAST_PLAYING,
	DLNA_CAST_PAUSED,
	DLNA_CAST_BUSY, // between states, or one this player has no name for
} dlna_cast_state_t;

typedef struct {
	dlna_cast_state_t state;
	int position; // seconds, -1 when the renderer does not say
	int duration; // likewise, 0 when unknown
	char uri[256]; // what it says it is playing, "" when it does not
} dlna_cast_transport_t;

// The renderer chosen on the page. False when there is none.
bool dlna_cast_selected_renderer(dlna_cast_renderer_t *out);
// Reads the description at `location` again and makes that renderer the chosen
// one: how the last one used is found without a search.
bool dlna_cast_open(const char *location, dlna_cast_renderer_t *out);

dlna_cast_power_t dlna_cast_get_power(const dlna_cast_renderer_t *renderer);
bool dlna_cast_set_power(const dlna_cast_renderer_t *renderer, bool on);
// Switches a receiver in standby on and waits until it says it is. Returns at
// once for one that is on, or that cannot be asked.
void dlna_cast_wake(const dlna_cast_renderer_t *renderer);

// Hands the renderer a track and starts it. `uri_out` gets the address it was
// given, which is how it is recognised in dlna_cast_transport(). On failure
// the reason is in *error, a text for tr().
bool dlna_cast_load(const dlna_cast_renderer_t *renderer, const char *path, const dlna_cast_tags_t *tags,
					char *uri_out, size_t uri_size, const char **error);
// The track to go on with by itself when the current one ends. Optional for a
// renderer, so false is an ordinary answer. `playing_uri` is the address of the
// track it is on now, which has to stay available.
bool dlna_cast_load_next(const dlna_cast_renderer_t *renderer, const char *path, const dlna_cast_tags_t *tags,
						 const char *playing_uri, char *uri_out, size_t uri_size);
bool dlna_cast_command(const dlna_cast_renderer_t *renderer, const char *action); // "Play", "Pause", "Stop"
bool dlna_cast_seek(const dlna_cast_renderer_t *renderer, int seconds);
bool dlna_cast_transport(const dlna_cast_renderer_t *renderer, dlna_cast_transport_t *out);
int dlna_cast_get_volume(const dlna_cast_renderer_t *renderer); // -1 when it does not say
bool dlna_cast_set_volume(const dlna_cast_renderer_t *renderer, int percent);
// Stops serving every track.
void dlna_cast_withdraw(void);

// Where the picture of a track comes from: a malloc'd JPEG or PNG. Set once at
// startup; without it a track is announced with no picture.
void dlna_cast_set_cover_loader(bool (*loader)(const char *path, unsigned char **data, size_t *size));

#endif
