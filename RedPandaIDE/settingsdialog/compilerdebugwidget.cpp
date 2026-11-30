
#include "../settings.h"
#include "compilerdebugwidget.h"
#include "ui_compilerdebugwidget.h"

#include <QFileDialog>

compilerdebugwidget::compilerdebugwidget(const QString& name, const QString& group, QWidget* parent)
    : SettingsWidget(name, group, parent)
    , ui(new Ui::compilerdebugwidget)
{
    ui->setupUi(this);
}

compilerdebugwidget::~compilerdebugwidget()
{
    delete ui;
}

void compilerdebugwidget::doLoad() {
    ui->debugMode->setChecked(pSettings->compiler().getDebugMode());
    ui->toolingPath->setText(pSettings->compiler().getToolingPath());
}
void compilerdebugwidget::doSave() {
    pSettings->compiler().setDebugMode(ui->debugMode->isChecked());
    pSettings->compiler().setToolingPath(ui->toolingPath->text().trimmed());

    pSettings->compiler().save();
}

void compilerdebugwidget::on_debugMode_stateChanged(int arg1)
{

}

void compilerdebugwidget::on_btnBrowse_clicked()
{
    const QString dir = QFileDialog::getExistingDirectory(
                this,
                tr("Select PascalABC.NET tooling folder"),
                ui->toolingPath->text().trimmed());
    if (!dir.isEmpty())
        ui->toolingPath->setText(dir);
}
