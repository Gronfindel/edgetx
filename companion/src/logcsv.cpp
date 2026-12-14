/* Copyright (C) EdgeTX. SPDX-License-Identifier: GPL-2.0-only */
#include "logcsv.h"

namespace {
// EdgeTX records occupy one physical line. Support quoted fields and escaped quotes.
bool splitRecord(const QString &line, QStringList &fields)
{
  QString field;
  bool quoted = false;
  bool closedQuote = false;
  for (int i = 0; i < line.size(); ++i) {
    const QChar ch = line.at(i);
    if (quoted) {
      if (ch == QLatin1Char('"')) {
        if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
          field += ch;
          ++i;
        } else {
          quoted = false;
          closedQuote = true;
        }
      } else {
        field += ch;
      }
    } else if (ch == QLatin1Char(',')) {
      fields.append(field);
      field.clear();
      closedQuote = false;
    } else if (ch == QLatin1Char('"')) {
      if (!field.isEmpty() || closedQuote) return false;
      quoted = true;
    } else {
      if (closedQuote) return false;
      field += ch;
    }
  }
  if (quoted) return false;
  fields.append(field);
  return true;
}

bool parseTime(const QString &date, const QString &time, QDateTime &result)
{
  const QStringList d = date.split('-');
  const QStringList t = time.split(':');
  if (d.size() != 3 || t.size() != 3) return false;
  const QStringList s = t.at(2).split('.');
  if (s.isEmpty() || s.size() > 2 || (s.size() == 2 && (s.at(1).isEmpty() || s.at(1).size() > 3))) return false;
  bool ok[7] = {};
  const int year = d.at(0).toInt(&ok[0]);
  const int month = d.at(1).toInt(&ok[1]);
  const int day = d.at(2).toInt(&ok[2]);
  const int hour = t.at(0).toInt(&ok[3]);
  const int minute = t.at(1).toInt(&ok[4]);
  const int second = s.at(0).toInt(&ok[5]);
  int msec = 0;
  ok[6] = true;
  if (s.size() == 2) msec = s.at(1).leftJustified(3, '0').toInt(&ok[6]);
  for (bool valid : ok) if (!valid) return false;
  const QDate dayValue(year, month, day);
  const QTime timeValue(hour, minute, second, msec);
  if (!dayValue.isValid() || !timeValue.isValid()) return false;
  result = QDateTime(dayValue, timeValue);
  return result.isValid();
}
}

void parseLogCsv(QIODevice &device, LogLoadResult &result)
{
  if (!device.isOpen() || !device.isReadable()) {
    result.error = QObject::tr("The log cannot be read.");
    return;
  }
  const qint64 fileSize = device.size();
  QHash<QString, quint32> formats;
  QDateTime lastValue;
  bool headerSeen = false;
  int numFields = 0;
  while (!device.atEnd()) {
    if (result.cancelled.load()) return;
    QString line = QString::fromUtf8(device.readLine()).trimmed();
    if (!headerSeen && line.startsWith(QChar::ByteOrderMark)) line.remove(0, 1);
    QStringList columns;
    const bool validCsv = splitRecord(line, columns);
    if (!headerSeen) {
      if (!validCsv || columns.size() < 2 || columns.at(0) != QLatin1String("Date") || columns.at(1) != QLatin1String("Time")) {
        result.error = QObject::tr("The log must start with Date,Time.");
        return;
      }
      result.data.headers = QStringList("MSecsSinceEpoch") << columns;
      numFields = columns.size();
      headerSeen = true;
      continue;
    }
    ++result.totalLines;
    QDateTime dt;
    if (!validCsv || columns.size() != numFields || !parseTime(columns.at(0), columns.at(1), dt)) {
      ++result.invalidLines;
      continue;
    }
    if (!lastValue.isValid() || lastValue.secsTo(dt) > 60)
      result.sessionOffsets.append(result.data.rows.size());
    lastValue = dt;
    QVector<QVariant> row;
    QVector<quint32> rowFormats;
    row.reserve(columns.size() + 1);
    rowFormats.reserve(columns.size() + 1);
    row.append(dt.toMSecsSinceEpoch());
    rowFormats.append(0);
    for (int col = 0; col < columns.size(); ++col) {
      bool isNumber = false;
      const double number = col >= 2 ? columns.at(col).toDouble(&isNumber) : 0.0;
      row.append(isNumber ? QVariant(number) : QVariant(columns.at(col)));
      quint32 format = 0;
      if (isNumber && row.last().toString() != columns.at(col)) {
        auto it = formats.constFind(columns.at(col));
        if (it == formats.constEnd()) {
          result.data.formattedNumbers.append(columns.at(col));
          format = static_cast<quint32>(result.data.formattedNumbers.size());
          formats.insert(columns.at(col), format);
        } else {
          format = it.value();
        }
      }
      rowFormats.append(format);
    }
    result.data.rows.append(std::move(row));
    result.data.numericFormats.append(std::move(rowFormats));
    if ((result.totalLines & 1023) == 0 && fileSize > 0)
      result.progress.store(static_cast<int>(device.pos() * 100 / fileSize));
  }
  if (result.data.rows.isEmpty()) result.error = QObject::tr("The log contains no data rows.");
  else result.sessionOffsets.append(result.data.rows.size());
  result.progress.store(100);
}
