#include "ExportDialog.h"
#include "ui_ExportDialog.h"

#include "export/ExportTemplateLoader.h"
#include "export/MediaExport.h"
#include "globals/Manager.h"
#include "log/Log.h"

#include <QFileDialog>
#include <QMessageBox>

static const QString KEY_EXPORT_DIR = "ExportDialog/ExportDir";
const QString ExportDialog::KEY_VIDEOS_URL = "ExportDialog/VideosURL";

ExportDialog::ExportDialog(QWidget* parent) : QDialog(parent), ui(new Ui::ExportDialog)
{
    ui->setupUi(this);
#ifdef Q_OS_MACOS
    setWindowFlags((windowFlags() & ~Qt::WindowType_Mask) | Qt::Sheet);
#else
    setWindowFlags((windowFlags() & ~Qt::WindowType_Mask) | Qt::Dialog);
#endif

    auto *settings = Settings::instance()->settings();
    ui->videosURL->setText(settings->value(KEY_VIDEOS_URL, "").toString());
    ui->exportDir->setText(settings->value(KEY_EXPORT_DIR, "").toString());
}

ExportDialog::~ExportDialog()
{
    delete ui;
}

int ExportDialog::exec()
{
    resetProgress();

    QVector<ExportTemplate*> templates = Manager::instance()->exportTemplateLoader()->installedTemplates();
    ui->btnExport->setEnabled(!templates.isEmpty() && 
        !ui->exportDir->text().isEmpty() && QDir(ui->exportDir->text()).exists());

    if (templates.isEmpty()) {
        ui->message->setErrorMessage(tr("You need to install at least one theme."));
    }

    // fill combo box with templates
    ui->comboTheme->clear();
    for (const ExportTemplate* exportTemplate : templates) {
        ui->comboTheme->addItem(exportTemplate->name(), exportTemplate->identifier());
    }

    // current theme: first entry
    onThemeChanged();
    adjustSize();

    return QDialog::exec();
}

void ExportDialog::saveSettings() const
{
    auto *settings = Settings::instance()->settings();
    settings->setValue(KEY_VIDEOS_URL, ui->videosURL->text());
    settings->setValue(KEY_EXPORT_DIR, ui->exportDir->text());
    settings->sync();
}

void ExportDialog::onBtnExport()
{
    resetProgress();
    saveSettings();

    auto videosUrl = Settings::instance()->settings()->value(KEY_VIDEOS_URL, "").toString();
    if (!videosUrl.isEmpty()) {
        
        QUrl url(videosUrl, QUrl::StrictMode);
        if (!url.isValid()
            || url.isRelative()
            || (url.scheme() != "http" && url.scheme() != "https")
            || url.host().isEmpty()) {

            ui->message->setErrorMessage(tr("Invalid URL for videos."));
            return;
        }
    }

    auto sections = sectionsToExport();
    if (sections.isEmpty()) {
        ui->message->setErrorMessage(tr("You need to select at least one media type to export."));
        return;
    }

    ExportTemplate* exportTemplate = Manager::instance()->exportTemplateLoader()->getTemplateByIdentifier(themeName());
    if (exportTemplate == nullptr) {
        warnAboutInvalidTheme();
        return;
    }

    QString location = ui->exportDir->text();
    QDir dir(location);
    QString subDir =
        QStringLiteral("MediaElch Export %1").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd hh-mm-ss"));
    if (!dir.mkdir(subDir)) {
        ui->message->setErrorMessage(tr("Could not create export directory."));
        return;
    }

    mediaelch::MediaExport exporter(m_canceled);
    connect(&exporter, &mediaelch::MediaExport::sigItemExported, this, [&]() { //
        ui->progressBar->setValue(++m_itemsExported);
    });

    ui->btnExport->setEnabled(false);
    ui->progressBar->setRange(0, libraryItemCount(sections));

    exporter.doExport(*exportTemplate, location + "/" + subDir, sections);

    ui->progressBar->setValue(ui->progressBar->maximum());

    if (m_canceled) {
        ui->message->setErrorMessage(tr("Export canceled."));
        qCInfo(generic) << "[Export] Cancelled";
    } else {
        ui->message->setSuccessMessage(tr("Export completed."));
        qCInfo(generic) << "[Export] Finished successfully";
    }
    ui->btnExport->setEnabled(true);
}

void ExportDialog::onBtnClose()
{
    saveSettings();

    m_canceled = true;
    QDialog::reject();
}

void ExportDialog::onSelectDir()
{
    QString location = QFileDialog::getExistingDirectory(this, tr("Export directory"), ui->exportDir->text());
    if (!location.isEmpty()) {
        ui->exportDir->setText(location);
    }
}

void ExportDialog::onExportDirChanged()
{
    ui->btnExport->setEnabled(!ui->exportDir->text().isEmpty() && 
        QDir(ui->exportDir->text()).exists());
}

void ExportDialog::onThemeChanged()
{
    resetProgress();

    ExportTemplate* exportTemplate = Manager::instance()->exportTemplateLoader()->getTemplateByIdentifier(themeName());
    if (exportTemplate == nullptr) {
        warnAboutInvalidTheme();
        return;
    }

    const auto sections = exportTemplate->exportSections();
    auto initBox = [&sections](QCheckBox* box, ExportTemplate::ExportSection type) {
        const bool isAvailable = sections.contains(type);
        box->setEnabled(isAvailable);
        if (!isAvailable) {
            box->setChecked(false);
        }
    };

    initBox(ui->chkConcerts, ExportTemplate::ExportSection::Concerts);
    initBox(ui->chkMovies, ExportTemplate::ExportSection::Movies);
    initBox(ui->chkTvShows, ExportTemplate::ExportSection::TvShows);
}

void ExportDialog::resetProgress()
{
    m_itemsExported = 0;
    ui->message->clear();
    m_canceled = false;
    ui->progressBar->setValue(0);
}

void ExportDialog::warnAboutInvalidTheme()
{
    qCCritical(generic) << "[ExportDialog] Internal Error: Couldn't find selected theme:" << themeName();
    ui->message->setErrorMessage(tr("Selected theme not found! Try to restart MediaElch."));
}

QString ExportDialog::themeName() const
{
    int index = ui->comboTheme->currentIndex();
    if (index < 0 || index >= ui->comboTheme->count()) {
        return "";
    }
    return ui->comboTheme->itemData(index).toString();
}

QVector<ExportTemplate::ExportSection> ExportDialog::sectionsToExport() const
{
    QVector<ExportTemplate::ExportSection> sections;
    if (ui->chkConcerts->isEnabled() && ui->chkConcerts->isChecked()) {
        sections << ExportTemplate::ExportSection::Concerts;
    }
    if (ui->chkMovies->isEnabled() && ui->chkMovies->isChecked()) {
        sections << ExportTemplate::ExportSection::Movies;
    }
    if (ui->chkTvShows->isEnabled() && ui->chkTvShows->isChecked()) {
        sections << ExportTemplate::ExportSection::TvShows;
    }
    return sections;
}

int ExportDialog::libraryItemCount(const QVector<ExportTemplate::ExportSection>& sections) const
{
    elch_ssize_t itemsToExport = 0;
    if (sections.contains(ExportTemplate::ExportSection::Concerts)) {
        itemsToExport += Manager::instance()->concertModel()->concerts().count();
    }
    if (sections.contains(ExportTemplate::ExportSection::Movies)) {
        itemsToExport += Manager::instance()->movieModel()->movies().count();
    }
    if (sections.contains(ExportTemplate::ExportSection::TvShows)) {
        for (TvShow* show : Manager::instance()->tvShowModel()->tvShows()) {
            ++itemsToExport;
            itemsToExport += show->episodeCount();
        }
    }
    return qsizetype_to_int(itemsToExport);
}
