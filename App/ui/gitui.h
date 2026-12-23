#ifndef GITUI_H
#define GITUI_H

#include "../git/gitrebaseplan.h"
#include <QList>

class GitIntegration;
class QAbstractItemView;
class QBoxLayout;
class QString;
class QWidget;
struct Theme;

namespace GitUi {

void wrapActions(QBoxLayout *row);
void polish(QWidget *surface, const Theme &theme);
void emptyState(QAbstractItemView *view, const QString &message,
                const Theme &theme);

// Fills in the full messages of the commits that stay, which the plan would
// otherwise cut to their subjects, and asks for the ones to reword. False if
// the user gave up.
bool askRebaseMessages(QWidget *parent, const GitIntegration &git,
                       QList<GitRebaseEntry> &entries);
} // namespace GitUi

#endif
