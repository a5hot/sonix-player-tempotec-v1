#ifndef DACMODE_H
#define DACMODE_H

#include <stdbool.h>
#include <stddef.h>

// "Line out for USB DAC": one remembered USB DAC (a Mojo 2, say) is treated as a
// line-out destination. While it is the output, line out is on -- the level
// fixed at 100, the DAC's own knob in charge -- and the sound effects are
// passed over. Unplugged, everything goes back to how the user had it: the
// saved equaliser, ReplayGain and fade settings are never written to.
//
// It belongs to one DAC on purpose. Full level is right for a desktop DAC with
// a volume control and wrong for a pair of USB-C headphones, and the port
// cannot tell the two apart; the user can, once, by switching the mode on with
// the DAC connected.
//
// Except for a DAC that says itself what it is: a Chord one (see
// usbaudio_known_line_dac()) is asked about when it is first connected, and
// tapping Line out with it connected is the same answer.
//
// Everything here runs on the GUI thread.

// Connects to usbaudio.c. After the saved volume levels are loaded: a DAC that
// was on the port at boot is taken up here.
void dacmode_init(void);

bool dacmode_get_enabled(void);

// Switching it on remembers the DAC on the port. With none connected the one
// remembered from before is kept; without either there is nothing to work with
// and false comes back.
bool dacmode_set_enabled(bool on);

// The remembered DAC's name, "" when there is none.
void dacmode_name(char *out, size_t out_size);

// True while the remembered DAC is the output and the effects are passed over.
bool dacmode_engaged(void);

// Told where the sound is going, by the routing watch, after it has chosen the
// volume profile. This is what lifts the mode while Bluetooth has the sound.
void dacmode_sync(bool usb_is_output);

#endif // DACMODE_H
