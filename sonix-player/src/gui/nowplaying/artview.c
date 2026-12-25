#include "artview.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/board_profile.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/playbutton.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/nowplaying/playerdeck.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/theme.h"

// The strip under the picture, from the foot of the panel up. Measured on the
// V1, where a square sleeve at the panel's 240 px leaves exactly 80: the bar
// with room for its knob, the line, and buttons a finger can hit.
#define DECK_HEIGHT 80
#define SIDE_PAD 12
#define BAR_TOP 6
#define LINE_TOP 20
#define BUTTON_SIZE 42
#define BUTTON_GAP 14

#define FADE_MS 160
#define POLL_MS 60

// No artwork at all: the note, on the ground the picture would have covered.
#define NOTE_PX 96

static artview_host_t host;

static lv_obj_t *page;
static lv_obj_t *surface;
static lv_obj_t *picture;
static lv_obj_t *note;
static lv_obj_t *deck;
static lv_obj_t *backdrop_img;
static lv_obj_t *bar;
static lv_obj_t *line;
static lv_obj_t *elapsed;
static lv_obj_t *prev_btn, *prev_img;
static lv_obj_t *play_btn, *play_img;
static lv_obj_t *next_btn, *next_img;

static int page_w, page_h, art_h;

static bool is_open;
static bool bar_held;
static lv_point_t pressed_at;

// This page's own copy of the picture, decoded at the size it is drawn at.
static cover_image_t own;
static bool borrowed; // the picture on show is the player's, enlarged
static char wanted[512];
static lv_timer_t *poll_timer;

bool artview_is_open(void) { return is_open; }

lv_obj_t *artview_surface(void) { return surface; }

bool artview_tapped_middle(const lv_area_t *area, int across_pct, const lv_point_t *down, const lv_point_t *up) {
	if (LV_ABS(up->x - down->x) > ARTVIEW_TAP_SLOP_PX || LV_ABS(up->y - down->y) > ARTVIEW_TAP_SLOP_PX) {
		return false;
	}
	int w = lv_area_get_width(area);
	int h = lv_area_get_height(area);
	int side = w * (100 - across_pct) / 200;
	int ends = h * (100 - ARTVIEW_TAP_PCT) / 200;
	return down->x >= area->x1 + side && down->x <= area->x2 - side && down->y >= area->y1 + ends &&
		   down->y <= area->y2 - ends;
}

// --- the picture -------------------------------------------------------------

static void picture_none(void) {
	lv_image_set_src(picture, NULL);
	lv_obj_set_hidden(picture, true);
	lv_obj_set_hidden(note, false);
	borrowed = false;
	cover_free(&own);
}

static void picture_poll_cb(lv_timer_t *timer) {
	cover_image_t image;
	bool finished = false;
	bool found = coverloader_take(COVERLOADER_ARTVIEW_SLOT, &image, &finished);
	if (!finished) {
		return;
	}
	lv_timer_pause(timer);
	if (!found) {
		picture_none();
		return;
	}
	// The new one goes up before the old one is freed, so nothing is ever drawn
	// from pixels that are gone.
	cover_image_t old = own;
	own = image;
	own.dsc.data = own.pixels;
	lv_image_set_src(picture, &own.dsc);
	lv_obj_invalidate(picture); // the same descriptor's address, other pixels
	lv_obj_set_hidden(picture, false);
	lv_obj_set_hidden(note, true);
	borrowed = false;
	cover_free(&old);
}

static void picture_request(const char *path) {
	snprintf(wanted, sizeof(wanted), "%s", path ? path : "");
	if (!wanted[0]) {
		coverloader_release(COVERLOADER_ARTVIEW_SLOT);
		lv_timer_pause(poll_timer);
		picture_none();
		return;
	}
	coverloader_request_player_art(COVERLOADER_ARTVIEW_SLOT, wanted, page_w);
	lv_timer_resume(poll_timer);
}

void artview_set_path(const char *path) {
	if (is_open && strcmp(wanted, path ? path : "") != 0) {
		picture_request(path);
	}
}

void artview_set_backdrop(const lv_image_dsc_t *backdrop) {
	if (!page) {
		return;
	}
	// Only the panel's own shape: the band another arrangement asks for, or a
	// block the height of a deck, would be a stretch of somebody else's picture.
	bool fits = is_open && backdrop && (int)backdrop->header.w == page_w && (int)backdrop->header.h == page_h;
	const void *src = fits ? backdrop : NULL;
	if (lv_image_get_src(backdrop_img) != src) {
		lv_image_set_src(backdrop_img, src);
	}
	lv_obj_set_hidden(backdrop_img, !fits);
	lv_obj_invalidate(backdrop_img);
}

void artview_forget_borrowed(void) {
	if (!page) {
		return;
	}
	artview_set_backdrop(NULL);
	if (borrowed) {
		borrowed = false;
		lv_image_set_src(picture, NULL);
		lv_obj_set_hidden(picture, true);
	}
}

// --- touch -------------------------------------------------------------------

static void surface_cb(lv_event_t *e) {
	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &pressed_at);
		return;
	}
	// A swipe that put the player away, or began to, is not a tap.
	if (!is_open || player_sheet_drag_active()) {
		return;
	}
	lv_point_t at;
	lv_indev_get_point(indev, &at);
	lv_area_t area;
	lv_obj_get_coords(surface, &area);
	if (artview_tapped_middle(&area, ARTVIEW_TAP_PCT, &pressed_at, &at)) {
		host.dismiss();
	}
}

static void bar_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) {
		bar_held = true;
	} else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		bar_held = false;
	} else if (code != LV_EVENT_VALUE_CHANGED) {
		return;
	}
	host.scrub(code, lv_slider_get_value(bar));
}

static void prev_cb(lv_event_t *e) {
	(void)e;
	host.prev();
}

static void play_cb(lv_event_t *e) {
	(void)e;
	host.play();
}

static void next_cb(lv_event_t *e) {
	(void)e;
	host.next();
}

// --- what it says ------------------------------------------------------------

void artview_set_value(int value) {
	if (is_open && !bar_held && lv_slider_get_value(bar) != value) {
		lv_slider_set_value(bar, value, LV_ANIM_OFF);
	}
}

void artview_set_elapsed(const char *text) {
	if (is_open && strcmp(lv_label_get_text(elapsed), text) != 0) {
		lv_label_set_text(elapsed, text);
	}
}

static void icon_set(lv_obj_t *img, const lv_image_dsc_t *src, int drawn_px) {
	if (src && lv_image_get_src(img) != src) {
		lv_image_set_src(img, src);
		theme_icon_fit_scale(img, src, drawn_px);
	}
}

void artview_show(const artview_state_t *state) {
	if (!is_open) {
		return;
	}
	char text[600];
	bool both = state->artist && state->artist[0] && state->title && state->title[0];
	snprintf(text, sizeof(text), "%s%s%s", state->artist ? state->artist : "", both ? " - " : "",
			 state->title ? state->title : "");
	scrolltext_set(line, text);

	lv_obj_set_hidden(bar, !state->has_bar);
	lv_obj_set_hidden(elapsed, !state->has_bar);
	lv_obj_set_clickable(bar, state->can_seek);
	if (!bar_held) {
		artview_set_value(state->value);
		artview_set_elapsed(state->elapsed);
	}
	lv_obj_set_style_bg_color(bar, state->bar, LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(bar, state->bar, LV_PART_KNOB);

	lv_obj_set_hidden(prev_btn, !state->can_step);
	lv_obj_set_hidden(next_btn, !state->can_step);
	icon_set(prev_img, state->prev_icon, state->skip_icon_px);
	icon_set(next_img, state->next_icon, state->skip_icon_px);
	if (state->play_icon && lv_image_get_src(play_img) != state->play_icon) {
		lv_image_set_src(play_img, state->play_icon);
	}
	playbutton_paint(play_btn, play_img, state->disc, state->accent, true, state->tinted);
	lv_obj_t *const buttons[] = {prev_btn, play_btn, next_btn};
	for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
		lv_obj_set_state(buttons[i], LV_STATE_DISABLED, state->busy);
	}
}

// --- coming and going --------------------------------------------------------

static void fade_cb(void *obj, int32_t value) { lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)value, 0); }

static void put_away(void) {
	lv_obj_set_hidden(page, true);
	lv_timer_pause(poll_timer);
	coverloader_release(COVERLOADER_ARTVIEW_SLOT);
	lv_image_set_src(backdrop_img, NULL);
	picture_none();
	wanted[0] = '\0';
}

static void faded_out_cb(lv_anim_t *a) {
	(void)a;
	if (!is_open) {
		put_away();
	}
}

static void fade_to(lv_opa_t opa, lv_anim_completed_cb_t done) {
	lv_anim_delete(page, fade_cb);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, page);
	lv_anim_set_exec_cb(&a, fade_cb);
	lv_anim_set_values(&a, lv_obj_get_style_opa(page, 0), opa);
	lv_anim_set_duration(&a, FADE_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	if (done) {
		lv_anim_set_completed_cb(&a, done);
	}
	lv_anim_start(&a);
}

void artview_open(const char *path, const lv_image_dsc_t *stand_in) {
	if (!page || is_open) {
		return;
	}
	is_open = true;
	bar_held = false;
	if (stand_in) {
		lv_image_set_src(picture, stand_in);
		lv_obj_set_hidden(picture, false);
		lv_obj_set_hidden(note, true);
		borrowed = true;
	}
	picture_request(path);
	if (lv_obj_is_hidden(page)) {
		lv_obj_set_style_opa(page, LV_OPA_TRANSP, 0);
		lv_obj_set_hidden(page, false);
	}
	fade_to(LV_OPA_COVER, NULL);
}

void artview_close(bool animate) {
	if (!page) {
		return;
	}
	bool was_open = is_open;
	is_open = false;
	if (bar_held) {
		// Put away under a finger on the bar: its release will not be heard.
		bar_held = false;
		host.scrub(LV_EVENT_PRESS_LOST, lv_slider_get_value(bar));
	}
	if (!animate) {
		lv_anim_delete(page, fade_cb);
		if (!lv_obj_is_hidden(page)) {
			put_away();
		}
	} else if (was_open) {
		fade_to(LV_OPA_TRANSP, faded_out_cb);
	}
}

// --- building ----------------------------------------------------------------

static lv_obj_t *button(lv_obj_t **img, int offset, lv_event_cb_t cb) {
	lv_obj_t *btn = lv_button_create(deck);
	lv_obj_set_size(btn, BUTTON_SIZE, BUTTON_SIZE);
	lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, offset, 0);
	lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_pad_all(btn, 0, 0);
	lv_obj_set_style_opa(btn, LV_OPA_40, LV_STATE_DISABLED);
	lv_obj_set_ext_click_area(btn, BUTTON_GAP / 2);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

	*img = lv_image_create(btn);
	lv_obj_set_style_image_recolor(*img, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(*img, LV_OPA_COVER, 0);
	lv_obj_center(*img);
	return btn;
}

void artview_build(lv_obj_t *parent, int width, int height, const artview_host_t *callbacks) {
	if (page) {
		return;
	}
	host = *callbacks;
	page_w = width;
	page_h = height;
	art_h = LV_MIN(width, height - DECK_HEIGHT);

	// Dark whatever the theme: what is on it is a photograph and the blur made
	// from it, and the player draws its own controls light over that too.
	page = lv_obj_create(parent);
	lv_obj_remove_style_all(page);
	lv_obj_set_ignore_layout(page, true);
	lv_obj_set_size(page, page_w, page_h);
	lv_obj_set_pos(page, 0, 0);
	lv_obj_set_style_bg_color(page, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(page, false);
	lv_obj_set_clickable(page, true); // nothing under it is within reach
	lv_obj_set_hidden(page, true);

	surface = lv_obj_create(page);
	lv_obj_remove_style_all(surface);
	lv_obj_set_size(surface, page_w, art_h);
	lv_obj_set_pos(surface, 0, 0);
	lv_obj_set_scrollable(surface, false);
	lv_obj_set_clickable(surface, true);
	lv_obj_add_event_cb(surface, surface_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(surface, surface_cb, LV_EVENT_SHORT_CLICKED, NULL);

	picture = lv_image_create(surface);
	lv_obj_set_size(picture, page_w, page_w);
	lv_obj_center(picture);
	// Decoded at this size it is drawn one pixel to one; the player's smaller
	// copy, standing in until then, is enlarged to fill it.
	lv_image_set_inner_align(picture, LV_IMAGE_ALIGN_COVER);
	lv_obj_set_clickable(picture, false);
	lv_obj_set_hidden(picture, true);

	note = lv_image_create(surface);
	lv_image_set_src(note, &icon_music_note);
	lv_obj_set_style_image_recolor(note, lv_color_make(120, 120, 120), 0);
	lv_obj_set_style_image_recolor_opa(note, LV_OPA_COVER, 0);
	theme_icon_fit_scale(note, &icon_music_note, NOTE_PX);
	lv_obj_center(note);
	lv_obj_set_clickable(note, false);

	deck = lv_obj_create(page);
	lv_obj_remove_style_all(deck);
	lv_obj_set_size(deck, page_w, page_h - art_h);
	lv_obj_set_pos(deck, 0, art_h);
	lv_obj_set_scrollable(deck, false);
	lv_obj_set_clickable(deck, false);

	backdrop_img = lv_image_create(deck);
	lv_obj_set_pos(backdrop_img, 0, -art_h); // its foot is the deck's
	lv_obj_set_clickable(backdrop_img, false);
	lv_obj_set_hidden(backdrop_img, true);

	bar = lv_slider_create(deck);
	lv_obj_set_size(bar, page_w - 2 * SIDE_PAD, PROGRESS_TRACK_HEIGHT);
	lv_obj_set_pos(bar, SIDE_PAD, BAR_TOP);
	lv_slider_set_range(bar, 0, 1000);
	lv_obj_set_ext_click_area(bar, 8);
	lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
	lv_obj_set_style_bg_color(bar, lv_color_white(), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(bar, LV_OPA_30, LV_PART_MAIN);
	lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
	lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_KNOB);
	lv_obj_set_style_border_color(bar, lv_color_white(), LV_PART_KNOB);
	lv_obj_set_style_border_opa(bar, LV_OPA_COVER, LV_PART_KNOB);
	lv_obj_set_style_border_width(bar, 2, LV_PART_KNOB);
	lv_obj_set_style_pad_all(bar, 4, LV_PART_KNOB);
	lv_obj_add_event_cb(bar, bar_cb, LV_EVENT_ALL, NULL);

	// The names take what the time leaves; a long pair scrolls.
	lv_obj_t *row = lv_obj_create(deck);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, page_w - 2 * SIDE_PAD, LV_SIZE_CONTENT);
	lv_obj_set_pos(row, SIDE_PAD, LINE_TOP);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(row, 8, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_clickable(row, false);

	line = lv_label_create(row);
	lv_label_set_text(line, "");
	lv_obj_set_flex_grow(line, 1);
	lv_obj_set_style_text_color(line, lv_color_white(), 0);
	lv_obj_set_style_text_font(line, bp_time_font(), 0);
	scrolltext_apply(line);

	elapsed = lv_label_create(row);
	lv_label_set_text(elapsed, "0:00");
	lv_obj_set_style_text_color(elapsed, lv_color_white(), 0);
	lv_obj_set_style_text_font(elapsed, bp_time_font(), 0);

	prev_btn = button(&prev_img, -(BUTTON_SIZE + BUTTON_GAP), prev_cb);
	play_btn = button(&play_img, 0, play_cb);
	next_btn = button(&next_img, BUTTON_SIZE + BUTTON_GAP, next_cb);

	poll_timer = lv_timer_create(picture_poll_cb, POLL_MS, NULL);
	lv_timer_pause(poll_timer);
}
