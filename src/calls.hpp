/*
 * OpenMix Studio - remote guests ("calls"), in the spirit of vMix Call
 *
 * A call is a browser input that shows one guest's camera and microphone through
 * VDO.Ninja (WebRTC, peer to peer). The guest opens an invite link in any browser,
 * no install. A return feed (programme picture plus a mix-minus audio bus, so the
 * guest never hears themselves) goes back over WHIP (OBS 30+) as an OpenMix output.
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
	QString returnOutput; /* OpenMix output id carrying the return feed */
	QString guestName;
};

bool isCall(const Input *in);
Info info(const Input *in);

/* random id that is hard to guess */
QString newToken(int length = 12);

QString hostViewUrl(const Info &c);
QString guestInviteUrl(const Info &c);
QString returnViewUrl(const Info &c);

/* settings for a new call's browser source (url, size, audio rerouted to OBS) */
void applySourceSettings(obs_data_t *s, const Info &c);

/* create the return-feed output for the call input; returns the output id.
 * feed = OpenMix output feed ("program", "clean", "input:<key>"...), bus = 0 Master, 1-5 A-E */
QString createReturnFeed(const QString &inputKey, const QString &feed, int bus, bool start);

/* add every other input to the bus and keep the guest off it, so the bus is a mix-minus */
void buildMixMinus(const QString &inputKey, int bus);

/* the guest's link changed (new id / password): reload the browser */
void reconnect(const QString &inputKey);
void hangUp(const QString &inputKey); /* stop the return feed and blank the browser */

} // namespace Calls
