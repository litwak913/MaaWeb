#include "crash/crash_format.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

namespace {

using maaweb::crash::LineWriter;
using maaweb::crash::LocalTime;

std::string writer_text(const LineWriter& writer)
{
    return std::string(writer.data(), writer.size());
}

} // namespace

TEST_CASE("固定缓冲写入器格式化数字与十六进制")
{
    char buffer[128];
    LineWriter writer(buffer, sizeof(buffer));
    writer.append_unsigned(0);
    writer.append(' ');
    writer.append_unsigned(42, 4);
    writer.append(' ');
    writer.append_signed(-123);
    writer.append(' ');
    writer.append_signed(std::numeric_limits<std::int64_t>::min());
    writer.append(' ');
    writer.append_hex(0);
    writer.append(' ');
    writer.append_hex(0x2a);
    writer.append(' ');
    writer.append("raw");
    CHECK(writer_text(writer) == "0 0042 -123 -9223372036854775808 0x0 0x2a raw");
    CHECK_FALSE(writer.truncated());
}

TEST_CASE("固定缓冲写入器容量不足时不越界并报告截断")
{
    char buffer[6] = { 'x', 'x', 'x', 'x', 'x', 'x' };
    LineWriter writer(buffer, 4);
    writer.append("abcdef");
    CHECK(writer.size() == 4);
    CHECK(writer.truncated());
    CHECK(std::string(buffer, 4) == "abcd");
    CHECK(buffer[4] == 'x');
    CHECK(buffer[5] == 'x');
}

TEST_CASE("epoch 毫秒换算本地时间并处理负时间")
{
    const LocalTime epoch = maaweb::crash::local_time_from_epoch_ms(0, 0);
    CHECK(epoch.year == 1970);
    CHECK(epoch.month == 1);
    CHECK(epoch.day == 1);
    CHECK(epoch.hour == 0);
    CHECK(epoch.minute == 0);
    CHECK(epoch.second == 0);
    CHECK(epoch.millisecond == 0);

    const LocalTime offset = maaweb::crash::local_time_from_epoch_ms(0, 8LL * 3600);
    CHECK(offset.year == 1970);
    CHECK(offset.month == 1);
    CHECK(offset.day == 1);
    CHECK(offset.hour == 8);

    const LocalTime before_epoch = maaweb::crash::local_time_from_epoch_ms(-1, 0);
    CHECK(before_epoch.year == 1969);
    CHECK(before_epoch.month == 12);
    CHECK(before_epoch.day == 31);
    CHECK(before_epoch.hour == 23);
    CHECK(before_epoch.minute == 59);
    CHECK(before_epoch.second == 59);
    CHECK(before_epoch.millisecond == 999);
}

TEST_CASE("时间戳格式与现有崩溃日志一致")
{
    LocalTime time;
    time.year = 2027;
    time.month = 1;
    time.day = 2;
    time.hour = 3;
    time.minute = 4;
    time.second = 5;
    time.millisecond = 6;

    char buffer[64];
    LineWriter writer(buffer, sizeof(buffer));
    writer.append_timestamp(time);
    CHECK(writer_text(writer) == "[2027-01-02 03:04:05.006] ");
}
