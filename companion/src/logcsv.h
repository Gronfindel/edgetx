/* Copyright (C) EdgeTX. SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#include <QtCore>
#include <atomic>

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

// Device must be open for reading. Work and result are owned by the caller.
void parseLogCsv(QIODevice &device, LogLoadResult &result);
