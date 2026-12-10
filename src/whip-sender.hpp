#pragma once

/* Tallyfox's own WHIP (WebRTC) sender, used for call return feeds.
 *
 * OBS's stock "whip_output" sends its offer without any ICE candidates and never
 * trickles them, so a WHIP receiver that does not trickle back (the VDO.Ninja guest
 * page) can only reach it on the same LAN. This output gathers every candidate first
 * (host, STUN and TURN relay, using the ICE servers the WHIP endpoint advertises) and
 * sends them inside the offer, so the far side can reach it through NATs and firewalls.
 *
 * It drives the libdatachannel and libcurl that OBS itself already ships (through
 * their stable C APIs, resolved at runtime), so nothing extra is bundled. If either
 * library cannot be found, tallyfoxWhipAvailable() is false and OBS's own output is
 * used instead. */

#define TALLYFOX_WHIP_OUTPUT_ID "tallyfox_whip_output"

void registerTallyfoxWhipOutput();
bool tallyfoxWhipAvailable();
