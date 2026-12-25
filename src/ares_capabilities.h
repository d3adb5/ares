/**
 * @file src/ares_capabilities.h
 * @brief What Ares adds to the Hestia protocol, as the `ares` object of the capabilities reply.
 *
 * Each key is the version of an addition; a client takes a missing key, or a missing object, as "not offered".
 * `protocol` is the version of them all together (ares_protocol.h).
 */
#pragma once

#include "ares_protocol.h"
#include "stream_curtain.h"
#include "stream_pause.h"

#include <nlohmann/json.hpp>

namespace ares_capabilities {
  constexpr int version = 1;  ///< of the object itself
  constexpr int steam_library = 1;  ///< "steam-library" game lists in apps.json

  inline nlohmann::json json() {
    return {
      {"version", version},
      {"protocol", ares_protocol::version},
      {"stream_pause", stream_pause::version},
      {"stream_curtain", stream_curtain::version},
#ifdef __linux__
      {"steam_library", steam_library},
#endif
    };
  }
}  // namespace ares_capabilities
