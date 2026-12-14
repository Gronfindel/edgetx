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

#pragma once

#include <QtCore>
#include <QDialog>
#include <QAbstractTableModel>
#include <memory>
#include <atomic>
#include "qcustomplot.h"

#define INVALID_MIN 999999
#define INVALID_MAX -999999

namespace Ui {
  class LogsDialog;
}

struct LogData {
  QStringList headers;
  QVector<QVector<QVariant>> rows;
  // Numeric cells remain doubles; shared source spellings preserve CSV formatting.
  QVector<QVector<quint32>> numericFormats;
  QVector<QString> formattedNumbers;
  int count() const { return rows.size() + (headers.isEmpty() ? 0 : 1); }
  QString text(int row, int column) const {
    if (row == 0) return headers.at(column);
    if (row - 1 < numericFormats.size() && column < numericFormats.at(row - 1).size()) {
      const quint32 format = numericFormats.at(row - 1).at(column);
      if (format > 0) return formattedNumbers.at(format - 1);
    }
    return rows.at(row - 1).at(column).toString();
  }
};

class LogTableModel : public QAbstractTableModel {
public:
  explicit LogTableModel(QObject *parent = nullptr) : QAbstractTableModel(parent) {}
  void setLog(const LogData *value) { beginResetModel(); dataLog = value; endResetModel(); }
  int rowCount(const QModelIndex &parent = QModelIndex()) const override {
    return parent.isValid() || !dataLog ? 0 : dataLog->rows.size();
  }
  int columnCount(const QModelIndex &parent = QModelIndex()) const override {
    return parent.isValid() || !dataLog ? 0 : dataLog->headers.size();
  }
  QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override {
    if (!dataLog || !index.isValid() || role != Qt::DisplayRole ||
        index.row() >= dataLog->rows.size() || index.column() >= dataLog->headers.size()) return {};
    return dataLog->text(index.row() + 1, index.column());
  }
  QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override {
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole && dataLog && section >= 0 && section < dataLog->headers.size())
      return dataLog->headers.at(section);
    return QAbstractTableModel::headerData(section, orientation, role);
  }
private:
  const LogData *dataLog = nullptr;
};

struct LogLoadResult {
  LogData data;
  QString filename;
  QString error;
  int invalidLines = 0;
  int totalLines = 0;
  QVector<int> sessionOffsets;
  std::atomic<int> progress{0};
  std::atomic<bool> cancelled{false};
};

class LogsDialog : public QDialog
{
  Q_OBJECT
  friend struct LogDialogProbe;

  enum yaxes_t {
    firstLeft = 0,
    firstRight,
    secondLeft,
    secondRight,
    AXES_LIMIT // = 4
  };

  struct coords_t {
    QVector<double> x, y;
    double min_y;
    double max_y;
    yaxes_t yaxis;
    QString name;
  };

  struct minMax_t {
    double min;
    double max;
  };

  struct plotsCollection {
    QVarLengthArray<coords_t> coords;
    double min_x;
    double max_x;
    bool tooManyRanges;
  };

public:
  explicit LogsDialog(QWidget *parent = 0);
  ~LogsDialog();

private slots:
  void titleDoubleClicked(QMouseEvent *evt);
  void axisLabelDoubleClick(QCPAxis* axis, QCPAxis::SelectablePart part);
  void legendDoubleClick(QCPLegend* legend, QCPAbstractLegendItem* item);
  void selectionChanged();
  void mousePress(QMouseEvent * event);
  void mouseWheel();
  void removeAllGraphs();
  void plotLogs();
  void fileOpen();
  void saveSession();
  void sessionsCurrentIndexChanged(int index);
  void mapsButtonClicked();
  void yAxisChangeRanges(QCPRange range);
  std::pair<double, double> GetMinMaxY() const;

private:
  LogData logData;
  LogTableModel *logTableModel = nullptr;
  Ui::LogsDialog *ui;
  QCPAxisRect *axisRect;
  QCPLegend *rightLegend;
  bool plotLock;
  QString logFilename;
  QElapsedTimer loadTimer;
  QDateTime loadStartedAt;
  QDateTime tableReadyAt;
  QDateTime plotReadyAt;
  qint64 loadElapsedMs = -1;
  qint64 plotElapsedMs = -1;
  qint64 totalElapsedMs = -1;
  qint64 currentWorkingSetBytes = -1;
  bool measuringLoad = false;
  QThread *loadThread = nullptr;
  QTimer *loadProgressTimer = nullptr;
  std::shared_ptr<LogLoadResult> loadResult;
  void cancelLoad();
  void finishLoad(bool success, bool cancelled = false);
  bool plotInProgress = false;
  bool plotCancelled = false;
  bool measurePendingPlot = false;
  bool pendingCommonAxes = false;
  QElapsedTimer plotMeasurementTimer;
  plotsCollection pendingPlots;
  QVector<int> pendingRows;
  QVector<int> pendingColumns;
  QStringList pendingNames;
  int pendingField = 0;
  int pendingRow = 0;
  int pendingRowCount = 0;
  bool pendingHasSelection = false;
  void continuePlot();
  void finishPlot(plotsCollection plots, bool useCommonAxes, bool measureFirstPlot);
  void updateTimingLabel();
  void updateCurrentMemory();

  QVarLengthArray<Qt::GlobalColor> colors;
  QPen pen;

  double yAxesRatios[AXES_LIMIT];
  minMax_t yAxesRanges[AXES_LIMIT];

  QCPItemTracer * tracerMaxAlt;
  QCPItemTracer * cursorA;
  QCPItemTracer * cursorB;
  QCPItemStraightLine * cursorLine;

  QVector<int> filterGePoints();
  void exportToGoogleEarth();
  QDateTime getRecordTimeStamp(int index);
  QString generateDuration(const QDateTime & start, const QDateTime & end);
  void setFlightSessions(const QVector<int> &sessions);

  void addMaxAltitudeMarker(const coords_t & c, QCPGraph * graph);
  void countNumberOfThrows(const coords_t & c, QCPGraph * graph);
  void addCursor(QCPItemTracer ** cursor, QCPGraph * graph, const QColor & color);
  void addCursorLine(QCPItemStraightLine ** line, QCPGraph * graph, const QColor & color);
  void placeCursor(double x, bool second);
  QString formatTimeDelta(double timeDelta);
  void updateCursorsLabel();


};
