/*
 * Tallyfox Studio - Mix inputs: extra program mixes, each with its own Preview, Program and transitions
 *
 * A Mix input shows its own Program. Put it on an output (or NDI, recording, a multiview box) to
 * send a second show, or use it inside the main mix like any input. vMix-style functions take
 * Mix=1 for the first extra mix (Mix 2), Mix=2 for the next, and so on.
 */
#pragma once

#include <QObject>
#include <QString>
#include <obs.h>

struct FunctionCall;
struct FunctionResult;
struct Input;

#define TALLYFOX_MIX_SOURCE_ID "tallyfox_mix"

class Mixes : public QObject {
	Q_OBJECT
public:
	static Mixes *instance();
	static void destroyInstance();
	static void registerSource();

	static bool isMix(obs_source_t *src);
	static int number(obs_source_t *src); /* 2, 3... */
	Input *byNumber(int n);               /* the Mix input with that number */
	int nextFreeNumber();

	QString previewKey(obs_source_t *mix);
	QString programKey(obs_source_t *mix);
	/* false when the input already shows this mix (it would loop) */
	bool setPreview(obs_source_t *mix, const QString &inputKey);
	bool cutDirect(obs_source_t *mix, const QString &inputKey);
	void cut(obs_source_t *mix);
	/* type is an OBS transition id such as fade_transition; ms its duration */
	void transition(obs_source_t *mix, const QString &type, int ms);

	/* Function with Mix=N (N >= 1): handled here when it's a mix function; false otherwise */
	bool handle(const FunctionCall &c, int mixParam, FunctionResult &out);

	void resolveAll(); /* after loading: show each mix's Program once its inputs exist */

signals:
	void mixChanged(); /* a mix's Preview or Program changed */

private:
	Mixes();
};

#define MIXES Mixes::instance()
