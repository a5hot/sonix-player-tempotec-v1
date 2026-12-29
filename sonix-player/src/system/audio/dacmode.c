#include "dacmode.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/shell/confirm.h"
#include "src/gui/shell/gui.h"
#include "src/system/audio/alsa-controls.h"
#include "src/system/audio/audio.h"
#include "src/system/audio/eq.h"
#include "src/system/audio/replaygain.h"
#include "src/system/audio/usbaudio.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"

#define DACMODE_SECTION "usb"
#define DACMODE_KEY "line_mode"
#define DACMODE_KEY_ID "line_mode_id"
#define DACMODE_KEY_NAME "line_mode_name"
#define DACMODE_KEY_NO "line_mode_no_id" // the recognised DAC it was refused for

static bool engaged;

// Whether the DAC on the port is the remembered one: -1 until it has been
// asked. The routing watch asks once a second, and the answer only changes
// when a cable does.
static int port_match = -1;

// A recognised DAC has been connected and nobody has said yet whether it is a
// line-out destination. Asked from dacmode_sync(), which also sees a DAC that
// was there when the player started.
static bool ask_pending = true;

static void set_bypass(bool on) {
	eq_set_bypass(on);
	replaygain_set_bypass(on);
	audio_set_fade_bypass(on);
}

static bool port_is_ours(void) {
	if (port_match < 0) {
		char id[64], name[64];
		const char *wanted = config_get(DACMODE_SECTION, DACMODE_KEY_ID, "");
		port_match = usbaudio_card_identity(id, sizeof(id), name, sizeof(name)) && wanted[0] &&
					 strcmp(id, wanted) == 0;
	}
	return port_match == 1;
}

static void engage(void) {
	if (engaged) {
		return;
	}
	engaged = true;
	set_bypass(true);
	// The profile before line out: line out remembers the level to come back
	// to, and that has to be the USB-C one, not the headphone jack's.
	volume_profile_set_output(VOLUME_OUTPUT_USB);
	lineout_set(true);
	fprintf(stderr, "dacmode: on\n");
}

static void release(void) {
	if (!engaged) {
		return;
	}
	engaged = false;
	lineout_set(false);
	set_bypass(false);
	fprintf(stderr, "dacmode: off\n");
}

// Whether to ask about the DAC on the port. Once: the answer is kept, either way.
static bool wants_asking(char *id, size_t id_size, char *name, size_t name_size) {
	return usbaudio_known_line_dac() && usbaudio_card_identity(id, id_size, name, name_size) &&
		   !(dacmode_get_enabled() && port_is_ours()) &&
		   strcmp(config_get(DACMODE_SECTION, DACMODE_KEY_NO, ""), id) != 0;
}

static void ask_accepted(void *user) {
	(void)user;
	if (usbaudio_known_line_dac() && dacmode_set_enabled(true)) { // it may have been unplugged meanwhile
		gui_notify_popup_long("usb_line_tip");
	}
}

static void ask_refused(void *user) {
	(void)user;
	char id[64], name[64];
	if (usbaudio_known_line_dac() && usbaudio_card_identity(id, sizeof(id), name, sizeof(name))) {
		config_set(DACMODE_SECTION, DACMODE_KEY_NO, id);
		config_save();
	}
}

// From usbaudio_poll(), before the route moves: a level changed afterwards
// would be changed with the sound already leaving through the new output.
static bool port_changed(bool attached) {
	port_match = -1;
	ask_pending = attached;
	if (!attached) {
		if (!engaged) {
			return false;
		}
		release();
		volume_profile_set_output(headphone_jack_state() == JACK_BALANCED ? VOLUME_OUTPUT_BALANCED
																		  : VOLUME_OUTPUT_PHONES);
		return true; // the level on the status bar says it
	}
	char id[64], name[64], text[512];
	if (!dacmode_get_enabled() || !port_is_ours()) {
		if (!usbaudio_known_line_dac()) {
			return false;
		}
		// The usual notice, less the advice for DACs that cannot play hi-res.
		// None at all when the question is about to be asked.
		if (!wants_asking(id, sizeof(id), name, sizeof(name))) {
			snprintf(text, sizeof(text), "%s %s", tr("usbaudio_connected"), name);
			gui_notify_popup(text);
		}
		return true;
	}
	engage();

	dacmode_name(name, sizeof(name));
	size_t used = (size_t)snprintf(text, sizeof(text), "%s: %s", name, tr("usb_line_connected"));
	if (usbaudio_known_line_dac() && usbaudio_compat_mode()) {
		// Every track is being converted down to 48 kHz for nothing.
		snprintf(text + used, sizeof(text) - used, ". %s", tr("usb_line_compat_on"));
		gui_notify_popup_long(text);
	} else {
		gui_notify_popup(text);
	}
	return true;
}

void dacmode_init(void) {
	usbaudio_set_port_hook(port_changed);
	dacmode_sync(usbaudio_active() && !audio_output_is_bluetooth());
}

bool dacmode_get_enabled(void) { return config_get_bool(DACMODE_SECTION, DACMODE_KEY, false); }

bool dacmode_set_enabled(bool on) {
	if (on) {
		char id[64], name[64];
		if (usbaudio_card_identity(id, sizeof(id), name, sizeof(name))) {
			config_set(DACMODE_SECTION, DACMODE_KEY_ID, id);
			config_set(DACMODE_SECTION, DACMODE_KEY_NAME, name);
			config_set(DACMODE_SECTION, DACMODE_KEY_NO, "");
		} else if (!config_get(DACMODE_SECTION, DACMODE_KEY_ID, "")[0]) {
			return false;
		}
	}
	config_set_bool(DACMODE_SECTION, DACMODE_KEY, on);
	config_save();
	port_match = -1;
	dacmode_sync(on && usbaudio_active() && !audio_output_is_bluetooth());
	return true;
}

void dacmode_name(char *out, size_t out_size) {
	snprintf(out, out_size, "%s", config_get(DACMODE_SECTION, DACMODE_KEY_NAME, ""));
}

bool dacmode_engaged(void) { return engaged; }

void dacmode_sync(bool usb_is_output) {
	char id[64], name[64];
	if (usb_is_output && ask_pending && !confirm_visible()) {
		ask_pending = false;
		if (wants_asking(id, sizeof(id), name, sizeof(name))) {
			confirm_show_with_cancel(name, "usb_line_ask", "usb_line_ask_yes", ask_accepted, NULL, "usb_line_ask_no",
									 ask_refused, NULL);
		}
	}
	if (!usb_is_output || !dacmode_get_enabled() || !port_is_ours()) {
		release();
	} else {
		engage();
	}
}
