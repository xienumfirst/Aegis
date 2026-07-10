#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace backup::gui {

QString selectExistingDirectory(QWidget *parent,
                                const QString &title,
                                const QString &initialPath = {});

QString selectExistingFile(QWidget *parent,
                           const QString &title,
                           const QStringList &nameFilters,
                           const QString &initialPath = {});

} // namespace backup::gui
