#ifndef JELLYFINKEEP_H
#define JELLYFINKEEP_H

#include <stdbool.h>
#include <stddef.h>

// Jellyfin lists that are kept on the card.
//
// The save button of the Jellyfin page copies the tracks it is shown, once.
// This remembers whole lists instead -- playlists and the favourites -- and
// tops the card up whenever the server can be reached: what was added to a list
// at home is on the card for the road. Each list also becomes a playlist of the
// player's own, in the server's order, and that one plays without a network.
//
// Nothing here ever deletes music. A track taken off a list leaves the playlist
// and stays on the card, and one deleted from the card by hand is not fetched
// again unless its list is chosen anew.

// What the favourites answer to, where a playlist has the server's id.
#define JELLYFINKEEP_FAVORITES "favorites"
#define JELLYFINKEEP_MAX_LISTS 20
// The card is never filled further than this.
#define JELLYFINKEEP_MIN_FREE (1024ULL * 1024 * 1024)

// The option, off by default. The chosen lists are remembered either way.
bool jellyfinkeep_get_enabled(void);
void jellyfinkeep_set_enabled(bool on);

bool jellyfinkeep_has(const char *list_id);
int jellyfinkeep_count(void);
// Chooses a list, or lets go of it. False when there are too many already.
bool jellyfinkeep_choose(const char *list_id, const char *title, bool keep);
// Lets go of all of them: their ids mean nothing to another server.
void jellyfinkeep_forget(void);

typedef struct {
	int saved;		  // tracks that went to the card
	int failed;		  // tracks that did not, to be tried again
	bool unreachable; // the server did not answer for some list
	bool card_full;
	bool stopped;	  // by `go_on`
} jellyfinkeep_result_t;

// Brings the card up to date. Blocks for as long as the downloads take: a
// worker thread's job. `go_on` is asked before every track, and may itself wait
// there for something more urgent.
void jellyfinkeep_run(bool (*go_on)(void), jellyfinkeep_result_t *out);

// One track at a time goes to the card, whether asked for by hand or from here.
void jellyfinkeep_take_turn(void);
void jellyfinkeep_end_turn(void);

#endif
