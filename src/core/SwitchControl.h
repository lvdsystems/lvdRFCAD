#pragma once

#include "core/Connectivity.h"
#include "core/Expression.h"
#include "core/Schematic.h"

#include <QList>
#include <QMap>
#include <QString>

#include <optional>

namespace lvd {

// Position of a multi-throw switch (docs/libraries.md, "Switch control").
//
// A switch has the parameters `state` (the fixed throw, "t1" ...), `control`
// (text: empty, or the variable or expression that drives the switch) and
// `map` (text: the table "value:throw, ..." from control values to throws,
// for example "1:t1, 2:t2, 3:t2"). With an empty `control` the switch stays
// on `state`. With a `control` and an empty `map` the control value is the
// throw number itself. Schematics made before the table existed used a
// `select` expression (0: use `state`); it is still read as a control
// without a table when the definition has it.

struct SwitchMapEntry {
    double value = 0;
    int throwNumber = 1;

    bool operator==(const SwitchMapEntry &) const = default;
};

struct SwitchPosition {
    int throwNumber = 1;     // the selected throw, 1-based
    bool controlled = false; // driven by `control`, not by `state`
    QString error;           // not empty: the control does not give a throw (throwNumber is then 1)
};

// Number of throws of a switch definition: its `state` choices are t1 to tN
// and it has the pins t1 to tN. 0 for anything else.
int switchThrows(const ComponentDefinition &definition);

// Parses "1:t1, 2:t2" (entries separated by commas or semicolons, throws as
// "t2" or "2"). Returns an empty list with *error set on a syntax error, a
// throw outside 1..throws or a value listed twice. An empty text is an
// empty table without error.
QList<SwitchMapEntry> parseSwitchMap(const QString &text, int throws, QString *error = nullptr);
QString formatSwitchMap(const QList<SwitchMapEntry> &entries);
// A control value as written into a variable or a table: "4", "2.5".
QString formatControlValue(double value);
bool sameControlValue(double a, double b);

// `controlValue` is the evaluated `control`, or nullopt when it has no value.
SwitchPosition switchPosition(int throws, const QString &state, const QString &control,
                              std::optional<double> controlValue, const QString &map);
// From the parameters of a flattened component: texts of every parameter and
// the evaluated numbers ("control" is evaluated by the netlist).
SwitchPosition switchPosition(int throws, const QMap<QString, QString> &texts, const QMap<QString, double> &values);
// Of a placed component, with the variables of its own sheet.
SwitchPosition switchPosition(const PlacedComponent &component, const ComponentDefinition &definition,
                              const Expression::Lookup &variables);

// The sheet's variables, evaluated on their own (no parent sheet).
Expression::Lookup sheetVariables(const Schematic &schematic);

// The values a variable takes in the tables of the switches it controls on
// this sheet, sorted, without duplicates. Switches without a table add their
// throw numbers.
QList<double> controlValues(const Schematic &schematic, const DefinitionLookup &definitionOf, const QString &variable);

// Edits, each one undo step. They return false with *error set when nothing
// was changed.

// Sets a variable to a number; the variable is added when it does not exist.
bool setVariableValue(Schematic &schematic, const QString &name, double value, QString *error = nullptr);
// Puts a switch on a throw: a fixed switch gets the `state`; a controlled
// one sets its control variable to the first table value of that throw, so
// every switch on the same variable follows.
bool selectSwitchThrow(Schematic &schematic, const DefinitionLookup &definitionOf, const QString &componentId,
                       int throwNumber, QString *error = nullptr);
// Moves a variable to the next (direction > 0) or previous value of
// controlValues(), wrapping around; without such values it adds or
// subtracts 1.
bool stepVariable(Schematic &schematic, const DefinitionLookup &definitionOf, const QString &variable, int direction,
                  QString *error = nullptr);

} // namespace lvd
