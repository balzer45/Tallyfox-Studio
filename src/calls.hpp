/*
 * Tallyfox Studio - remote guests ("calls")
 *
 * A call is a browser input that shows one guest's camera and microphone through
 * VDO.Ninja (WebRTC, peer to peer). The guest opens ONE invite link in any
 * browser, no install: that page sends their camera and microphone and, in the same
 * tab, plays the return feed (programme picture plus a mix-minus audio bus, so the
 * guest never hears themselves) that Tallyfox sends over WHIP (OBS 30+) as an output.
 *
 * VDO.Ninja's WHIP relay only accepts OBS's connection while the guest's page is open
 * and waiting, so a return feed is "armed": while armed and not connected, it is
 * retried every few seconds (guest not there yet, guest reloaded, network drop).
 *
 * Everything about the call lives in the browser source's own settings
 * ("openmix_call_*"), so calls survive save / load and duplicate with the input.
 */
#pragma once

#include <QString>

#include <obs.h>

struct Input;

namespace Calls {

struct Info {
	QString id;           /* VDO.Ninja stream id of the guest */
	QString password;     /* shared by guest and host links ("" = none) */
	QString returnToken;  /* WHIP bearer token of the return feed ("" = none) */
	QString returnOutput; /* Tallyfox output id carrying the return feed */
	QString guestName;
	/* "" = a call (guest with a return feed); "phone" = a phone used as a wireless camera:
	 * no return feed, the phone's back camera at full quality */
	QString kind;
	bool frontCamera = false; /* phone: the selfie camera instead of the back one */
	int quality = 0;          /* phone: 0 = 1080p, 1 = 720p */
};

bool isCall(const Input *in);  /* calls and phone cameras */
bool isPhone(const Input *in); /* a phone camera */
Info info(const Input *in);

/* random id that is hard to guess */
QString newToken(int length = 12);

QString hostViewUrl(const Info &c);
/* the one link for the guest: camera out + return feed in, same tab */
QString guestInviteUrl(const Info &c);
/* return feed on its own (e.g. a second screen for the guest, or a producer) */
QString returnViewUrl(const Info &c);
/* where OBS publishes the return feed */
QString returnPublishUrl(const Info &c);

/* settings for a new call's browser source (url, size, audio rerouted to OBS) */
void applySourceSettings(obs_data_t *s, const Info &c);

/* create the return-feed output for the call input; returns the output id.
 * feed = Tallyfox output feed ("program", "clean", "input:<key>"...), bus = 0 Master, 1-5 A-E */
QString createReturnFeed(const QString &inputKey, const QString &feed, int bus, bool start, bool mixMinus = true);

/* add every other input to the bus and keep the guest off it, so the bus is a mix-minus */
void buildMixMinus(const QString &inputKey, int bus);

/* the guest's link changed (new id / password): reload the browser */
void reconnect(const QString &inputKey);
void hangUp(const QString &inputKey); /* stop the return feed and blank the browser */

/* return feed: armed = keep it connected (retry until the guest's page answers) */
void setReturnArmed(const QString &inputKey, bool armed);
bool isReturnArmed(const QString &inputKey);
/* "Connected", "Waiting for the guest to open the link...", "Off"... */
QString returnStatus(const QString &inputKey);
/* every call has a return token from the start, so the invite link already carries
 * the return feed and does not change when the feed is turned on later */
void ensureReturnToken(Input *in);

void startWatchdog();
void stopWatchdog();

} // namespace Calls
