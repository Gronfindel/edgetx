#include <gtest/gtest.h>
#include "logsdialog.h"

TEST(LogData, RetainsNumericTypeAndSourceFormatting)
{
  LogData log;
  log.headers = {"MSecsSinceEpoch", "Date", "Time", "Voltage", "GPS"};
  log.rows.append({QVariant(qint64(1000)), QVariant("2024-01-01"),
                   QVariant("00:00:01.000"), QVariant(7.8), QVariant("50.1 30.1")});
  log.formattedNumbers.append("7.80");
  log.numericFormats.append({0, 0, 0, 1, 0});

  EXPECT_EQ(log.rows.at(0).at(0).metaType().id(), QMetaType::LongLong);
  EXPECT_EQ(log.rows.at(0).at(3).metaType().id(), QMetaType::Double);
  EXPECT_DOUBLE_EQ(log.rows.at(0).at(3).toDouble(), 7.8);
  EXPECT_EQ(log.text(1, 3), QStringLiteral("7.80"));
  EXPECT_EQ(log.text(1, 4), QStringLiteral("50.1 30.1"));
}

TEST(LogTableModel, ExposesHeadersAndValuesAndCanReset)
{
  LogData log;
  log.headers = {"MSecsSinceEpoch", "Date", "Time", "Voltage"};
  log.rows.append({QVariant(qint64(1000)), QVariant("2024-01-01"),
                   QVariant("00:00:01.000"), QVariant(7.8)});
  log.formattedNumbers.append("7.80");
  log.numericFormats.append({0, 0, 0, 1});
  LogTableModel model;
  model.setLog(&log);
  EXPECT_EQ(model.rowCount(), 1);
  EXPECT_EQ(model.columnCount(), 4);
  EXPECT_EQ(model.headerData(3, Qt::Horizontal).toString(), QStringLiteral("Voltage"));
  EXPECT_EQ(model.data(model.index(0, 3)).toString(), QStringLiteral("7.80"));
  model.setLog(nullptr);
  EXPECT_EQ(model.rowCount(), 0);
  EXPECT_EQ(model.columnCount(), 0);
}
