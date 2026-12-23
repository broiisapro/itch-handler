#include <gtest/gtest.h>
#include <thread>
TEST(Race, Planted) {
  int count = 0;
  std::thread other([&] { ++count; });
  ++count;
  other.join();
  EXPECT_EQ(count, 2);
}
