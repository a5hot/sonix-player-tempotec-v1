#include "dacmode.h"

#include <stdio.h>
#include <string.h>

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

static bool engaged;

// Whether the DAC on the port is the remembered one: -1 until it has been
// asked. The routing watch asks once a second, and the answer only changes
// when a cable does.
static int port_match = -1;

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

// From usbaudio_poll(), before the route moves: a level changed afterwards
// would be changed with the sound already leaving through the new output.
static bool port_changed(bool attached) {
	port_match = -1;
	if (!attached) {
		if (!engaged) {
			return false;
		}
		release();
		volume_profile_set_output(headphone_jack_state() == JACK_BALANCED ? VOLUME_OUTPUT_BALANCED
																		  : VOLUME_OUTPUT_PHONES);
		return true; // the level on the status bar says it
	}
	if (!dacmode_get_enabled() || !port_is_ours()) {
		return false;
	}
	engage();

	char name[64], text[192];
	dacmode_name(name, sizeof(name));
	snprintf(text, sizeof(text), "%s: %s", name, tr("usb_line_connected"));
	gui_notify_popup(text);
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
	if (!usb_is_output || !dacmode_get_enabled() || !port_is_ours()) {
		release();
	} else {
		engage();
	}
}
