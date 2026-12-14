/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   opentx - https://github.com/opentx/opentx
 *   th9x - http://code.google.com/p/th9x
 *   er9x - http://code.google.com/p/er9x
 *   gruvin9x - http://code.google.com/p/gruvin9x
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <math.h>
#include "logsdialog.h"
#include "appdata.h"
#include "ui_logsdialog.h"
#include "helpers.h"
#if defined _MSC_VER || !defined __GNUC__
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif

LogsDialog::LogsDialog(QWidget *parent) :
  QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint),
  ui(new Ui::LogsDialog),
  tracerMaxAlt(0),
  cursorA(0),
  cursorB(0),
  cursorLine(0)
{

  ui->setupUi(this);
  logTableModel = new LogTableModel(this);
  ui->logTable->setModel(logTableModel);
  loadProgressTimer = new QTimer(this);
  loadProgressTimer->setInterval(50);
  connect(loadProgressTimer, &QTimer::timeout, this, [this]() {
    if (loadResult && loadThread)
      ui->loadProgress->setValue(loadResult->progress.load());
  });
  connect(ui->cancelLoadButton, &QPushButton::clicked, this, &LogsDialog::cancelLoad);
  QTimer *memoryTimer = new QTimer(this);
  connect(memoryTimer, &QTimer::timeout, this, &LogsDialog::updateCurrentMemory);
  memoryTimer->start(1000);
  updateCurrentMemory();
  updateTimingLabel();
  setWindowIcon(CompanionIcon("logs.png"));

  plotLock=false;

  colors.append(Qt::green);
  colors.append(Qt::red);
  colors.append(Qt::magenta);
  colors.append(Qt::cyan);
  colors.append(Qt::blue);
  colors.append(Qt::yellow);
  colors.append(Qt::darkGreen);
  colors.append(Qt::darkRed);
  colors.append(Qt::darkMagenta);
  colors.append(Qt::darkCyan);
  colors.append(Qt::darkBlue);
  colors.append(Qt::darkYellow);
  pen.setWidthF(1.0);

  // create and prepare a plot title layout element
  QCPTextElement *title = new QCPTextElement(ui->customPlot);
  QFont titlefont = font();
  titlefont.setBold(true);
  title->setText(tr("Telemetry logs"));
  title->setFont(titlefont);

  // add it to the main plot layout
  ui->customPlot->plotLayout()->insertRow(0);
  ui->customPlot->plotLayout()->addElement(0, 0, title);
  ui->customPlot->setNoAntialiasingOnDrag(true);
  ui->customPlot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom | QCP::iSelectAxes | QCP::iSelectLegend | QCP::iSelectPlottables);

  axisRect = ui->customPlot->axisRect();

  // configure bottom axis to show time instead of number:
  axisRect->axis(QCPAxis::atBottom)->setLabel(tr("Time (hh:mm:ss.ms)"));
  QSharedPointer<QCPAxisTickerDateTime> timeTicker(new QCPAxisTickerDateTime);
  timeTicker->setDateTimeFormat("hh:mm:ss.zzz");
  axisRect->axis(QCPAxis::atBottom)->setTicker(timeTicker);
  QDateTime now = QDateTime::currentDateTime();
  axisRect->axis(QCPAxis::atBottom)->setRange(QCPAxisTickerDateTime::dateTimeToKey(now.addSecs(-60 * 60 * 2)),
                                              QCPAxisTickerDateTime::dateTimeToKey(now));
  axisRect->axis(QCPAxis::atLeft)->setTickLabels(false);
  axisRect->addAxis(QCPAxis::atLeft);
  axisRect->addAxis(QCPAxis::atRight);
  axisRect->axis(QCPAxis::atLeft, 1)->setVisible(false);
  axisRect->axis(QCPAxis::atRight, 1)->setVisible(false);

  QFont legendFont = font();
  legendFont.setPointSize(10);
  ui->customPlot->legend->setFont(legendFont);
  ui->customPlot->legend->setSelectedFont(legendFont);
  axisRect->insetLayout()->setInsetAlignment(0, Qt::AlignTop | Qt::AlignLeft);

  rightLegend = new QCPLegend;
  axisRect->insetLayout()->addElement(rightLegend, Qt::AlignTop | Qt::AlignRight);
  rightLegend->setLayer("legend");
  rightLegend->setFont(legendFont);
  rightLegend->setSelectedFont(legendFont);
  rightLegend->setVisible(false);

  ui->customPlot->setAutoAddPlottableToLegend(false);

  QString path = g.gePath();
  if (path.isEmpty() || !QFile(path).exists()) {
    ui->mapsButton->hide();
  }

  ui->SaveSession_PB->setEnabled(false);

  // connect slot that ties some axis selections together (especially opposite axes):
  connect(ui->customPlot, &QCustomPlot::selectionChangedByUser, this, &LogsDialog::selectionChanged);
  // connect slots that takes care that when an axis is selected, only that direction can be dragged and zoomed:
  connect(ui->customPlot, &QCustomPlot::mousePress, this, &LogsDialog::mousePress);
  connect(ui->customPlot, &QCustomPlot::mouseWheel, this, &LogsDialog::mouseWheel);

  // make left axes transfer its range to right axes:
  connect(axisRect->axis(QCPAxis::atLeft), static_cast<void(QCPAxis::*)(const QCPRange&)>(&QCPAxis::rangeChanged), this, &LogsDialog::yAxisChangeRanges);
  // connect some interaction slots:
  connect(title, &QCPTextElement::doubleClicked, this, &LogsDialog::titleDoubleClicked);
  connect(ui->customPlot, &QCustomPlot::axisDoubleClick, this, &LogsDialog::axisLabelDoubleClick);
  connect(ui->customPlot, &QCustomPlot::legendDoubleClick, this, &LogsDialog::legendDoubleClick);
  connect(ui->FieldsTW, &QTableWidget::itemSelectionChanged, this, &LogsDialog::plotLogs);
  connect(ui->logTable->selectionModel(), &QItemSelectionModel::selectionChanged, this, &LogsDialog::plotLogs);
  connect(ui->Reset_PB, &QPushButton::clicked, this, [this]() {
    ui->ZoomX_ChkB->setChecked(false);
    ui->ZoomY_ChkB->setChecked(false);
    ui->CommonAxes_ChkB->setChecked(false);
    plotLogs();
  });
  connect(ui->CommonAxes_ChkB, &QPushButton::clicked, this, &LogsDialog::plotLogs);
  connect(ui->SaveSession_PB, &QPushButton::clicked, this, &LogsDialog::saveSession);
  connect(ui->fileOpen_PB, &QPushButton::clicked, this, &LogsDialog::fileOpen);
  connect(ui->mapsButton, &QPushButton::clicked, this, &LogsDialog::mapsButtonClicked);
  connect(ui->sessions_CB, static_cast<void(QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &LogsDialog::sessionsCurrentIndexChanged);
}

LogsDialog::~LogsDialog()
{
  if (loadResult) loadResult->cancelled.store(true);
  if (loadThread) {
    loadThread->requestInterruption();
    loadThread->wait();
    delete loadThread;
    loadThread = nullptr;
  }
  delete ui;
}

void LogsDialog::titleDoubleClicked(QMouseEvent *evt)
{
  // Set the plot title by double clicking on it
  QCPTextElement *title = qobject_cast<QCPTextElement*>(sender());
  if (title) {
    bool ok;
    QString newTitle = QInputDialog::getText(this, tr("Plot Title Change"), tr("New plot title:"), QLineEdit::Normal, title->text(), &ok);
    if (ok) {
      title->setText(newTitle);
      ui->customPlot->replot();
    }
  }
}

void LogsDialog::axisLabelDoubleClick(QCPAxis *axis, QCPAxis::SelectablePart part)
{
  // Set an axis label by double clicking on it
  if (part == QCPAxis::spAxisLabel) {
    // only react when the actual axis label is clicked, not tick label or axis backbone
    bool ok;
    QString newLabel = QInputDialog::getText(this, tr("Axis Label Change"), tr("New axis label:"), QLineEdit::Normal, axis->label(), &ok);
    if (ok) {
      axis->setLabel(newLabel);
      ui->customPlot->replot();
    }
  }
}

void LogsDialog::legendDoubleClick(QCPLegend *legend, QCPAbstractLegendItem *item)
{
  // Rename a graph by double clicking on its legend item
  if (item) {
    // only react if item was clicked (user could have clicked on border padding of legend where there is no item, then item is 0)
    QCPPlottableLegendItem *plItem = qobject_cast<QCPPlottableLegendItem*>(item);
    bool ok;
    QString newName = QInputDialog::getText(this, tr("Graph Name Change"), tr("New graph name:"), QLineEdit::Normal, plItem->plottable()->name(), &ok);
    if (ok) {
      plItem->plottable()->setName(newName);
      ui->customPlot->replot();
    }
  }
}

void LogsDialog::selectionChanged()
{
  /*
   normally, axis base line, axis tick labels and axis labels are selectable separately, but we want
   the user only to be able to select the axis as a whole, so we tie the selected states of the tick labels
   and the axis base line together. However, the axis label shall be selectable individually.

   The selection state of the left and right axes shall be synchronized as well as the state of the
   bottom and top axes.

   Further, we want to synchronize the selection of the graphs with the selection state of the respective
   legend item belonging to that graph. So the user can select a graph by either clicking on the graph itself
   or on its legend item.
  */

  if (plotLock) return;

  // handle bottom axis and tick labels as one selectable object:
  if (axisRect->axis(QCPAxis::atBottom)->selectedParts().testFlag(QCPAxis::spAxis) ||
    axisRect->axis(QCPAxis::atBottom)->selectedParts().testFlag(QCPAxis::spTickLabels))
  {
    axisRect->axis(QCPAxis::atBottom)->setSelectedParts(QCPAxis::spAxis |
      QCPAxis::spTickLabels);
  }
  // make left and right axes be selected synchronously,
  // and handle axis and tick labels as one selectable object:
  if (axisRect->axis(QCPAxis::atLeft)->selectedParts().testFlag(QCPAxis::spAxis) ||
    axisRect->axis(QCPAxis::atLeft)->selectedParts().testFlag(QCPAxis::spTickLabels) ||
    (
      axisRect->axis(QCPAxis::atRight)->visible() &&
      (axisRect->axis(QCPAxis::atRight)->selectedParts().testFlag(QCPAxis::spAxis) ||
      axisRect->axis(QCPAxis::atRight)->selectedParts().testFlag(QCPAxis::spTickLabels))
    ) || (
      axisRect->axis(QCPAxis::atLeft, 1)->visible() &&
      (axisRect->axis(QCPAxis::atLeft, 1)->selectedParts().testFlag(QCPAxis::spAxis) ||
      axisRect->axis(QCPAxis::atLeft, 1)->selectedParts().testFlag(QCPAxis::spTickLabels))
    ) || (
      axisRect->axis(QCPAxis::atRight)->visible() &&
      (axisRect->axis(QCPAxis::atRight, 1)->selectedParts().testFlag(QCPAxis::spAxis) ||
      axisRect->axis(QCPAxis::atRight, 1)->selectedParts().testFlag(QCPAxis::spTickLabels))
    )
  ) {
    axisRect->axis(QCPAxis::atLeft)->setSelectedParts(QCPAxis::spAxis |
      QCPAxis::spTickLabels);
    if (axisRect->axis(QCPAxis::atRight)->visible()) {
      axisRect->axis(QCPAxis::atRight)->setSelectedParts(QCPAxis::spAxis |
        QCPAxis::spTickLabels);
      if (axisRect->axis(QCPAxis::atLeft, 1)->visible()) {
        axisRect->axis(QCPAxis::atLeft, 1)->setSelectedParts(QCPAxis::spAxis |
          QCPAxis::spTickLabels);
        if (axisRect->axis(QCPAxis::atRight, 1)->visible()) {
          axisRect->axis(QCPAxis::atRight, 1)->setSelectedParts(QCPAxis::spAxis |
            QCPAxis::spTickLabels);
        }
      }
    }
  }

  // synchronize selection of graphs with selection of corresponding legend items:
  for (int i=0; i<ui->customPlot->graphCount(); ++i) {
    QCPGraph *graph = ui->customPlot->graph(i);
    QCPPlottableLegendItem *item = ui->customPlot->legend->itemWithPlottable(graph);
    if (item == NULL) item = rightLegend->itemWithPlottable(graph);
    if (item->selected() || graph->selected()) {
      item->setSelected(true);
      graph->setSelection(QCPDataSelection(graph->data()->dataRange()));
    }
  }
}

QVector<int> LogsDialog::filterGePoints()
{
  QVector<int> result;
  if (logData.headers.isEmpty()) return result;
  const int gpscol = logData.headers.indexOf("GPS");
  if (gpscol < 0) {
    QMessageBox::critical(this, tr("Error: no GPS data found"),
      tr("The column containing GPS coordinates must be named \"GPS\".\n\nThe columns for altitude \"GAlt\" and for speed \"GSpd\" are optional"));
    return result;
  }
  result.append(0);
  const QItemSelectionModel *selection = ui->logTable->selectionModel();
  const bool rangeSelected = selection->hasSelection();
  GpsGlitchFilter glitchFilter;
  GpsLatLonFilter latLonFilter;
  for (int i = 1; i < logData.count(); ++i) {
    if (rangeSelected && !selection->isRowSelected(i - 1, QModelIndex())) continue;
    const GpsCoord coord = extractGpsCoordinates(logData.text(i, gpscol));
    if (glitchFilter.isGlitch(coord) || !latLonFilter.isValid(coord)) continue;
    result.append(i);
  }
  return result;
}

void LogsDialog::exportToGoogleEarth()
{
  // filter data points
  const QVector<int> dataPoints = filterGePoints();
  int n = dataPoints.count(); // number of points to export
  if (n == 0) return;

  int gpscol = 0, altcol = 0, speedcol = 0, datecol = 0, timecol = 0;
  double altMultiplier = 1.0;

  QSet<int> extradataCols;

  for (int i = 1; i < logData.headers.count(); i++) {
    // Date and Time
    // Long,Lat,Course,GPS Speed,GPS Alt
    bool incExtraData = true;

    if (logData.headers.at(i) == "Date") {
      datecol=i;
      incExtraData = false;
    } else if (logData.headers.at(i) == "Time") {
      timecol=i;
      incExtraData = false;
    } else if (logData.headers.at(i) == "GPS") {
      gpscol=i;
      incExtraData = false;
    } else if (logData.headers.at(i).contains("GAlt")) {
      altcol = i;
      incExtraData = false;
      if (logData.headers.at(i).contains("(ft)")) {
        altMultiplier = 0.3048;    // feet to meters
      }
    } else if (logData.headers.at(i).contains("GSpd")) {
      speedcol = i;
      incExtraData = false;
    }

    if (incExtraData) {
      for (int j = 0; j < ui->FieldsTW->rowCount(); j++) {
        if (ui->FieldsTW->item(j, 0) && ui->FieldsTW->item(j, 0)->isSelected() &&
            ui->FieldsTW->item(j, 0)->data(Qt::DisplayRole).toString() == logData.headers.at(i)) {
          extradataCols << i; // save data index not selection list index
        }
      }
    }
  }

  if (gpscol == 0 ) {
    return;
  }

  // qDebug() << "gpscol" << gpscol << "altcol" << altcol << "speedcol" << speedcol << "altMultiplier" << altMultiplier;
  const QString geFilename = generateProcessUniqueTempFileName("flight.kml");
  QFile geFile(geFilename);
  if (!geFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    QMessageBox::warning(this, CPN_STR_TTL_ERROR,
        tr("Cannot write file %1:\n%2.")
        .arg(geFilename)
        .arg(geFile.errorString()));
    return;
  }

  const QString geIconFilename = QStringLiteral("track0.png");
  const QString geIconPath = QFileInfo(geFile).absolutePath() + "/" + geIconFilename;
  if (!QFile::exists(geIconPath)) {
    QFile::copy(":/images/" + geIconFilename, geIconPath);
  }

  QTextStream outputStream(&geFile);

  // file header
  outputStream << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<kml xmlns=\"http://www.opengis.net/kml/2.2\" xmlns:gx=\"http://www.google.com/kml/ext/2.2\">\n";
  outputStream << "\t<Document>\n\t\t<name>" << logFilename << "</name>\n";
  outputStream << "\t\t<Style id=\"multiTrack_n\">\n\t\t\t<IconStyle>\n\t\t\t\t<Icon>\n\t\t\t\t\t<href>" << geIconFilename << "</href>\n\t\t\t\t</Icon>\n\t\t\t</IconStyle>\n\t\t\t<LineStyle>\n\t\t\t\t<color>991081f4</color>\n\t\t\t\t<width>6</width>\n\t\t\t</LineStyle>\n\t\t</Style>\n";
  outputStream << "\t\t<Style id=\"multiTrack_h\">\n\t\t\t<IconStyle>\n\t\t\t\t<scale>0</scale>\n\t\t\t\t<Icon>\n\t\t\t\t\t<href>" << geIconFilename << "</href>\n\t\t\t\t</Icon>\n\t\t\t</IconStyle>\n\t\t\t<LineStyle>\n\t\t\t\t<color>991081f4</color>\n\t\t\t\t<width>8</width>\n\t\t\t</LineStyle>\n\t\t</Style>\n";
  outputStream << "\t\t<StyleMap id=\"multiTrack\">\n\t\t\t<Pair>\n\t\t\t\t<key>normal</key>\n\t\t\t\t<styleUrl>#multiTrack_n</styleUrl>\n\t\t\t</Pair>\n\t\t\t<Pair>\n\t\t\t\t<key>highlight</key>\n\t\t\t\t<styleUrl>#multiTrack_h</styleUrl>\n\t\t\t</Pair>\n\t\t</StyleMap>\n";
  outputStream << "\t\t<Style id=\"lineStyle\">\n\t\t\t<LineStyle>\n\t\t\t\t<color>991081f4</color>\n\t\t\t\t<width>6</width>\n\t\t\t</LineStyle>\n\t\t</Style>\n";
  outputStream << "\t\t<Schema id=\"schema\">\n";
  outputStream << "\t\t\t<gx:SimpleArrayField name=\"GPSSpeed\" type=\"float\">\n\t\t\t\t<displayName>GPS Speed</displayName>\n\t\t\t</gx:SimpleArrayField>\n";

  // declare additional fields
  for (auto i = extradataCols.cbegin(), end = extradataCols.cend(); i != end; ++i) {
    QString origName = logData.headers.at(*i);
    QString safeName = origName;
    safeName.replace(" ","_");
    outputStream << "\t\t\t<gx:SimpleArrayField name=\""<< safeName <<"\" ";
    outputStream << "type=\"string\"";   // additional fields have fixed type: string
    outputStream << ">\n\t\t\t\t<displayName>" << origName << "</displayName>\n\t\t\t</gx:SimpleArrayField>\n";
  }

  QString planeName;
  if (logFilename.indexOf("-") > 0) {
    planeName = logFilename.left(logFilename.indexOf("-"));
  } else {
    planeName = logFilename;
  }

  outputStream << "\t\t</Schema>\n";
  outputStream << "\t\t<Folder>\n\t\t\t<name>Log Data</name>\n\t\t\t<Placemark>\n\t\t\t\t<name>" << planeName << "</name>";
  outputStream << "\n\t\t\t\t<styleUrl>#multiTrack</styleUrl>";
  outputStream << "\n\t\t\t\t<gx:Track>\n";
  outputStream << "\n\t\t\t\t\t<altitudeMode>absolute</altitudeMode>\n";

  // date and time data points
  for (int i = 1; i < n; i++) {
    QString tstamp = logData.text(dataPoints.at(i), datecol) + QString("T") + logData.text(dataPoints.at(i), timecol) + QString("Z");
    outputStream << "\t\t\t\t\t<when>"<< tstamp <<"</when>\n";
  }

  // coordinate data points
  outputStream.setRealNumberNotation(QTextStream::FixedNotation);
  outputStream.setRealNumberPrecision(8);

  for (int i = 1; i < n; i++) {
    GpsCoord coord = extractGpsCoordinates(logData.text(dataPoints.at(i), gpscol));
    int altitude = altcol ? (logData.rows.at(dataPoints.at(i) - 1).at(altcol).toDouble() * altMultiplier) : 0;
    outputStream << "\t\t\t\t\t<gx:coord>" << coord.longitude << " " << coord.latitude << " " << altitude << " </gx:coord>\n" ;
  }

  // additional data for data points
  outputStream << "\t\t\t\t\t<ExtendedData>\n\t\t\t\t\t\t<SchemaData schemaUrl=\"#schema\">\n";

  if (speedcol) {
    // gps speed data points
    outputStream << "\t\t\t\t\t\t\t<gx:SimpleArrayData name=\"GPSSpeed\">\n";

    for (int i = 1; i < n; i++) {
      outputStream << "\t\t\t\t\t\t\t\t<gx:value>"<< logData.text(dataPoints.at(i), speedcol) <<"</gx:value>\n";
    }
    outputStream << "\t\t\t\t\t\t\t</gx:SimpleArrayData>\n";
  }

  // add values for additional fields
  for (auto i = extradataCols.cbegin(), end = extradataCols.cend(); i != end; ++i) {
    QString safeName = logData.headers.at(*i);
    safeName.replace(" ","_");
    outputStream << "\t\t\t\t\t\t\t<gx:SimpleArrayData name=\""<< safeName <<"\">\n";

    for (int j = 1; j < n; j++) {
      outputStream << "\t\t\t\t\t\t\t\t<gx:value>"<< logData.text(dataPoints.at(j), *i) <<"</gx:value>\n";
    }

    outputStream << "\t\t\t\t\t\t\t</gx:SimpleArrayData>\n";
  }

  outputStream << "\t\t\t\t\t\t</SchemaData>\n\t\t\t\t\t</ExtendedData>\n\t\t\t\t</gx:Track>\n\t\t\t</Placemark>\n\t\t</Folder>\n\t</Document>\n</kml>";
  geFile.close();

  QString gePath = g.gePath();
  QStringList parameters;
#ifdef __APPLE__
  parameters << "-a";
  parameters << gePath;
  gePath = "/usr/bin/open";
#endif
  parameters << geFilename;
  QProcess::startDetached(gePath, parameters);
}

void LogsDialog::mapsButtonClicked()
{
  ui->FieldsTW->setDisabled(true);
  ui->logTable->setDisabled(true);

  exportToGoogleEarth();

  ui->FieldsTW->setDisabled(false);
  ui->logTable->setDisabled(false);
}

void LogsDialog::mousePress(QMouseEvent * event)
{
  // if an axis is selected, only allow the direction of that axis to be dragged
  // if no axis is selected, both directions may be dragged

  if (axisRect->axis(QCPAxis::atBottom)->selectedParts().testFlag(QCPAxis::spAxis))
    axisRect->setRangeDrag(axisRect->axis(QCPAxis::atBottom)->orientation());
  else if (axisRect->axis(QCPAxis::atLeft)->selectedParts().testFlag(QCPAxis::spAxis))
    axisRect->setRangeDrag(axisRect->axis(QCPAxis::atLeft)->orientation());
  else
    axisRect->setRangeDrag(Qt::Horizontal | Qt::Vertical);

  if (event->button() == Qt::RightButton) {
    double x = axisRect->axis(QCPAxis::atBottom)->pixelToCoord(event->pos().x());
    placeCursor(x, event->modifiers() & Qt::ShiftModifier);
  }
}

void LogsDialog::placeCursor(double x, bool second)
{
  QCPItemTracer * cursor = second ? cursorB : cursorA;

  if (cursor) {
    cursor->setGraphKey(x);
    cursor->updatePosition();
    cursor->setVisible(true);
  }

  if (cursorA && cursorB) {
    updateCursorsLabel();
  }
}

void LogsDialog::updateCursorsLabel()
{
  QString text = QString("Max Altitude: %1 m\n").arg(tracerMaxAlt->position->value(), 0, 'f', 1);
  if (cursorA->visible() ) {
    text += tr("Cursor A: %1 m").arg(cursorA->position->value(), 0, 'f', 1) + "\n";
  }
  if (cursorB->visible() ) {
    text += tr("Cursor B: %1 m").arg(cursorB->position->value(), 0, 'f', 1) + "\n";
  }
  if (cursorA->visible() && cursorB->visible()) {
    cursorLine->setVisible(true);
    // calc deltas
    double deltaX = cursorB->position->key() - cursorA->position->key();
    double deltaY = cursorB->position->value() - cursorA->position->value();
    double slope = 0;
    if (deltaX != 0) {
      slope = deltaY / deltaX;
    }
    qDebug() << "Cursors: dt:" << formatTimeDelta(deltaX) << "dy:" << deltaY << "rate:" << slope;
    text += tr("Time delta: %1").arg(formatTimeDelta(deltaX)) + "\n";
    text += tr("Climb rate: %1 m/s").arg(slope, 0, 'f', fabs(slope)<1.0 ? 2 : 1) + "\n";
  }
  ui->labelCursors->setText(text);
}

QString LogsDialog::formatTimeDelta(double timeDelta)
{
  if (abs(int(timeDelta)) < 10) {
    return QString("%1 s").arg(timeDelta, 1, 'f', 1);
  }

  int seconds = (int)round(fabs(timeDelta));
  int hours = seconds / 3600;
  seconds %= 3600;
  int minutes = seconds / 60;
  seconds %= 60;

  if (hours) {
    return QString("%1h:%2:%3").arg(hours).arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0'));
  }
  else if (minutes) {
    return QString("%1m:%2").arg(minutes).arg(seconds, 2, 10, QChar('0'));
  }
  else {
    return QString("%1 s").arg(seconds);
  }
}

void LogsDialog::mouseWheel()
{
  // if an axis is selected, only allow the direction of that axis to be zoomed
  // if no axis is selected, both directions may be zoomed
  int orientation=0;
  if (ui->ZoomX_ChkB->isChecked()) {
    orientation|=Qt::Horizontal;
  }
  if (ui->ZoomY_ChkB->isChecked()) {
    orientation|=Qt::Vertical;
  }
  if (orientation) {
    axisRect->setRangeZoom((Qt::Orientation)orientation);
  } else {
    axisRect->setRangeZoom(Qt::Horizontal|Qt::Vertical);
  }
}

void LogsDialog::removeAllGraphs()
{
  ui->customPlot->clearGraphs();
  ui->customPlot->clearItems();
  ui->customPlot->legend->setVisible(false);
  rightLegend->clearItems();
  rightLegend->setVisible(false);
  axisRect->axis(QCPAxis::atRight)->setSelectedParts(QCPAxis::spNone);
  axisRect->axis(QCPAxis::atRight)->setVisible(false);
  axisRect->axis(QCPAxis::atLeft)->setSelectedParts(QCPAxis::spNone);
  axisRect->axis(QCPAxis::atLeft)->setTickLabels(false);
  axisRect->axis(QCPAxis::atLeft, 1)->setVisible(false);
  axisRect->axis(QCPAxis::atLeft, 1)->setSelectedParts(QCPAxis::spNone);
  axisRect->axis(QCPAxis::atRight, 1)->setVisible(false);
  axisRect->axis(QCPAxis::atRight, 1)->setSelectedParts(QCPAxis::spNone);
  axisRect->axis(QCPAxis::atBottom)->setSelectedParts(QCPAxis::spNone);
  ui->customPlot->replot();
  tracerMaxAlt = 0;
  cursorA = 0;
  cursorB = 0;
  cursorLine = 0;
  ui->labelCursors->setText("");
}

void LogsDialog::fileOpen()
{
  if (measuringLoad) return;
  const QString fileName = QFileDialog::getOpenFileName(this, tr("Select your log file"), g.logDir());
  if (fileName.isEmpty()) return;

  loadStartedAt = QDateTime::currentDateTime();
  loadTimer.start();
  loadElapsedMs = plotElapsedMs = totalElapsedMs = -1;
  tableReadyAt = plotReadyAt = QDateTime();
  measuringLoad = true;
  updateTimingLabel();
  g.logDir(fileName);
  ui->fileOpen_PB->setEnabled(false);
  ui->FieldsTW->setEnabled(false);
  ui->logTable->setEnabled(false);
  ui->sessions_CB->setEnabled(false);
  ui->SaveSession_PB->setEnabled(false);
  ui->mapsButton->setEnabled(false);
  ui->loadProgress->setFormat(tr("Reading CSV: %p%"));
  ui->loadProgress->setValue(0);
  ui->loadProgress->show();
  ui->cancelLoadButton->setEnabled(true);
  ui->cancelLoadButton->show();
  loadResult = std::make_shared<LogLoadResult>();
  loadResult->filename = fileName;
  const auto result = loadResult;
  loadThread = QThread::create([result]() {
    QFile file(result->filename);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      result->error = file.errorString();
      return;
    }
    const qint64 fileSize = file.size();
    const QByteArray firstLine = file.readLine();
    if (!firstLine.startsWith("Date,Time")) {
      result->error = QObject::tr("The log must start with Date,Time.");
      return;
    }
    file.reset();
    int numFields = -1;
    int lines = -1;
    QDateTime lastValue;
    QHash<QString, quint32> formats;
    while (!file.atEnd()) {
      if (result->cancelled.load()) return;
      const QString line = QString::fromUtf8(file.readLine()).trimmed();
      QStringList columns = line.split(',');
      if (numFields == -1) numFields = columns.count();
      if (columns.count() == numFields) {
        if (lines == -1) {
          result->data.headers = QStringList("MSecsSinceEpoch") << columns;
        } else {
          const QStringList date = columns.at(0).split('-');
          const QStringList time = columns.at(1).split(':');
          QStringList seconds;
          if (time.count() == 3) {
            seconds = time.at(2).split('.');
            if (seconds.count() == 1) seconds.append("0");
          }
          if (date.count() == 3 && time.count() == 3 && seconds.count() == 2) {
            const QDate d(date.at(0).toInt(), date.at(1).toInt(), date.at(2).toInt());
            const QTime t(time.at(0).toInt(), time.at(1).toInt(), seconds.at(0).toInt(), seconds.at(1).toInt());
            const QDateTime dt(d, t);
            if (!lastValue.isValid() || lastValue.secsTo(dt) > 60)
              result->sessionOffsets.append(result->data.rows.size());
            lastValue = dt;
            QVector<QVariant> row;
            row.reserve(columns.size() + 1);
            row.append(dt.toMSecsSinceEpoch());
            QVector<quint32> rowFormats;
            rowFormats.reserve(columns.size() + 1);
            rowFormats.append(0);
            for (int col = 0; col < columns.size(); ++col) {
              bool isNumber = false;
              const double number = col >= 2 ? columns.at(col).toDouble(&isNumber) : 0.0;
              row.append(isNumber ? QVariant(number) : QVariant(columns.at(col)));
              quint32 format = 0;
              if (isNumber && row.last().toString() != columns.at(col)) {
                auto it = formats.constFind(columns.at(col));
                if (it == formats.constEnd()) {
                  result->data.formattedNumbers.append(columns.at(col));
                  format = static_cast<quint32>(result->data.formattedNumbers.size());
                  formats.insert(columns.at(col), format);
                } else {
                  format = it.value();
                }
              }
              rowFormats.append(format);
            }
            result->data.rows.append(std::move(row));
            result->data.numericFormats.append(std::move(rowFormats));
          } else {
            ++result->invalidLines;
          }
        }
      } else {
        ++result->invalidLines;
      }
      ++lines;
      if ((lines & 1023) == 0 && fileSize > 0)
        result->progress.store(static_cast<int>(file.pos() * 100 / fileSize));
    }
    result->totalLines = lines;
    if (result->data.rows.isEmpty()) result->error = QObject::tr("The log contains no data rows.");
    else result->sessionOffsets.append(result->data.rows.size());
    result->progress.store(100);
  });
  connect(loadThread, &QThread::finished, this, [this, result]() {
    QThread *finishedThread = loadThread;
    loadThread = nullptr;
    finishedThread->deleteLater();
    loadProgressTimer->stop();
    if (result->cancelled.load()) { finishLoad(false, true); return; }
    if (!result->error.isEmpty()) {
      const QString error = result->error;
      finishLoad(false);
      QMessageBox::warning(this, CPN_STR_APP_NAME, error);
      return;
    }
    removeAllGraphs();
    logTableModel->setLog(nullptr);
    logData = std::move(result->data);
    logTableModel->setLog(&logData);
    logFilename = QFileInfo(result->filename).baseName();
    ui->FileName_LE->setText(result->filename);
    plotLock = true;
    setFlightSessions(result->sessionOffsets);
    ui->FieldsTW->clear();
    ui->FieldsTW->setShowGrid(false);
    ui->FieldsTW->setContentsMargins(0, 0, 0, 0);
    ui->FieldsTW->setRowCount(logData.headers.count() - 2);
    ui->FieldsTW->setColumnCount(1);
    ui->FieldsTW->setHorizontalHeaderLabels(QStringList(tr("Available fields")));
    ui->logTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int i = 3; i < logData.headers.count(); ++i)
      ui->FieldsTW->setItem(i - 3, 0, new QTableWidgetItem(logData.headers.at(i)));
    ui->FieldsTW->resizeRowsToContents();
    ui->logTable->setColumnHidden(0, true);
    plotLock = false;
    finishLoad(true);
  });
  loadProgressTimer->start();
  loadThread->start();
}

void LogsDialog::cancelLoad()
{
  if (plotInProgress) {
    plotCancelled = true;
    ui->cancelLoadButton->setEnabled(false);
    ui->loadProgress->setFormat(tr("Cancelling..."));
    return;
  }
  if (!measuringLoad || !loadResult) return;
  loadResult->cancelled.store(true);
  ui->cancelLoadButton->setEnabled(false);
  ui->loadProgress->setFormat(tr("Cancelling..."));
}

void LogsDialog::finishLoad(bool success, bool cancelled)
{
  const int errors = loadResult ? loadResult->invalidLines : 0;
  const int lines = loadResult ? loadResult->totalLines : 0;
  measuringLoad = false;
  ui->fileOpen_PB->setEnabled(true);
  ui->FieldsTW->setEnabled(true);
  ui->logTable->setEnabled(true);
  ui->sessions_CB->setEnabled(true);
  ui->SaveSession_PB->setEnabled(ui->sessions_CB->currentIndex() > 0);
  ui->mapsButton->setEnabled(true);
  ui->loadProgress->hide();
  ui->cancelLoadButton->hide();
  loadResult.reset();
  if (success) {
    loadElapsedMs = loadTimer.elapsed();
    tableReadyAt = QDateTime::currentDateTime();
    updateTimingLabel();
    if (errors > 1)
      QMessageBox::warning(this, CPN_STR_APP_NAME, tr("The selected logfile contains %1 invalid lines out of  %2 total lines").arg(errors).arg(lines));
  } else {
    loadTimer.invalidate();
    ui->timingLabel->setText(cancelled ? tr("Load cancelled") : tr("Load failed"));
    ui->timingLabel->setToolTip(QString());
  }
}

void LogsDialog::updateTimingLabel()
{
  const auto duration = [](qint64 ms) {
    return ms < 0 ? QStringLiteral("—") : QString::number(ms / 1000.0, 'f', 3) + QStringLiteral(" s");
  };
  ui->timingLabel->setText(tr("Load: %1    Plot: %2    Total: %3")
    .arg(duration(loadElapsedMs), duration(plotElapsedMs), duration(totalElapsedMs)));
  const auto time = [](const QDateTime &value) {
    return value.isValid() ? value.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")) : QStringLiteral("—");
  };
  ui->timingLabel->setToolTip(tr("File selected: %1\nTable prepared: %2\nFirst plot rendered: %3\nTotal includes time spent selecting a field. Plot time ends after QCustomPlot renders its buffer; screen display may follow later. RAM is the current process working set.")
    .arg(time(loadStartedAt), time(tableReadyAt), time(plotReadyAt)));
}

void LogsDialog::updateCurrentMemory()
{
#ifdef Q_OS_WIN
  PROCESS_MEMORY_COUNTERS counters = {};
  counters.cb = sizeof(counters);
  if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
    currentWorkingSetBytes = static_cast<qint64>(counters.WorkingSetSize);
    ui->memoryLabel->setText(tr("RAM: %1 MiB").arg(QString::number(static_cast<double>(currentWorkingSetBytes) / (1024.0 * 1024.0), 'f', 1)));
    ui->memoryLabel->setToolTip(tr("Current process working set. Peak memory is measured separately."));
  }
#endif
}

void LogsDialog::saveSession()
{
  int index = ui->sessions_CB->currentIndex();
  // ignore index 0 is its all sessions combined
  if(index > 0) {
    int n = logData.count();
    QList<QStringList> sessionCsvLog;
    // add CSV headers from first row of source file
    sessionCsvLog.push_back(logData.headers);
    // find session breaks
    int currentSession = 0;
    QDateTime lastvalue;
    for (int i = 1; i < n; i++) {
      QDateTime tmp = getRecordTimeStamp(i);
      if (!lastvalue.isValid() || lastvalue.secsTo(tmp) > 60) {
        currentSession++;
      }
      lastvalue = tmp;
      if(currentSession == index) {
        // add records to filtered list
        QStringList row;
        for (int col = 0; col < logData.headers.size(); ++col) row.append(logData.text(i, col));
        sessionCsvLog.push_back(row);
      }
      else if (currentSession > index) {
        break;
      }
    }
    // save the filtered records to a new file
    QString newFilename = logFilename;
    newFilename.append(QString("-Session%1.csv").arg(index));
    QString filename = QFileDialog::getSaveFileName(this, "Save log", newFilename, "CSV files (.csv);"); // getting the filename (full path)
    QFile data(filename);
    if(data.open(QFile::WriteOnly |QFile::Truncate)) {
      QTextStream output(&data);
      int numRecords = sessionCsvLog.count();
      for(int i = 0; i < numRecords; i++){
        output << sessionCsvLog[i].join(",") << '\n';
      }
    }
    sessionCsvLog.clear();
  }
}

struct FlightSession {
  QDateTime start;
  QDateTime end;
};

QDateTime LogsDialog::getRecordTimeStamp(int index)
{
  return QDateTime::fromMSecsSinceEpoch(logData.rows.at(index - 1).at(0).toLongLong());
}

QString LogsDialog::generateDuration(const QDateTime & start, const QDateTime & end)
{
  int secs = start.secsTo(end);
  QString durationString;
  if (secs >= 3600) {
    durationString = QString("%1:").arg(secs/3600);
    secs %= 3600;
  }
  durationString += QString("%1:%2").arg(secs/60, 2, 10, QChar('0')).arg(secs%60, 2, 10, QChar('0'));
  return durationString;
}

void LogsDialog::setFlightSessions(const QVector<int> &sessions)
{
  //Stopwatch s("Sessions");

  ui->sessions_CB->clear();
  ui->SaveSession_PB->setEnabled(false);

  int n = logData.count();
  // qDebug() << "records" << n;

  //s.report("Breaks found");

  //now construct a list of sessions with their times
  //total time
  int noSesions = sessions.size() - 1;
  QString label = QString("%1 ").arg(noSesions);
  label += tr(noSesions > 1 ? "sessions" : "session");
  label += " <" + tr("time span ") + generateDuration(getRecordTimeStamp(1), getRecordTimeStamp(n - 1)) + ">";
  ui->sessions_CB->addItem(label);

  // add individual sessions
  if (sessions.size() > 2) {
    for (int i = 1; i < sessions.size(); i++) {
      QDateTime sessionStart = getRecordTimeStamp(sessions.at(i - 1) + 1);
      QDateTime sessionEnd = getRecordTimeStamp(sessions.at(i));
      QString label = sessionStart.toString("HH:mm:ss") + " <" + tr("duration ") + generateDuration(sessionStart, sessionEnd) + ">";
      ui->sessions_CB->addItem(label, sessions.at(i - 1));
      // qDebug() << "added label" << label << sessions.at(i-1);
    }
  }

  //s.report("List created");
}

void LogsDialog::sessionsCurrentIndexChanged(int index)
{
  if (plotLock) return;
  plotLock = true;

  ui->logTable->clearSelection();

  if (index != 0) {
    int bottom;
    if (index < ui->sessions_CB->count() - 1) {
      bottom = ui->sessions_CB->itemData(index + 1, Qt::UserRole).toInt();
    } else {
      bottom = logTableModel->rowCount();
    }

    QModelIndex topLeft = ui->logTable->model()->index(
      ui->sessions_CB->itemData(index, Qt::UserRole).toInt(), 0 , QModelIndex());
    QModelIndex bottomRight = ui->logTable->model()->index(
      bottom - 1, logTableModel->columnCount() - 1, QModelIndex());

    QItemSelection selection(topLeft, bottomRight);
    ui->logTable->selectionModel()->select(selection, QItemSelectionModel::Select);

    ui->SaveSession_PB->setEnabled(true);
  }
  else {
    ui->SaveSession_PB->setEnabled(false);
  }

  plotLock = false;
  plotLogs();
}

std::pair<double, double> LogsDialog::GetMinMaxY() const
{
  double minVal = 0.0;
  double maxVal = 0.0;
  bool found = false;

  // determine selected rows in the log table
  QModelIndexList sel = ui->logTable->selectionModel()->selectedRows();
  bool hasSelection = !sel.isEmpty();
  QVarLengthArray<int> selectedRows;

  if (hasSelection) {
    selectedRows.reserve(sel.size());
    for (const QModelIndex &idx : sel) selectedRows.append(idx.row());
  }

  // iterate over selected fields and rows to compute global min/max Y
  for (QTableWidgetItem *fieldItem : ui->FieldsTW->selectedItems()) {
    const int col = fieldItem->row() + 3;  // Timestamp, Date and Time are first three columns
    const int rows = hasSelection ? selectedRows.length() : logTableModel->rowCount();

    for (int r = 0; r < rows; ++r) {
      const int tableRow = hasSelection ? selectedRows.at(r) : r;
      const QVariant &cell = logData.rows.at(tableRow).at(col);
      bool ok = false;
      const double v = cell.toDouble(&ok);
      if (!ok) continue;

      if (!found) {
        minVal = maxVal = v;
        found = true;
      } else {
        if (v < minVal) minVal = v;
        if (v > maxVal) maxVal = v;
      }
    }
  }

  if (!found) return {0.0, 0.0};
  return {minVal, maxVal};
}

void LogsDialog::plotLogs()
{
  if (plotLock || measuringLoad || plotInProgress) return;
  if (ui->FieldsTW->selectedItems().isEmpty()) {
    removeAllGraphs();
    return;
  }
  measurePendingPlot = loadElapsedMs >= 0 && plotElapsedMs < 0;
  if (measurePendingPlot) plotMeasurementTimer.start();
  pendingCommonAxes = ui->CommonAxes_ChkB->isChecked();
  pendingRows.clear();
  const QModelIndexList selection = ui->logTable->selectionModel()->selectedRows();
  for (const QModelIndex &index : selection) pendingRows.append(index.row());
  std::sort(pendingRows.begin(), pendingRows.end());
  pendingHasSelection = !pendingRows.isEmpty();
  pendingRowCount = pendingHasSelection ? pendingRows.size() : logData.count() - 1;
  pendingColumns.clear();
  pendingNames.clear();
  for (QTableWidgetItem *item : ui->FieldsTW->selectedItems()) {
    pendingColumns.append(item->row() + 3);
    pendingNames.append(item->text());
  }
  pendingPlots.coords.clear();
  pendingPlots.min_x = INVALID_MIN;
  pendingPlots.max_x = 0;
  pendingField = pendingRow = 0;
  plotCancelled = false;
  plotInProgress = true;
  plotLock = true;
  ui->FieldsTW->setEnabled(false);
  ui->logTable->setEnabled(false);
  ui->sessions_CB->setEnabled(false);
  ui->fileOpen_PB->setEnabled(false);
  ui->loadProgress->setValue(0);
  ui->loadProgress->setFormat(tr("Preparing graph: %p%"));
  ui->loadProgress->show();
  ui->cancelLoadButton->setEnabled(true);
  ui->cancelLoadButton->show();
  QTimer::singleShot(0, this, &LogsDialog::continuePlot);
}

void LogsDialog::continuePlot()
{
  if (!plotInProgress) return;
  if (plotCancelled) {
    plotInProgress = false;
    plotLock = false;
    pendingPlots.coords.clear();
    ui->FieldsTW->setEnabled(true);
    ui->logTable->setEnabled(true);
    ui->sessions_CB->setEnabled(true);
    ui->fileOpen_PB->setEnabled(true);
    ui->loadProgress->hide();
    ui->cancelLoadButton->hide();
    return;
  }
  QElapsedTimer batch;
  batch.start();
  while (pendingField < pendingColumns.size() && batch.elapsed() < 8) {
    if (pendingPlots.coords.size() == pendingField) {
      coords_t coords;
      coords.min_y = INVALID_MIN;
      coords.max_y = INVALID_MAX;
      coords.yaxis = firstLeft;
      coords.name = pendingNames.at(pendingField);
      pendingPlots.coords.append(coords);
    }
    coords_t &coords = pendingPlots.coords.last();
    while (pendingRow < pendingRowCount && batch.elapsed() < 8) {
      const int row = pendingHasSelection ? pendingRows.at(pendingRow) : pendingRow;
      const QVector<QVariant> &values = logData.rows.at(row);
      const double y = values.at(pendingColumns.at(pendingField)).toDouble();
      const QDateTime datetime = QDateTime::fromMSecsSinceEpoch(values.at(0).toLongLong());
      const double x = QCPAxisTickerDateTime::dateTimeToKey(datetime);
      coords.x.push_back(x);
      coords.y.push_back(y);
      if (coords.min_y > y) coords.min_y = y;
      if (coords.max_y < y) coords.max_y = y;
      if (pendingPlots.min_x == INVALID_MIN || pendingPlots.min_x > x) pendingPlots.min_x = x;
      if (pendingPlots.max_x < x) pendingPlots.max_x = x;
      ++pendingRow;
    }
    if (pendingRow == pendingRowCount) {
      double increment = (coords.max_y - coords.min_y) / 100;
      if (increment == 0) increment = 1;
      coords.max_y += increment;
      coords.min_y -= increment;
      ++pendingField;
      pendingRow = 0;
    }
  }
  const qint64 done = static_cast<qint64>(pendingField) * pendingRowCount + pendingRow;
  const qint64 total = static_cast<qint64>(pendingColumns.size()) * pendingRowCount;
  ui->loadProgress->setValue(total ? static_cast<int>(done * 100 / total) : 100);
  if (pendingField < pendingColumns.size()) {
    QTimer::singleShot(0, this, &LogsDialog::continuePlot);
    return;
  }
  plotInProgress = false;
  plotLock = false;
  ui->FieldsTW->setEnabled(true);
  ui->logTable->setEnabled(true);
  ui->sessions_CB->setEnabled(true);
  ui->fileOpen_PB->setEnabled(true);
  ui->loadProgress->hide();
  ui->cancelLoadButton->hide();
  finishPlot(std::move(pendingPlots), pendingCommonAxes, measurePendingPlot);
}

void LogsDialog::finishPlot(plotsCollection plots, bool useCommonAxes, bool measureFirstPlot)
{
  //s.report("Cords");

  yAxesRanges[firstLeft].min = plots.coords.at(0).min_y;
  yAxesRanges[firstLeft].max = plots.coords.at(0).max_y;
  for (int i = firstRight; i < AXES_LIMIT; i++) {
    yAxesRanges[i].min = INVALID_MIN;
    yAxesRanges[i].max = INVALID_MAX;
  }
  plots.tooManyRanges = false;

  for (int i = 1; i < plots.coords.size(); i++) {
    double actualRange = yAxesRanges[firstLeft].max - yAxesRanges[firstLeft].min;
    double thisRange = plots.coords.at(i).max_y - plots.coords.at(i).min_y;

    while (yAxesRanges[plots.coords.at(i).yaxis].max != INVALID_MAX &&
        (thisRange > actualRange * 1.3 || thisRange * 1.3 < actualRange ||
        plots.coords.at(i).min_y > yAxesRanges[plots.coords.at(i).yaxis].max ||
        plots.coords.at(i).max_y < yAxesRanges[plots.coords.at(i).yaxis].min)
      ) {

      if (!useCommonAxes) {
        switch (plots.coords[i].yaxis) {
          case firstLeft:
            plots.coords[i].yaxis = firstRight;
            break;
          case firstRight:
            plots.coords[i].yaxis = secondLeft;
            break;
          case secondLeft:
            plots.coords[i].yaxis = secondRight;
            break;
          case secondRight:
            plots.tooManyRanges = true;
            break;
          default:
            break;
        }
        if (plots.tooManyRanges) break;
      }

      actualRange = yAxesRanges[plots.coords.at(i).yaxis].max
        - yAxesRanges[plots.coords.at(i).yaxis].min;
    }

    if (plots.tooManyRanges) {
      break;
    } else {
      if (plots.coords.at(i).min_y < yAxesRanges[plots.coords.at(i).yaxis].min) {
        yAxesRanges[plots.coords.at(i).yaxis].min = plots.coords.at(i).min_y;
      }
      if (plots.coords.at(i).max_y > yAxesRanges[plots.coords.at(i).yaxis].max) {
        yAxesRanges[plots.coords.at(i).yaxis].max = plots.coords.at(i).max_y;
      }
    }
  }

  //s.report("Check too many ranges");

  if (plots.tooManyRanges) {
    yAxesRanges[firstLeft].max = 101;
    yAxesRanges[firstLeft].min = -1;
    yAxesRanges[firstRight].max = INVALID_MAX;
    yAxesRanges[firstRight].min = INVALID_MIN;
    yAxesRanges[secondLeft].max = INVALID_MAX;
    yAxesRanges[secondLeft].min = INVALID_MIN;
    yAxesRanges[secondRight].max = INVALID_MAX;
    yAxesRanges[secondRight].min = INVALID_MIN;

    for (int i = 0; i < plots.coords.size(); i++) {
      plots.coords[i].yaxis = firstLeft;

      double factor = 100 / (plots.coords.at(i).max_y - plots.coords.at(i).min_y);
      for (int j = 0; j < plots.coords.at(i).y.count(); j++) {
        plots.coords[i].y[j] = factor * (plots.coords.at(i).y.at(j) - plots.coords.at(i).min_y);
      }
    }
  } else {
    for (int i = firstRight; i < AXES_LIMIT; i++) {
      if (yAxesRanges[i].max == INVALID_MAX) break;

      yAxesRatios[i] = (yAxesRanges[i].max - yAxesRanges[i].min) /
        (yAxesRanges[firstLeft].max - yAxesRanges[firstLeft].min);
    }
  }

  removeAllGraphs();

  //s.report("Remove existing graphs");

  axisRect->axis(QCPAxis::atBottom)->setRange(plots.min_x, plots.max_x);
  if (useCommonAxes) {
    auto [min, max] = this->GetMinMaxY();
    axisRect->axis(QCPAxis::atLeft)->setRange(min, max);
  } else {
    axisRect->axis(QCPAxis::atLeft)->setRange(yAxesRanges[firstLeft].min, yAxesRanges[firstLeft].max);
  }

  if (plots.tooManyRanges) {
    axisRect->axis(QCPAxis::atLeft)->setTickLabels(false);
  } else {
    axisRect->axis(QCPAxis::atLeft)->setTickLabels(true);
  }

  if (yAxesRanges[firstRight].max != INVALID_MAX) {
    axisRect->axis(QCPAxis::atRight)->setRange(yAxesRanges[firstRight].min,
      yAxesRanges[firstRight].max);
    axisRect->axis(QCPAxis::atRight)->setVisible(true);

    rightLegend->setVisible(true);

    if (yAxesRanges[secondLeft].max != INVALID_MAX) {
      axisRect->axis(QCPAxis::atLeft, 1)->setVisible(true);
      axisRect->axis(QCPAxis::atLeft, 1)->setRange(yAxesRanges[secondLeft].min,
        yAxesRanges[secondLeft].max);

      if (yAxesRanges[secondRight].max != INVALID_MAX) {
        axisRect->axis(QCPAxis::atRight, 1)->setVisible(true);
        axisRect->axis(QCPAxis::atRight, 1)->setRange(yAxesRanges[secondRight].min,
          yAxesRanges[secondRight].max);
      }
    }
  }

  //s.report("Set axis");

  for (int i = 0; i < plots.coords.size(); i++) {
    switch (plots.coords[i].yaxis) {
      case firstLeft:
        ui->customPlot->addGraph();
        if (yAxesRanges[secondLeft].max != INVALID_MAX) {
          ui->customPlot->graph(i)->setName(plots.coords.at(i).name + tr(" (L1)"));
        } else {
          ui->customPlot->graph(i)->setName(plots.coords.at(i).name);
        }
        ui->customPlot->legend->addItem(
          new QCPPlottableLegendItem(ui->customPlot->legend, ui->customPlot->graph(i)));
        break;
      case firstRight:
        ui->customPlot->addGraph(axisRect->axis(QCPAxis::atBottom),
          axisRect->axis(QCPAxis::atRight));
        if (yAxesRanges[secondRight].max != INVALID_MAX) {
          ui->customPlot->graph(i)->setName(plots.coords.at(i).name + tr(" (R1)"));
        } else {
          ui->customPlot->graph(i)->setName(plots.coords.at(i).name);
        }
        rightLegend->addItem(
          new QCPPlottableLegendItem(rightLegend, ui->customPlot->graph(i)));
        break;
      case secondLeft:
        ui->customPlot->addGraph(axisRect->axis(QCPAxis::atBottom),
          axisRect->axis(QCPAxis::atLeft, 1));
        ui->customPlot->graph(i)->setName(plots.coords.at(i).name + tr(" (L2)"));
        ui->customPlot->legend->addItem(
          new QCPPlottableLegendItem(ui->customPlot->legend, ui->customPlot->graph(i)));
        break;
      case secondRight:
        ui->customPlot->addGraph(axisRect->axis(QCPAxis::atBottom),
          axisRect->axis(QCPAxis::atRight, 1));
        ui->customPlot->graph(i)->setName(plots.coords.at(i).name + tr(" (R2)"));
        rightLegend->addItem(
          new QCPPlottableLegendItem(rightLegend, ui->customPlot->graph(i)));
        break;
      default:
        break;
    }

    //s.report("Legend");

    ui->customPlot->graph(i)->setData(plots.coords.at(i).x,
      plots.coords.at(i).y);
    pen.setColor(colors.at(i % colors.size()));
    ui->customPlot->graph(i)->setPen(pen);

    if (!tracerMaxAlt && (plots.coords.at(i).name.endsWith("(m)") ||
        plots.coords.at(i).name.endsWith(" Alt") ||
        plots.coords.at(i).name.endsWith("(ft)"))) {
      addMaxAltitudeMarker(plots.coords.at(i), ui->customPlot->graph(i));
      countNumberOfThrows(plots.coords.at(i), ui->customPlot->graph(i));
      addCursor(&cursorA, ui->customPlot->graph(i), Qt::blue);
      addCursor(&cursorB, ui->customPlot->graph(i), Qt::red);
      addCursorLine(&cursorLine, ui->customPlot->graph(i), Qt::black);
      updateCursorsLabel();
    }
  }

  //s.report("Set graph");

  ui->customPlot->legend->setVisible(true);
  ui->customPlot->replot();

  if (measureFirstPlot) {
    plotElapsedMs = plotMeasurementTimer.elapsed();
    totalElapsedMs = loadTimer.elapsed();
    plotReadyAt = QDateTime::currentDateTime();
    updateTimingLabel();
  }

  //s.report("Refresh graph");
}

void LogsDialog::yAxisChangeRanges(QCPRange range)
{
  if (axisRect->axis(QCPAxis::atRight)->visible()) {
    double lowerChange = (range.lower - yAxesRanges[firstLeft].min) *
      yAxesRatios[firstRight];
    double upperChange = (range.upper - yAxesRanges[firstLeft].max) *
      yAxesRatios[firstRight];

    yAxesRanges[firstRight].min += lowerChange;
    yAxesRanges[firstRight].max += upperChange;
    axisRect->axis(QCPAxis::atRight)->setRange(yAxesRanges[firstRight].min,
      yAxesRanges[firstRight].max);

    if (axisRect->axisCount(QCPAxis::atLeft) == 2) {
      lowerChange = (range.lower - yAxesRanges[firstLeft].min) *
        yAxesRatios[secondLeft];
      upperChange = (range.upper - yAxesRanges[firstLeft].max) *
        yAxesRatios[secondLeft];

      yAxesRanges[secondLeft].min += lowerChange;
      yAxesRanges[secondLeft].max += upperChange;
      axisRect->axis(QCPAxis::atLeft, 1)->setRange(yAxesRanges[secondLeft].min,
        yAxesRanges[secondLeft].max);

      if (axisRect->axisCount(QCPAxis::atRight) == 2) {
        lowerChange = (range.lower - yAxesRanges[firstLeft].min) *
          yAxesRatios[secondRight];
        upperChange = (range.upper - yAxesRanges[firstLeft].max) *
          yAxesRatios[secondRight];

        yAxesRanges[secondRight].min += lowerChange;
        yAxesRanges[secondRight].max += upperChange;
        axisRect->axis(QCPAxis::atRight, 1)->setRange(yAxesRanges[secondRight].min,
          yAxesRanges[secondRight].max);
      }
    }

    yAxesRanges[firstLeft].min = range.lower;
    yAxesRanges[firstLeft].max = range.upper;
  }
}


void LogsDialog::addMaxAltitudeMarker(const coords_t & c, QCPGraph * graph) {
  // find max altitude
  int positionIndex = 0;
  double maxAlt = -100000;

  for(int i=0; i<c.x.count(); ++i) {
    double alt = c.y.at(i);
    if (alt > maxAlt) {
      maxAlt = alt;
      positionIndex = i;
      // qDebug() << "max alt: " << maxAlt << "@" << result;
    }
  }
  // qDebug() << "max alt: " << maxAlt << "@" << positionIndex;

  // add max altitude marker
  tracerMaxAlt = new QCPItemTracer(ui->customPlot);
  tracerMaxAlt->setGraph(graph);
  tracerMaxAlt->setInterpolating(true);
  tracerMaxAlt->setStyle(QCPItemTracer::tsSquare);
  tracerMaxAlt->setPen(QPen(Qt::blue));
  tracerMaxAlt->setBrush(Qt::NoBrush);
  tracerMaxAlt->setSize(7);
  tracerMaxAlt->setGraphKey(c.x.at(positionIndex));
  tracerMaxAlt->updatePosition();
}

void LogsDialog::countNumberOfThrows(const coords_t & c, QCPGraph * graph)
{
#if 0
  // find all launches
  // TODO
  double startTime = c.x.at(0);

  for(int i=0; i<c.x.count(); ++i) {
    double alt = c.y.at(i);
    double time = c.x.at(i);
  }
#endif
}

void LogsDialog::addCursor(QCPItemTracer ** cursor, QCPGraph * graph, const QColor & color) {
  QCPItemTracer * c = new QCPItemTracer(ui->customPlot);
  c->setGraph(graph);
  c->setInterpolating(false);
  c->setStyle(QCPItemTracer::tsCrosshair);
  QPen pen(color);
  pen.setStyle(Qt::DashLine);
  c->setPen(pen);
  c->setBrush(color);
  c->setSize(7);
  c->setVisible(false);
  *cursor = c;
}

void LogsDialog::addCursorLine(QCPItemStraightLine ** line, QCPGraph * graph, const QColor & color) {
  QCPItemStraightLine * l = new QCPItemStraightLine(ui->customPlot);
  l->point1->setParentAnchor(cursorA->position);
  l->point2->setParentAnchor(cursorB->position);
  QPen pen(color);
  pen.setStyle(Qt::DashLine);
  l->setPen(pen);
  l->setVisible(false);
  *line = l;
}
