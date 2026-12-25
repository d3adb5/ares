/**
 * @file src/ares_protocol.h
 * @brief The version of the stream protocol between Ares and its clients (Athena, Athena-DE).
 *
 * Ares' own additions to GameStream and the Hestia API as one MAJOR.MINOR.PATCH, apart from the releases' versions.
 * MAJOR: a change an older peer cannot ignore. MINOR: an addition an older peer ignores. PATCH: no change on the wire.
 * It gates no addition: each keeps its own key, attribute or parameter. The history of the minors and the rule for a
 * new one: docs/CONTRACTS.md of https://github.com/d3adb5/retroid-client. Clients keep a copy of this number.
 */
#pragma once

#include <array>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace ares_protocol {
  constexpr std::string_view version = "1.6.0";  ///< `protocol` in the capabilities reply's `ares` object
  constexpr const char *launch_parameter = "aresProtocol";  ///< the client's version, on /launch and /resume

  enum class match_e {
    compatible,  ///< the same MAJOR: each side uses what both understand
    update_host,  ///< the client's MAJOR is newer
    update_client,  ///< the client's MAJOR is older
  };

  using numbers_t = std::array<int, 3>;  ///< MAJOR, MINOR, PATCH

  /// Nothing for anything but three decimal numbers joined by dots.
  constexpr std::optional<numbers_t> parse(std::string_view text) {
    numbers_t numbers {};
    const char *at = text.data();
    const char *const end = at + text.size();
    for (std::size_t i = 0; i < numbers.size(); ++i) {
      if (i > 0 && (at == end || *at++ != '.')) {
        return std::nullopt;
      }
      if (at == end || *at < '0' || *at > '9') {
        return std::nullopt;
      }
      const auto [next, error] = std::from_chars(at, end, numbers[i]);
      if (error != std::errc {}) {
        return std::nullopt;
      }
      at = next;
    }
    return at == end ? std::optional {numbers} : std::nullopt;
  }

  constexpr match_e match(const numbers_t &client, const numbers_t &host) {
    if (client[0] == host[0]) {
      return match_e::compatible;
    }
    return client[0] > host[0] ? match_e::update_host : match_e::update_client;
  }

  /// What the log says of a client's announced version; nothing for one that sends none (any other client) or no version.
  inline std::optional<std::string> describe(std::string_view announced) {
    const auto client = parse(announced);
    if (!client) {
      return std::nullopt;
    }
    std::string text = "Client speaks stream protocol " + std::string {announced} + ", Ares " + std::string {version};
    switch (match(*client, parse(version).value())) {
      case match_e::update_host:
        return text + ": incompatible, update Ares";
      case match_e::update_client:
        return text + ": incompatible, update the client";
      case match_e::compatible:
        break;
    }
    return text;
  }
}  // namespace ares_protocol
