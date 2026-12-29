// test_dacmode.c -- line out for one remembered USB DAC.
//
// What matters is the order: the level and the effects are settled before the
// route moves, the jacks never inherit level 100, and a DAC that is not the
// remembered one is left alone.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "src/system/audio/alsa-controls.h"
#include "src/system/audio/dacmode.h"

static bool attached, bluetooth, lineout, eq_off, rg_off, fade_off;
static const char *dac_id = "";
static bool (*hook)(bool);
static volume_output_t profile = VOLUME_OUTPUT_PHONES;
static int jack = JACK_NONE, popups;
static char popup[512], cfg_id[64], cfg_name[64], cfg_no[64];
static bool cfg_on, chord, compat, dialog;
static void (*dialog_ok)(void *), (*dialog_no)(void *);
static int asked;

void usbaudio_set_port_hook(bool (*h)(bool)) { hook = h; }
bool usbaudio_active(void) { return attached; }
bool usbaudio_card_identity(char *id, size_t is, char *name, size_t ns) {
	snprintf(id, is, "%s", attached ? dac_id : "");
	snprintf(name, ns, "%s", attached ? "Mojo 2" : "");
	return attached;
}
bool usbaudio_known_line_dac(void) { return attached && chord; }
bool usbaudio_compat_mode(void) { return compat; }
bool confirm_visible(void) { return dialog; }
void confirm_show_with_cancel(const char *title, const char *message, const char *ok, void (*on_ok)(void *), void *user,
							  const char *no, void (*on_no)(void *), void *no_user) {
	(void)message; (void)ok; (void)user; (void)no; (void)no_user;
	assert(strcmp(title, "Mojo 2") == 0);
	dialog = true; asked++; dialog_ok = on_ok; dialog_no = on_no;
}
void gui_notify_popup_long(const char *text);
bool audio_output_is_bluetooth(void) { return bluetooth; }
void audio_set_fade_bypass(bool on) { fade_off = on; }
void eq_set_bypass(bool on) { eq_off = on; }
void replaygain_set_bypass(bool on) { rg_off = on; }
int headphone_jack_state(void) { return jack; }
void lineout_set(bool on) {
	assert(!on || profile == VOLUME_OUTPUT_USB); // or the wrong level is kept
	lineout = on;
}
void volume_profile_set_output(volume_output_t out) {
	if (out != profile) lineout = false; // as alsa-controls.c does
	profile = out;
}
void gui_notify_popup(const char *text) { popups++; snprintf(popup, sizeof(popup), "%s", text); }
void gui_notify_popup_long(const char *text) { gui_notify_popup(text); }
const char *tr(const char *key) { return key; }
const char *config_get(const char *s, const char *k, const char *d) {
	(void)s; (void)d;
	return strcmp(k, "line_mode_id") == 0 ? cfg_id : strcmp(k, "line_mode_no_id") == 0 ? cfg_no : cfg_name;
}
bool config_get_bool(const char *s, const char *k, bool d) { (void)s; (void)k; (void)d; return cfg_on; }
void config_set(const char *s, const char *k, const char *v) {
	(void)s;
	if (strcmp(k, "line_mode_id") == 0) snprintf(cfg_id, sizeof(cfg_id), "%s", v);
	else if (strcmp(k, "line_mode_no_id") == 0) snprintf(cfg_no, sizeof(cfg_no), "%s", v);
	else snprintf(cfg_name, sizeof(cfg_name), "%s", v);
}
void config_set_bool(const char *s, const char *k, bool v) { (void)s; (void)k; cfg_on = v; }
bool config_save(void) { return true; }

static void expect(bool on) {
	assert(dacmode_engaged() == on && lineout == on && eq_off == on && rg_off == on && fade_off == on);
}
static bool plug(const char *id) { attached = true; dac_id = id; return hook(true); }
static bool unplug(void) { attached = false; return hook(false); }

int main(void) {
	dacmode_init();
	assert(!dacmode_set_enabled(true)); // no DAC, none remembered
	assert(!cfg_on);

	// Off: the usual notice stays usbaudio.c's.
	assert(!plug("245f:0819"));
	profile = VOLUME_OUTPUT_USB;
	expect(false);

	assert(dacmode_set_enabled(true));
	expect(true);
	assert(strcmp(cfg_id, "245f:0819") == 0);

	// Unplugged: quiet, and the jack's own level before the route moves.
	jack = JACK_BALANCED;
	assert(unplug());
	expect(false);
	assert(profile == VOLUME_OUTPUT_BALANCED && popups == 0);

	assert(plug("245f:0819"));
	expect(true);
	assert(profile == VOLUME_OUTPUT_USB && popups == 1);
	assert(strcmp(popup, "Mojo 2: usb_line_connected") == 0);

	// Line out switched off by hand stays off while the DAC is there.
	lineout_set(false);
	dacmode_sync(true);
	assert(!lineout && dacmode_engaged());
	unplug();

	// Another DAC -- USB-C headphones, say -- is none of this mode's business.
	assert(!plug("1234:5678"));
	profile = VOLUME_OUTPUT_USB;
	dacmode_sync(true);
	expect(false);
	assert(!unplug());

	// Bluetooth takes the sound and gives it back.
	assert(plug("245f:0819"));
	volume_profile_set_output(VOLUME_OUTPUT_BLUETOOTH);
	dacmode_sync(false);
	expect(false);
	volume_profile_set_output(VOLUME_OUTPUT_USB);
	dacmode_sync(true);
	expect(true);

	// Switched off with the DAC connected, and on again without it.
	assert(dacmode_set_enabled(false));
	expect(false);
	unplug();
	assert(dacmode_set_enabled(true) && !dacmode_engaged());
	assert(plug("245f:0819"));
	expect(true);

	// Already on the port when the player starts.
	unplug();
	attached = true;
	dacmode_init();
	expect(true);
	unplug();

	// A DAC that says what it is, met for the first time: one question, no
	// advice about 48 kHz, and nothing changes before the answer.
	cfg_on = false; cfg_id[0] = '\0'; chord = true; popups = 0; profile = VOLUME_OUTPUT_PHONES;
	assert(plug("245f:0001") && popups == 0 && asked == 0);
	profile = VOLUME_OUTPUT_USB;
	dacmode_sync(true); dacmode_sync(true);
	assert(asked == 1);
	expect(false);
	dialog = false; dialog_no(NULL);
	unplug();
	assert(plug("245f:0001") && strcmp(popup, "usbaudio_connected Mojo 2") == 0); // no means no
	dacmode_sync(true);
	assert(asked == 1);
	assert(dacmode_set_enabled(true) && !cfg_no[0]); // Line out tapped by hand is a yes
	expect(true);

	// Accepted: on now, and by itself from then on.
	unplug();
	cfg_on = false; cfg_id[0] = '\0';
	assert(plug("245f:0001"));
	profile = VOLUME_OUTPUT_USB;
	dacmode_sync(true);
	assert(asked == 2);
	dialog = false; dialog_ok(NULL);
	expect(true);
	assert(strcmp(popup, "usb_line_tip") == 0);
	unplug();
	assert(plug("245f:0001") && strcmp(popup, "Mojo 2: usb_line_connected") == 0);
	dacmode_sync(true);
	expect(true);
	assert(asked == 2);
	unplug();

	// The one piece of advice it can need.
	compat = true;
	assert(plug("245f:0001") && strstr(popup, "usb_line_compat_on"));
	unplug();

	// Answered after the cable was pulled: nothing to switch on.
	cfg_on = false; cfg_id[0] = '\0'; compat = false;
	plug("245f:0001"); profile = VOLUME_OUTPUT_USB; dacmode_sync(true);
	assert(asked == 3);
	unplug(); dialog = false; dialog_ok(NULL);
	assert(!cfg_on);
	expect(false);
	puts("dacmode: ok");
	return 0;
}
