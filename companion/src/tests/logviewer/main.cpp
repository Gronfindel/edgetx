/* Copyright (C) EdgeTX. SPDX-License-Identifier: GPL-2.0-only */
#include <QCoreApplication>
#include <gtest/gtest.h>

int main(int argc, char **argv)
{
  QCoreApplication app(argc, argv);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
