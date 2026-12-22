#include "aiworkspace.h"

#include "../core/io/fileopenguard.h"
#include "aipatch.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace {
QString tr(const char *text) {
  return QCoreApplication::translate("AiWorkspace", text);
}
} // namespace

AiDocument AiWorkspace::document(const QString &path) const {
  AiDocument document;
  document.path = path;
  const QFileInfo info(path);
  document.exists = info.exists();
  if (!document.exists)
    return document;
  if (!info.isFile()) {
    document.error = tr("%1 is not a regular file.").arg(info.fileName());
    return document;
  }
  if (info.size() > MaxFileBytes) {
    document.error = tr("%1 is too large.").arg(info.fileName());
    return document;
  }
  const auto contents = FileOpenGuard::readFileCapped(path);
  if (!contents) {
    document.error = tr("%1 cannot be read.").arg(info.fileName());
    return document;
  }
  if (FileOpenGuard::looksBinary(
          contents->bytes.left(FileOpenGuard::BinarySampleBytes))) {
    document.error = tr("%1 is not a text file.").arg(info.fileName());
    return document;
  }
  document.text = FileOpenGuard::decodeText(contents->bytes);
  document.revision = AiPatch::revision(document.text);
  return document;
}

bool AiWorkspace::isAt(const AiDocument &document, const QByteArray &expected,
                       QString *error) {
  QString message;
  const QString name = QFileInfo(document.path).fileName();
  if (!document.ok())
    message = document.error;
  else if (expected.isEmpty() && document.exists)
    message = tr("%1 already exists.").arg(name);
  else if (!expected.isEmpty() && !document.exists)
    message = tr("%1 no longer exists.").arg(name);
  else if (!expected.isEmpty() && document.revision != expected)
    message = tr("%1 has changed since the edit was prepared.").arg(name);
  if (error)
    *error = message;
  return message.isEmpty();
}

bool AiWorkspace::write(const QString &path, const QString &text,
                        const QByteArray &expected, QString *error) {
  const AiDocument current = AiWorkspace::document(path);
  if (!isAt(current, expected, error))
    return false;
  FileOpenGuard::TextFormat format;
  if (current.exists) {
    const auto contents = FileOpenGuard::readFileCapped(path);
    if (contents)
      FileOpenGuard::decodeText(contents->bytes, &format);
  } else if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
    if (error)
      *error = tr("Cannot create the folder for %1.")
                   .arg(QFileInfo(path).fileName());
    return false;
  }
  return FileOpenGuard::writeFileAtomically(
      path, FileOpenGuard::encodeText(text, &format), error);
}

bool AiWorkspace::remove(const QString &path, const QByteArray &expected,
                         QString *error) {
  if (!isAt(AiWorkspace::document(path), expected, error))
    return false;
  QFile file(path);
  if (file.remove())
    return true;
  if (error)
    *error = file.errorString();
  return false;
}

QString AiWorkspace::languageOf(const QString &path) const {
  return QFileInfo(path).suffix().toLower();
}
