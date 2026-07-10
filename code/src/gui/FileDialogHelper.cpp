#include "gui/FileDialogHelper.h"

#include <QFileDialog>
#include <QWidget>

namespace backup::gui {
namespace {

constexpr int kDialogWidth = 720;
constexpr int kDialogHeight = 500;

QWidget *dialogParent(QWidget *parent)
{
    return parent == nullptr ? nullptr : parent->window();
}

void configureQtDialog(QFileDialog *dialog)
{
    dialog->setOption(QFileDialog::DontUseNativeDialog, true);
    dialog->setOption(QFileDialog::DontResolveSymlinks, true);
    dialog->resize(kDialogWidth, kDialogHeight);
}

QString selectedPath(QFileDialog *dialog)
{
    if (dialog->exec() != QDialog::Accepted || dialog->selectedFiles().isEmpty()) {
        return {};
    }
    return dialog->selectedFiles().constFirst();
}

} // namespace

QString selectExistingDirectory(QWidget *parent,
                                const QString &title,
                                const QString &initialPath)
{
    QFileDialog dialog(dialogParent(parent), title, initialPath);
    configureQtDialog(&dialog);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    return selectedPath(&dialog);
}

QString selectExistingFile(QWidget *parent,
                           const QString &title,
                           const QStringList &nameFilters,
                           const QString &initialPath)
{
    QFileDialog dialog(dialogParent(parent), title, initialPath);
    configureQtDialog(&dialog);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters(nameFilters);
    return selectedPath(&dialog);
}

} // namespace backup::gui
