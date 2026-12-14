/* Copyright (C) EdgeTX. SPDX-License-Identifier: GPL-2.0-only */
#include <gtest/gtest.h>
#include <QBuffer>
#include "logcsv.h"

namespace {
void parse(const QByteArray &bytes, LogLoadResult &result)
{
  QBuffer buffer;
  buffer.setData(bytes);
  if (!buffer.open(QIODevice::ReadOnly)) return;
  parseLogCsv(buffer, result);
}
}

TEST(LogCsv, ParsesTypedValuesAndPreservesFormatting)
{
  LogLoadResult result;
  parse("Date,Time,Voltage,GPS,Mode\n"
        "2024-06-01,10:00:00.100,7.80,50.1 30.1,ARM\n"
        "2024-06-01,10:00:00.200,7.80,50.2 30.2,DISARM\n", result);
  ASSERT_TRUE(result.error.isEmpty());
  ASSERT_EQ(result.data.rows.size(), 2);
  EXPECT_EQ(result.totalLines, 2);
  EXPECT_EQ(result.invalidLines, 0);
  EXPECT_EQ(result.data.headers.at(3), QStringLiteral("Voltage"));
  EXPECT_EQ(result.data.rows.at(0).at(0).metaType().id(), QMetaType::LongLong);
  EXPECT_EQ(result.data.rows.at(0).at(3).metaType().id(), QMetaType::Double);
  EXPECT_DOUBLE_EQ(result.data.rows.at(0).at(3).toDouble(), 7.8);
  EXPECT_EQ(result.data.text(1, 3), QStringLiteral("7.80"));
  EXPECT_EQ(result.data.text(1, 4), QStringLiteral("50.1 30.1"));
  EXPECT_EQ(result.data.formattedNumbers.size(), 1);
  EXPECT_EQ(result.sessionOffsets, QVector<int>({0, 2}));
  EXPECT_EQ(result.progress.load(), 100);
}

TEST(LogCsv, SeparatesSessionsAfterMoreThanSixtySeconds)
{
  LogLoadResult result;
  parse("Date,Time,V\n2024-01-01,00:00:00,1\n"
        "2024-01-01,00:01:00,2\n2024-01-01,00:02:01,3\n", result);
  ASSERT_TRUE(result.error.isEmpty());
  EXPECT_EQ(result.sessionOffsets, QVector<int>({0, 2, 3}));
}

TEST(LogCsv, SkipsIncompleteAndInvalidRows)
{
  LogLoadResult result;
  parse("Date,Time,V\n2024-01-01,00:00:00,1\n"
        "2024-01-01,00:00:01\n"
        "2024-01-01,00:00:02,1,extra\n"
        "2024-02-30,00:00:03,1\n"
        "2024-01-01,25:00:03,1\n"
        "bad,00:00:03,1\n"
        "2024-01-01,00:00:04,2\n", result);
  EXPECT_TRUE(result.error.isEmpty());
  EXPECT_EQ(result.totalLines, 7);
  EXPECT_EQ(result.invalidLines, 5);
  EXPECT_EQ(result.data.rows.size(), 2);
}

TEST(LogCsv, KeepsEmptyAndNonNumericValuesAsText)
{
  LogLoadResult result;
  parse("Date,Time,A,B,C\n2024-01-01,00:00:00,,text,0\n", result);
  ASSERT_TRUE(result.error.isEmpty());
  ASSERT_EQ(result.data.rows.size(), 1);
  EXPECT_TRUE(result.data.rows.at(0).at(3).toString().isEmpty());
  EXPECT_EQ(result.data.rows.at(0).at(4).toString(), QStringLiteral("text"));
  EXPECT_EQ(result.data.rows.at(0).at(5).metaType().id(), QMetaType::Double);
}

TEST(LogCsv, RejectsInvalidHeaderAndEmptyFiles)
{
  LogLoadResult empty;
  parse("", empty);
  EXPECT_FALSE(empty.error.isEmpty());
  LogLoadResult wrong;
  parse("Date,Timestamp,V\n2024-01-01,00:00:00,1\n", wrong);
  EXPECT_FALSE(wrong.error.isEmpty());
  LogLoadResult headerOnly;
  parse("Date,Time,V\n", headerOnly);
  EXPECT_FALSE(headerOnly.error.isEmpty());
}

TEST(LogCsv, HandlesUtf8BomAndQuotedFields)
{
  LogLoadResult result;
  parse("\xef\xbb\xbf" "Date,Time,Note,Voltage\r\n"
        "2024-01-01,00:00:00,\"hello, \"\"world\"\"\",7.80\r\n", result);
  ASSERT_TRUE(result.error.isEmpty());
  ASSERT_EQ(result.data.rows.size(), 1);
  EXPECT_EQ(result.data.text(1, 3), QStringLiteral("hello, \"world\""));
  EXPECT_EQ(result.data.text(1, 4), QStringLiteral("7.80"));
}

TEST(LogCsv, SkipsMalformedQuotes)
{
  LogLoadResult result;
  parse("Date,Time,Note\n2024-01-01,00:00:00,\"unterminated\n"
        "2024-01-01,00:00:01,\"quoted\"garbage\n"
        "2024-01-01,00:00:02,ok\n", result);
  EXPECT_TRUE(result.error.isEmpty());
  EXPECT_EQ(result.invalidLines, 2);
  EXPECT_EQ(result.data.rows.size(), 1);
}

TEST(LogCsv, ScalesFractionalSecondsAndRejectsBadFractions)
{
  LogLoadResult result;
  parse("Date,Time,V\n2024-01-01,00:00:00.1,1\n"
        "2024-01-01,00:00:00.12,2\n2024-01-01,00:00:00.123,3\n"
        "2024-01-01,00:00:00.,4\n2024-01-01,00:00:00.1234,5\n", result);
  ASSERT_TRUE(result.error.isEmpty());
  ASSERT_EQ(result.data.rows.size(), 3);
  EXPECT_EQ(result.data.rows.at(1).at(0).toLongLong() - result.data.rows.at(0).at(0).toLongLong(), 20);
  EXPECT_EQ(result.data.rows.at(2).at(0).toLongLong() - result.data.rows.at(0).at(0).toLongLong(), 23);
  EXPECT_EQ(result.invalidLines, 2);
}

TEST(LogCsv, StopsBeforeReadingWhenCancelled)
{
  LogLoadResult result;
  result.cancelled.store(true);
  parse("Date,Time,V\n2024-01-01,00:00:00,1\n", result);
  EXPECT_TRUE(result.cancelled.load());
  EXPECT_TRUE(result.data.rows.isEmpty());
  EXPECT_TRUE(result.data.headers.isEmpty());
}

TEST(LogCsv, ReportsClosedDevice)
{
  QBuffer buffer;
  LogLoadResult result;
  parseLogCsv(buffer, result);
  EXPECT_FALSE(result.error.isEmpty());
}
