#ifndef CSVNUMBER_H
#define CSVNUMBER_H

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>

namespace Csv {

// Exact decimal ordering for trimmed cells, including IDs beyond double's
// precision. Store the magnitude as 0.<digits> times 10^order.
class Number {
public:
  explicit Number(std::u16string_view text) {
    // Leave room for exponent arithmetic even on a very long input.
    if (text.size() > std::numeric_limits<int>::max())
      return;

    const int sign = readSign(text);
    bool fraction = false;
    for (; !text.empty(); text.remove_prefix(1)) {
      const char16_t c = text.front();
      if (c == u'e' || c == u'E')
        break;
      if (c == u'.' && !fraction) {
        fraction = true;
        continue;
      }
      if (c < u'0' || c > u'9')
        return;
      m_digits.push_back(static_cast<char>(c));
      if (!fraction)
        ++m_order;
    }
    if (m_digits.empty())
      return;

    if (!text.empty()) {
      text.remove_prefix(1);
      const int exponentSign = readSign(text);
      if (text.empty())
        return;
      int exponent = 0;
      for (char16_t c : text) {
        if (c < u'0' || c > u'9')
          return;
        exponent = exponent * 10 + (c - u'0');
        if (exponent > 1000000)
          return;
      }
      m_order += exponentSign * exponent;
    }

    m_valid = true;
    const auto first = m_digits.find_first_not_of('0');
    if (first == std::string::npos)
      return; // All spellings of zero compare equal.
    m_sign = sign;
    m_order -= static_cast<std::int64_t>(first);
    m_digits.erase(0, first);
    m_digits.erase(m_digits.find_last_not_of('0') + 1);
  }

  bool isValid() const { return m_valid; }

  bool operator<(const Number &other) const {
    if (!m_valid || !other.m_valid)
      return !m_valid && other.m_valid;
    if (m_sign != other.m_sign)
      return m_sign < other.m_sign;
    if (m_sign == 0)
      return false;
    const auto a = std::tie(m_order, m_digits);
    const auto b = std::tie(other.m_order, other.m_digits);
    return m_sign < 0 ? b < a : a < b;
  }

private:
  static int readSign(std::u16string_view &text) {
    if (text.empty() || (text.front() != u'+' && text.front() != u'-'))
      return 1;
    const int sign = text.front() == u'-' ? -1 : 1;
    text.remove_prefix(1);
    return sign;
  }

  std::string m_digits;
  std::int64_t m_order = 0;
  int m_sign = 0;
  bool m_valid = false;
};

} // namespace Csv

#endif
