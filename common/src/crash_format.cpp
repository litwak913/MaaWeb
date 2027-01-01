#include "crash/crash_format.h"

#include <cstddef>
#include <cstdint>

namespace maaweb::crash {

LocalTime local_time_from_epoch_ms(std::int64_t epoch_ms, std::int64_t utc_offset_seconds) noexcept
{
    const std::int64_t local_ms = epoch_ms + utc_offset_seconds * 1000;
    std::int64_t total_seconds = local_ms / 1000;
    int millis = static_cast<int>(local_ms % 1000);
    if (millis < 0) {
        millis += 1000;
        --total_seconds;
    }
    std::int64_t days = total_seconds / 86400;
    std::int64_t second_of_day = total_seconds % 86400;
    if (second_of_day < 0) {
        second_of_day += 86400;
        --days;
    }

    // Howard Hinnant civil_from_days：把自 1970-01-01 起的天数转为公历年月日。
    const std::int64_t z = days + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t year = static_cast<std::int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1;
    const unsigned month = mp < 10 ? mp + 3 : mp - 9;
    const std::int64_t civil_year = year + (month <= 2 ? 1 : 0);

    LocalTime result;
    result.year = civil_year;
    result.month = month;
    result.day = day;
    result.hour = static_cast<unsigned>(second_of_day / 3600);
    result.minute = static_cast<unsigned>((second_of_day % 3600) / 60);
    result.second = static_cast<unsigned>(second_of_day % 60);
    result.millisecond = static_cast<unsigned>(millis);
    return result;
}

LineWriter::LineWriter(char* buffer, std::size_t capacity) noexcept
    : buffer_(buffer)
    , capacity_(buffer != nullptr ? capacity : 0)
{
}

void LineWriter::append_bytes(const char* data, std::size_t size) noexcept
{
    const std::size_t available = capacity_ - size_;
    if (size > available) {
        size = available;
        truncated_ = true;
    }
    for (std::size_t i = 0; i < size; ++i) {
        buffer_[size_ + i] = data[i];
    }
    size_ += size;
}

void LineWriter::append(char value) noexcept
{
    if (size_ >= capacity_) {
        truncated_ = true;
        return;
    }
    buffer_[size_++] = value;
}

void LineWriter::append(const char* text) noexcept
{
    if (text == nullptr) {
        return;
    }
    std::size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    append_bytes(text, length);
}

void LineWriter::append_unsigned(std::uint64_t value, std::size_t min_width) noexcept
{
    char digits[20];
    std::size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    for (std::size_t i = count; i < min_width; ++i) {
        append('0');
    }
    while (count > 0) {
        append(digits[--count]);
    }
}

void LineWriter::append_signed(std::int64_t value) noexcept
{
    if (value < 0) {
        append('-');
        const std::uint64_t magnitude
            = static_cast<std::uint64_t>(-(value + 1)) + static_cast<std::uint64_t>(1);
        append_unsigned(magnitude);
        return;
    }
    append_unsigned(static_cast<std::uint64_t>(value));
}

void LineWriter::append_hex(std::uint64_t value) noexcept
{
    static constexpr char kHex[] = "0123456789abcdef";
    append('0');
    append('x');
    if (value == 0) {
        append('0');
        return;
    }
    char digits[2 * sizeof(std::uint64_t)];
    std::size_t count = 0;
    while (value != 0) {
        digits[count++] = kHex[value % 16];
        value /= 16;
    }
    while (count > 0) {
        append(digits[--count]);
    }
}

void LineWriter::append_timestamp(const LocalTime& time) noexcept
{
    append('[');
    append_unsigned(static_cast<std::uint64_t>(time.year), 4);
    append('-');
    append_unsigned(time.month, 2);
    append('-');
    append_unsigned(time.day, 2);
    append(' ');
    append_unsigned(time.hour, 2);
    append(':');
    append_unsigned(time.minute, 2);
    append(':');
    append_unsigned(time.second, 2);
    append('.');
    append_unsigned(time.millisecond, 3);
    append(']');
    append(' ');
}

} // namespace maaweb::crash
