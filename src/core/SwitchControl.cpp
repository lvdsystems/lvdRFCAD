#include "core/SwitchControl.h"

#include "core/Connectivity.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace lvd {

namespace {

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QString throwName(int number)
{
    return QStringLiteral("t%1").arg(number);
}

// "t2" or "2" to 2; 0 when it is neither.
int throwNumberOf(const QString &text)
{
    static const QRegularExpression pattern(QStringLiteral("^[tT]?([0-9]+)$"));
    const auto match = pattern.match(text.trimmed());
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

} // namespace

int switchThrows(const ComponentDefinition &definition)
{
    const ParameterDefinition *state = definition.parameter(QStringLiteral("state"));
    if (!state || state->choices.size() < 2)
        return 0;
    for (qsizetype k = 0; k < state->choices.size(); ++k) {
        const QString name = throwName(int(k) + 1);
        if (state->choices.at(k) != name || !definition.pins.contains(name))
            return 0;
    }
    return int(state->choices.size());
}

bool sameControlValue(double a, double b)
{
    return std::abs(a - b) <= 1e-9 * std::max({1.0, std::abs(a), std::abs(b)});
}

QString formatControlValue(double value)
{
    return QString::number(value, 'g', 12);
}

QList<SwitchMapEntry> parseSwitchMap(const QString &text, int throws, QString *error)
{
    QList<SwitchMapEntry> entries;
    static const QRegularExpression separator(QStringLiteral("[,;]"));
    for (const QString &part : text.split(separator, Qt::SkipEmptyParts)) {
        if (part.trimmed().isEmpty())
            continue;
        const qsizetype colon = part.lastIndexOf(QLatin1Char(':'));
        const auto value = colon > 0 ? parseNumber(part.left(colon)) : std::nullopt;
        const int number = colon > 0 ? throwNumberOf(part.mid(colon + 1)) : 0;
        if (!value) {
            setError(error, QStringLiteral("\"%1\" is not \"value:throw\", such as \"2:t1\"").arg(part.trimmed()));
            return {};
        }
        if (number < 1 || number > throws) {
            setError(error, QStringLiteral("\"%1\": the throw must be t1 to t%2").arg(part.trimmed()).arg(throws));
            return {};
        }
        for (const SwitchMapEntry &entry : std::as_const(entries)) {
            if (sameControlValue(entry.value, *value)) {
                setError(error, QStringLiteral("the value %1 is listed twice").arg(formatControlValue(*value)));
                return {};
            }
        }
        entries.append(SwitchMapEntry{*value, number});
    }
    return entries;
}

QString formatSwitchMap(const QList<SwitchMapEntry> &entries)
{
    QStringList parts;
    for (const SwitchMapEntry &entry : entries)
        parts.append(formatControlValue(entry.value) + QLatin1Char(':') + throwName(entry.throwNumber));
    return parts.join(QStringLiteral(", "));
}

SwitchPosition switchPosition(int throws, const QString &state, const QString &control,
                              std::optional<double> controlValue, const QString &map)
{
    SwitchPosition position;
    if (control.trimmed().isEmpty()) {
        const int number = throwNumberOf(state);
        if (number >= 1 && number <= throws)
            position.throwNumber = number;
        return position;
    }
    position.controlled = true;
    if (!controlValue) {
        position.error = QStringLiteral("the control \"%1\" has no value").arg(control.trimmed());
        return position;
    }
    QString mapError;
    const QList<SwitchMapEntry> entries = parseSwitchMap(map, throws, &mapError);
    if (!mapError.isEmpty()) {
        position.error = QStringLiteral("switch table: %1").arg(mapError);
        return position;
    }
    if (entries.isEmpty()) {
        // Without a table the value is the throw number.
        const double rounded = std::round(*controlValue);
        if (!sameControlValue(rounded, *controlValue) || rounded < 1 || rounded > throws) {
            position.error = QStringLiteral("%1 = %2 is not a throw of this switch (1 to %3)")
                                 .arg(control.trimmed(), formatControlValue(*controlValue))
                                 .arg(throws);
            return position;
        }
        position.throwNumber = int(rounded);
        return position;
    }
    for (const SwitchMapEntry &entry : entries) {
        if (sameControlValue(entry.value, *controlValue)) {
            position.throwNumber = entry.throwNumber;
            return position;
        }
    }
    position.error = QStringLiteral("%1 = %2 is not in the switch table (%3)")
                         .arg(control.trimmed(), formatControlValue(*controlValue), formatSwitchMap(entries));
    return position;
}

SwitchPosition switchPosition(int throws, const QMap<QString, QString> &texts, const QMap<QString, double> &values)
{
    const QString control = texts.value(QStringLiteral("control"));
    if (control.trimmed().isEmpty()) {
        // Definitions from before the table: `select`, 0 meaning "use state".
        const auto select = values.constFind(QStringLiteral("select"));
        if (select != values.cend() && std::lround(*select) != 0)
            return switchPosition(throws, QString(), QStringLiteral("select"), *select, QString());
        return switchPosition(throws, texts.value(QStringLiteral("state")), QString(), std::nullopt, QString());
    }
    const auto value = values.constFind(QStringLiteral("control"));
    return switchPosition(throws, texts.value(QStringLiteral("state")), control,
                          value == values.cend() ? std::nullopt : std::optional<double>(*value),
                          texts.value(QStringLiteral("map")));
}

SwitchPosition switchPosition(const PlacedComponent &component, const ComponentDefinition &definition,
                              const Expression::Lookup &variables)
{
    QMap<QString, QString> texts;
    QMap<QString, double> values;
    for (const char *name : {"state", "control", "map", "select"}) {
        const QString key = QLatin1String(name);
        if (definition.parameter(key))
            texts.insert(key, parameterText(component, definition, key));
        else if (component.parameters.contains(key)) // a definition cached before the table existed
            texts.insert(key, component.parameters.value(key));
    }
    for (const char *name : {"control", "select"}) {
        const QString key = QLatin1String(name);
        const QString text = texts.value(key).trimmed();
        if (text.isEmpty())
            continue;
        if (const auto value = Expression::parse(text).evaluate(variables))
            values.insert(key, *value);
    }
    return switchPosition(switchThrows(definition), texts, values);
}

Expression::Lookup sheetVariables(const Schematic &schematic)
{
    QList<QPair<QString, QString>> definitions;
    for (const Variable &variable : schematic.variables())
        definitions.append({variable.name, variable.value});
    const QHash<QString, double> values = evaluateVariables(definitions).values;
    return [values](const QString &name) -> std::optional<double> {
        const auto it = values.constFind(name);
        return it == values.cend() ? std::nullopt : std::optional<double>(*it);
    };
}

QList<double> controlValues(const Schematic &schematic, const DefinitionLookup &definitionOf, const QString &variable)
{
    QList<double> values;
    const auto add = [&values](double value) {
        for (double existing : std::as_const(values)) {
            if (sameControlValue(existing, value))
                return;
        }
        values.append(value);
    };
    for (const PlacedComponent &component : schematic.components()) {
        const DefinitionPtr definition = definitionOf(component.definition);
        const int throws = definition ? switchThrows(*definition) : 0;
        if (throws == 0 || parameterText(component, *definition, QStringLiteral("control")).trimmed() != variable)
            continue;
        const QList<SwitchMapEntry> entries =
            parseSwitchMap(parameterText(component, *definition, QStringLiteral("map")), throws);
        for (const SwitchMapEntry &entry : entries)
            add(entry.value);
        if (entries.isEmpty()) {
            for (int k = 1; k <= throws; ++k)
                add(k);
        }
    }
    std::sort(values.begin(), values.end());
    return values;
}

bool setVariableValue(Schematic &schematic, const QString &name, double value, QString *error)
{
    if (!isValidVariableName(name)) {
        setError(error, QStringLiteral("\"%1\" is not a variable name").arg(name));
        return false;
    }
    QList<Variable> variables = schematic.variables();
    const QString text = formatControlValue(value);
    bool found = false;
    for (Variable &variable : variables) {
        if (variable.name != name)
            continue;
        if (variable.value == text)
            return true;
        variable.value = text;
        found = true;
        break;
    }
    if (!found)
        variables.append(Variable{name, text});
    Schematic::Edit edit(&schematic, QStringLiteral("Set %1 = %2").arg(name, text));
    schematic.setVariables(variables);
    return true;
}

bool selectSwitchThrow(Schematic &schematic, const DefinitionLookup &definitionOf, const QString &componentId,
                       int throwNumber, QString *error)
{
    const PlacedComponent *component = schematic.component(componentId);
    const DefinitionPtr definition = component ? definitionOf(component->definition) : nullptr;
    const int throws = definition ? switchThrows(*definition) : 0;
    if (throws == 0) {
        setError(error, QStringLiteral("not a switch"));
        return false;
    }
    const QString reference = component->reference;
    if (throwNumber < 1 || throwNumber > throws) {
        setError(error, QStringLiteral("%1 has the throws t1 to t%2").arg(reference).arg(throws));
        return false;
    }
    const QString control = parameterText(*component, *definition, QStringLiteral("control")).trimmed();
    if (control.isEmpty()) {
        const QString state = throwName(throwNumber);
        if (parameterText(*component, *definition, QStringLiteral("state")) == state)
            return true;
        Schematic::Edit edit(&schematic, QStringLiteral("Set %1 to %2").arg(reference, state));
        if (definition->parameter(QStringLiteral("state"))->defaultValue == state)
            return schematic.resetParameter(componentId, QStringLiteral("state"));
        return schematic.setParameter(componentId, QStringLiteral("state"), state);
    }
    if (!isValidVariableName(control)) {
        setError(error, QStringLiteral("%1 is controlled by the expression \"%2\": change its variables instead")
                            .arg(reference, control));
        return false;
    }
    QString mapError;
    const QList<SwitchMapEntry> entries =
        parseSwitchMap(parameterText(*component, *definition, QStringLiteral("map")), throws, &mapError);
    if (!mapError.isEmpty()) {
        setError(error, QStringLiteral("%1: switch table: %2").arg(reference, mapError));
        return false;
    }
    if (entries.isEmpty())
        return setVariableValue(schematic, control, throwNumber, error);
    for (const SwitchMapEntry &entry : entries) {
        if (entry.throwNumber == throwNumber)
            return setVariableValue(schematic, control, entry.value, error);
    }
    setError(error,
             QStringLiteral("%1: no value of %2 selects t%3 in the switch table").arg(reference, control).arg(throwNumber));
    return false;
}

bool stepVariable(Schematic &schematic, const DefinitionLookup &definitionOf, const QString &variable, int direction,
                  QString *error)
{
    if (!isValidVariableName(variable)) {
        setError(error, QStringLiteral("set the variable of this control first"));
        return false;
    }
    const std::optional<double> current = sheetVariables(schematic)(variable);
    const QList<double> values = controlValues(schematic, definitionOf, variable);
    if (values.isEmpty())
        return setVariableValue(schematic, variable, current.value_or(0.0) + (direction > 0 ? 1.0 : -1.0), error);
    if (!current)
        return setVariableValue(schematic, variable, direction > 0 ? values.first() : values.last(), error);
    if (direction > 0) {
        for (double value : values) {
            if (value > *current && !sameControlValue(value, *current))
                return setVariableValue(schematic, variable, value, error);
        }
        return setVariableValue(schematic, variable, values.first(), error);
    }
    for (auto it = values.crbegin(); it != values.crend(); ++it) {
        if (*it < *current && !sameControlValue(*it, *current))
            return setVariableValue(schematic, variable, *it, error);
    }
    return setVariableValue(schematic, variable, values.last(), error);
}

} // namespace lvd
