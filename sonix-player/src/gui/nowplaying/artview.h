#ifndef ARTVIEW_H
#define ARTVIEW_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The album art view: a page over the player with the sleeve as wide as the
// panel and nothing under it but the bar, one line and the transport.
//
// It is not a layout. A tap on the middle of the sleeve brings it up over
// whichever arrangement is in force, and a tap on the middle of the big picture
// puts it away again; nothing underneath is moved, so there is nothing to put
// back. The player goes on being the one place that knows what is playing: this
// file draws what it is told and reports what was touched.
//
//   +--------------------+
//   |                    |
//   |     the sleeve     |   square, at the panel's width
//   |                    |
//   +--------------------+
//   | ----o------------- |   the bar, draggable
//   | Artist - Song 1:23 |   one line, and the time
//   |     |<   >   >|    |   the transport
//   +--------------------+

// How much of the picture's width and height the tap has to land in, in per
// cent. Sixty by sixty is a little over a third of the picture, in its middle:
// a thumb reaching for the bar and landing on the sleeve instead does nothing.
#define ARTVIEW_TAP_PCT 60

// How far a finger may wander and still have tapped.
#define ARTVIEW_TAP_SLOP_PX 12

// What the player is told when something here is touched.
typedef struct {
	void (*prev)(void);
	void (*play)(void);
	void (*next)(void);
	// The bar under a finger: LV_EVENT_PRESSED, VALUE_CHANGED, RELEASED or
	// PRESS_LOST, with the value (0 to 1000) it stands at.
	void (*scrub)(lv_event_code_t code, int value);
	// The picture was tapped in its middle.
	void (*dismiss)(void);
} artview_host_t;

// Everything the page shows, as the player has it at this moment.
typedef struct {
	const char *artist;
	const char *title;
	const char *elapsed;
	int value;		// where the bar stands, 0 to 1000
	bool has_bar;	// false on a live stream: no length, no time
	bool can_seek;	// false when the source cannot be scrubbed
	bool can_step;	// false when there is no previous and next
	bool busy;		// a station connecting: the buttons are dimmed
	const lv_image_dsc_t *prev_icon;
	const lv_image_dsc_t *play_icon;
	const lv_image_dsc_t *next_icon;
	int skip_icon_px;
	bool disc;		// the play button on a disc (the legacy look)
	bool tinted;	// the accents are the sleeve's colour
	lv_color_t accent;
	lv_color_t bar;
} artview_state_t;

// Builds the page, hidden, over all of `parent`. Once.
void artview_build(lv_obj_t *parent, int width, int height, const artview_host_t *host);

// The surface the picture is on, for the player to hang its own drag on.
lv_obj_t *artview_surface(void);

// `path` is the track (or picture file) the artwork belongs to; `stand_in` is
// the copy the player already has, drawn enlarged until this page's own has
// been decoded. It stays the player's: see artview_forget_borrowed().
void artview_open(const char *path, const lv_image_dsc_t *stand_in);

// Puts the page away, fading or at once.
void artview_close(bool animate);

bool artview_is_open(void);

// Another picture is wanted. The one on show stays until it has been decoded.
// An empty path means there is none.
void artview_set_path(const char *path);

// The blurred copy behind the controls, the size of the panel; NULL for none.
// Borrowed as well.
void artview_set_backdrop(const lv_image_dsc_t *backdrop);

// Lets go of both borrowed pictures. The player calls this before it frees them.
void artview_forget_borrowed(void);

void artview_show(const artview_state_t *state);

// The parts that move between two polls.
void artview_set_value(int value);
void artview_set_elapsed(const char *text);

// Whether a press that went down at `down` and came up at `up` was a tap in the
// middle of `picture`, across `across_pct` of its width and ARTVIEW_TAP_PCT of
// its height.
bool artview_tapped_middle(const lv_area_t *picture, int across_pct, const lv_point_t *down, const lv_point_t *up);

#endif // ARTVIEW_H
