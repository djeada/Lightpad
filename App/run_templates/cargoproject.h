#ifndef CARGOPROJECT_H
#define CARGOPROJECT_H

#include <QJsonObject>
#include <QString>
#include <QStringList>

// The program that Cargo builds from a source file.
struct CargoProgram {
  QString name;
  QString path;             // The executable of a debug build.
  QStringList buildCommand; // Builds just this program.
  QStringList arguments;    // For the program itself.
  QString error;            // Why there is none.
};

namespace CargoProject {

// `metadata` is the output of `cargo metadata --no-deps`. A file that is not
// itself the start of a program, such as a module, belongs to the program of
// its package. `runArguments` are those of `cargo run`: "--bin", "--example",
// "--package" and the feature options are followed, and what comes after them
// is for the program. Options for another kind of build, such as "--release",
// are left out, as a debugger needs a debug build.
CargoProgram programFor(const QString &filePath, const QJsonObject &metadata,
                        const QStringList &runArguments = {});

// Asks Cargo, which takes a moment.
CargoProgram programFor(const QString &filePath, const QString &packageRoot,
                        const QStringList &runArguments = {});

// What GDB needs to show Rust's strings, vectors and maps as such, like the
// rust-gdb script. Empty when `program` is not from a Rust project or there is
// no Rust compiler. The compiler is asked once per directory.
QStringList gdbArguments(const QString &program);

} // namespace CargoProject

#endif // CARGOPROJECT_H
