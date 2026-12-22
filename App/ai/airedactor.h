#ifndef AIREDACTOR_H
#define AIREDACTOR_H

#include <QString>

// Replaces text that looks like a credential before it is given to a model
// or written to a log. A safety net behind the path rules, not a guarantee.
namespace AiRedactor {

inline const QString Marker = QStringLiteral("[REDACTED]");

QString redact(const QString &text, int *count = nullptr);

// Names such as "password", "api_key" or "authToken".
bool isSensitiveName(const QString &name);

// Drops terminal escape sequences and control characters other than tabs
// and newlines.
QString stripControls(const QString &text);

} // namespace AiRedactor

#endif
