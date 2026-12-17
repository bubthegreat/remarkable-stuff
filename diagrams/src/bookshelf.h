#pragma once
#include <QString>
#include <QStringList>

// Puts the diagrams into the reader's library, as PDFs in a folder "Diagrams". From there the tablet's own cloud sync
// carries them. One way only: what happens to a PDF in the library never comes back to the diagram.
//
// Only while the reader is stopped, because it does not expect anyone else to write there. tablet/open.sh sees to that.
//
// The library belongs to its owner: a PDF that was moved or renamed there stays where it is and keeps its name, and
// one that was deleted is not made again. Nothing is ever deleted from here.
namespace Bookshelf {
struct Result { int written = 0, unchanged = 0, leftAlone = 0; QStringList failed; };

// Diagrams that changed since the last time; only those with these names, if there are any
Result fill(const QString &diagrams, const QString &library, const QStringList &only = {});

// Which PDF belongs to which diagram is in ".library.json" next to the diagrams. It goes by the name of the file, so:
void renamed(const QString &from, const QString &to);
void forget(const QString &path);
}
