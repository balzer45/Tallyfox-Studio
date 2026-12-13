/*
 * Tallyfox Studio - function registry
 *
 * Every action in Tallyfox (buttons, shortcuts, triggers, HTTP/TCP API,
 * OBS scripts) is a named "function" with vMix-compatible names and
 * parameters (Input, Value, Duration, SelectedName, SelectedIndex), so
 * existing control surfaces (Companion, Stream Deck, etc.) work unchanged.
 */
#pragma once

#include <QString>
#include <QStringList>
#include <QHash>
#include <QVector>
#include <functional>

struct FunctionCall {
	QString name;
	QString input;
	QString value;
	QString duration;
	QString selectedName;
	QString selectedIndex;
	QHash<QString, QString> extra; /* any other query parameters */
};

struct FunctionResult {
	bool ok = true;
	QString message;
	static FunctionResult success(const QString &m = QStringLiteral("Function completed successfully."))
	{
		return {true, m};
	}
	static FunctionResult fail(const QString &m) { return {false, m}; }
};

enum class CallOrigin {
	Local,  /* UI, shortcuts, triggers, OBS hotkeys */
	Remote, /* HTTP / TCP API */
};

struct FunctionInfo {
	QString name;
	QString category;
	QString description;
	bool usesInput = false;
	QString valueHint;  /* empty = no value */
	bool localOnly = false; /* refused from the network API unless enabled */
	std::function<FunctionResult(const FunctionCall &)> run;
};

class FunctionRegistry {
public:
	static FunctionRegistry &instance();

	FunctionResult execute(const FunctionCall &call, CallOrigin origin = CallOrigin::Local);
	FunctionResult execute(const QString &name, const QString &input = QString(),
			       const QString &value = QString(), const QString &duration = QString());

	const FunctionInfo *find(const QString &name) const;
	QStringList names() const;
	QStringList categories() const;
	QVector<const FunctionInfo *> inCategory(const QString &cat) const;

	/* Where a function sits in the pickers and references: a section ("Audio") and a
	 * group within it ("Headphones & solo"). Finer than `category`, which stays as is
	 * for compatibility. */
	struct Place {
		QString section;
		QString group;
	};
	static Place placeOf(const FunctionInfo &f);
	static QStringList sections(); /* in display order */
	/* every function in display order: by section, then group (first seen), then as registered */
	QVector<const FunctionInfo *> ordered() const;

	bool allowRemoteLocalOnly = false; /* user setting */

private:
	FunctionRegistry();
	void add(const QString &name, const QString &cat, const QString &desc, bool usesInput,
		 const QString &valueHint, std::function<FunctionResult(const FunctionCall &)> fn,
		 bool localOnly = false);
	void registerAll();

	QVector<FunctionInfo> m_functions;
	QHash<QString, int> m_index; /* lower-case name -> index */
};

#define FUNCTIONS (FunctionRegistry::instance())
