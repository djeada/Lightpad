#ifndef LATEXSYNCTEX_H
#define LATEXSYNCTEX_H

#include <QPointF>
#include <QString>
#include <functional>

class QObject;

namespace LatexSyncTex {

// Pages and lines start at one. Points are relative to the page's top left.
void view(QObject *context, const QString &rootFolder, const QString &pdf,
          const QString &source, int line,
          std::function<void(int page, QPointF point, QString error)> done);
void edit(QObject *context, const QString &rootFolder, const QString &pdf,
          int page, QPointF point,
          std::function<void(QString source, int line, QString error)> done);

} // namespace LatexSyncTex

#endif
