/**
 * @file src/platform/linux/gamescope_stream.cpp
 * @brief Zero-copy capture from a Gamescope running `--backend ares`.
 *
 * Gamescope composites into a pool of dma-bufs it shares over a Unix socket
 * (ares_stream_v1.h) and sends a fence with each frame. VA-API encodes the
 * buffers as they are; NVENC gets them through the EGL import into CUDA that
 * a Hermes-KMS capture on NVIDIA uses. Their colour (SDR, or PQ/BT.2020 with
 * HDR metadata) is the same snapshot type.
 */
#include "gamescope_stream.h"

#include "graphics.h"
#include "hermes_kms_color.h"
#include "ares_stream_v1.h"
#include "cuda.h"
#include "misc.h"
#include "src/config.h"
#include "src/logging.h"
#include "src/video.h"
#include "vaapi.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <deque>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <limits>
#include <map>
#include <optional>
#include <thread>
#include <poll.h>
#include <sys/socket.h>
#include <sys/sysmacros.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

using namespace std::literals;

namespace platf::gamescope_stream {
  namespace {
    std::mutex sessions_mutex;
    std::map<std::string, std::shared_ptr<session_t>> sessions;

    // Enough for capture, the encoder's mailbox and one being imported.
    constexpr std::uint32_t pool_slots = 4;

    namespace color = VDISPLAY::hermes_kms;

    color::color_t make_color(bool pq) {
      color::color_t result;
      result.flags = color::color_valid | color::color_rgb_full_range;
      if (pq) {
        result.flags |= color::color_hdr_valid;
        result.colorspace = color::colorspace_bt2020_rgb;
        result.eotf = 2;  // SMPTE ST 2084
      }
      return result;
    }

    color::color_t color_of(const ares_server_frame &frame) {
      auto result = make_color(frame.transfer == ARES_TRANSFER_PQ && frame.primaries == ARES_PRIMARIES_BT2020);
      if (result.pq() && (frame.flags & ARES_FRAME_FLAG_HDR)) {
        for (int i = 0; i < 3; ++i) {
          result.primaries[i] = {frame.hdr_display_primaries_x[i], frame.hdr_display_primaries_y[i]};
        }
        result.white_point = {frame.hdr_white_point_x, frame.hdr_white_point_y};
        result.max_luminance = frame.hdr_max_display_mastering_luminance;
        result.min_luminance = frame.hdr_min_display_mastering_luminance;
        result.max_cll = frame.hdr_max_cll;
        result.max_fall = frame.hdr_max_fall;
      }
      return result;
    }

    template<typename T>
    T make_message(std::uint16_t type) {
      T message {};
      message.hdr.type = type;
      message.hdr.size = sizeof(T);
      return message;
    }

    bool poll_fd(int fd, short events, int timeout_ms) {
      pollfd entry {fd, events, 0};
      for (;;) {
        const int result = ::poll(&entry, 1, timeout_ms);
        if (result >= 0) {
          return result > 0;
        }
        if (errno != EINTR) {
          return false;
        }
      }
    }

    /** A slot the client owns until the image reading it is done with. */
    struct lease_t {
      std::shared_ptr<img_t> image;
      std::uint64_t sequence;
      std::uint32_t pool_id;
      std::uint32_t slot;
    };

    struct slot_t {
      file_t fd;
      std::uint32_t offset {};
      std::uint32_t pitch {};
    };

    struct frame_message_t {
      ares_server_frame message;
      file_t fence;
    };

    class stream_display_t final: public display_t {
    public:
      ~stream_display_t() override {
        leases.clear();
        if (session) {
          session->detach(connection.el);
        }
      }

      bool init(mem_type_e memory, const video::config_t &config) {
        mem_type = memory;
        probe_only = config.encoder_probe;
        hdr = config.dynamicRange != 0;

        if (memory == mem_type_e::vaapi) {
          encode_render_fd.el = open_encode_render_node();
          if (encode_render_fd.el < 0 || !va::validate(encode_render_fd.el)) {
            BOOST_LOG(::error) << "Gamescope stream capture: no VA-API GPU to encode on";
            return false;
          }
        }
#ifdef ARES_BUILD_CUDA
        else if (memory == mem_type_e::cuda) {
          // Only to tell whether Gamescope composites on this GPU: the CUDA device opens its own.
          encode_render_fd.el = open_encode_render_node(true);
          if (encode_render_fd.el < 0) {
            BOOST_LOG(::error) << "Gamescope stream capture: no GPU to encode on with NVENC";
            return false;
          }
        }
#endif
        else {
          BOOST_LOG(::error) << "Gamescope stream capture needs a VA-API or NVENC encoder";
          return false;
        }

        // A client can ask for its panel's real rate, which is seldom a whole number.
        refresh_mhz = config.encodingFramerate > 1000 ? static_cast<std::uint32_t>(config.encodingFramerate) : 0;

        if (!connect_socket(config.gamescope_stream_socket) || !read_hello()) {
          return false;
        }
        // A probe only asks what a stream would get. Closing before HELLO leaves the
        // current stream and the HDR offered to games alone.
        if (probe_only) {
          return true;
        }
        if (!configure() || !read_first_frame()) {
          return false;
        }
        session = session_for(config.gamescope_stream_socket);
        session->attach(connection.el);

        BOOST_LOG(info) << "Gamescope stream capture: " << width << 'x' << height << (color.pq() ? " HDR" : "")
                        << " on " << config.gamescope_stream_socket;
        return true;
      }

      bool is_hdr() override {
        return color.pq();
      }

      bool get_hdr_metadata(SS_HDR_METADATA &metadata) override {
        return color.copy_hdr_metadata(metadata);
      }

      std::shared_ptr<img_t> alloc_img() override {
        auto image = std::make_shared<egl::img_descriptor_t>();
        image->width = width;
        image->height = height;
        image->serial = std::numeric_limits<decltype(image->serial)>::max();
        image->data = nullptr;
        image->pixel_pitch = 4;
        image->sequence = 0;
        std::fill_n(image->sd.fds, 4, -1);
        return image;
      }

      int dummy_img(img_t *) override {
        // A zero sequence number marks a dummy.
        return 0;
      }

      std::unique_ptr<avcodec_encode_device_t> make_avcodec_encode_device(pix_fmt_e) override {
#ifdef ARES_BUILD_CUDA
        if (mem_type == mem_type_e::cuda) {
          return cuda::make_stream_encode_device(width, height, converted);
        }
#endif
        return va::make_stream_encode_device(width, height, dup(encode_render_fd.el), converted);
      }

      capture_e capture(const push_captured_image_cb_t &push, const pull_free_image_cb_t &pull, bool *) override {
        if (probe_only) {
          return capture_e::error;
        }

        // Gamescope paints only for a change, and a static scene would hold back
        // both the pool and the first frame.
        auto request = make_message<ares_client_request_frame>(ARES_CLIENT_REQUEST_FRAME);
        if (!send_message(&request, sizeof(request))) {
          return capture_e::error;
        }

        bool timed_out = false;
        for (;;) {
          const auto leased = leases.size();
          release_finished();
          if (timed_out && leases.size() < leased) {
            BOOST_LOG(debug) << "Gamescope stream capture: " << ++late_releases << " slots released on a timeout, not an event";
          }
          timed_out = false;

          // Gamescope exits with its app. Ending capture now would drop the client with an error before
          // the session's process watch tells it the app finished, so stay until that happens.
          if (gamescope_gone) {
            if (std::chrono::steady_clock::now() - *gamescope_gone > 5s) {
              BOOST_LOG(::error) << "Gamescope stream capture: Gamescope closed the connection";
              return capture_e::error;
            }
            std::this_thread::sleep_for(50ms);
            if (!push(nullptr, false)) {
              return capture_e::ok;
            }
            continue;
          }

          // The next release is near once the encoder is past a slot; nothing wakes this otherwise.
          const auto reading = converted->load();
          const bool releasing = std::ranges::any_of(leases, [&](const lease_t &lease) {
            return lease.sequence != reading;
          });
          if (poll_events && converted->wake >= 0) {
            // A lease ends with the encoder starting another picture, then its buffer's fences: wait for those.
            std::vector<pollfd> fds {{connection.el, POLLIN, 0}, {converted->wake, POLLIN, 0}};
            for (const auto &lease : leases) {
              if (lease.sequence != reading && lease.image.use_count() <= 2 && lease.pool_id == current_pool && lease.slot < slots.size()) {
                fds.push_back({slots[lease.slot].fd.el, POLLOUT, 0});
              }
            }
            const int ready = ::poll(fds.data(), fds.size(), 100);
            if (fds[1].revents & POLLIN) {
              std::uint64_t count;
              (void) !read(converted->wake, &count, sizeof(count));
            }
            if (!(fds[0].revents & (POLLIN | POLLHUP | POLLERR))) {
              request_lifted_picture();
              timed_out = ready == 0;
              if (ready <= 0 && !push(nullptr, false)) {
                return capture_e::ok;
              }
              continue;
            }
          } else if (!poll_fd(connection.el, POLLIN, releasing ? 1 : 100)) {
            request_lifted_picture();
            if (!push(nullptr, false)) {
              return capture_e::ok;
            }
            continue;
          }

          std::optional<frame_message_t> frame;
          if (const auto status = read_message(frame)) {
            return *status;
          }
          if (frame) {
            if (const auto status = on_frame(frame->message, std::move(frame->fence), push, pull)) {
              return *status;
            }
          }
        }
      }

    private:
      // Gamescope paints only for a change, so a curtain lifting over a still picture brings no frame: ask, once.
      void request_lifted_picture() {
        if (!curtain_drawn) {
          return;
        }
        if (session->curtain_hides(std::chrono::steady_clock::now())) {
          lift_requested = false;
        } else if (!lift_requested) {
          auto request = make_message<ares_client_request_frame>(ARES_CLIENT_REQUEST_FRAME);
          lift_requested = send_message(&request, sizeof(request));
        }
      }

      bool connect_socket(const std::string &path) {
        socket_path = path;
        sockaddr_un address {};
        address.sun_family = AF_UNIX;
        if (path.empty() || path.size() >= sizeof(address.sun_path)) {
          BOOST_LOG(::error) << "Gamescope stream capture: bad socket path [" << path << ']';
          return false;
        }
        std::memcpy(address.sun_path, path.c_str(), path.size());

        connection.el = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        if (connection.el < 0 ||
            ::connect(connection.el, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
          BOOST_LOG(::error) << "Gamescope stream capture: cannot connect to " << path << ": " << std::strerror(errno);
          return false;
        }

        // A stuck Gamescope must not hold the input or capture thread for long.
        timeval timeout {0, 100'000};
        ::setsockopt(connection.el, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        return true;
      }

      bool read_hello() {
        ares_server_hello hello {};
        if (!poll_fd(connection.el, POLLIN, 2000) ||
            ::recv(connection.el, &hello, sizeof(hello), 0) != static_cast<ssize_t>(sizeof(hello)) ||
            hello.hdr.type != ARES_SERVER_HELLO) {
          BOOST_LOG(::error) << "Gamescope stream capture: no greeting from Gamescope";
          return false;
        }
        if (hello.version_major != ARES_STREAM_VERSION_MAJOR) {
          BOOST_LOG(::error) << "Gamescope stream capture: protocol " << hello.version_major << ", expected "
                             << ARES_STREAM_VERSION_MAJOR;
          return false;
        }
        width = env_width = static_cast<int>(hello.width);
        height = env_height = static_cast<int>(hello.height);
        offset_x = offset_y = 0;

        struct stat render_stat {};
        if (hello.render_dev_major && ::fstat(encode_render_fd.el, &render_stat) == 0 &&
            (major(render_stat.st_rdev) != hello.render_dev_major || minor(render_stat.st_rdev) != hello.render_dev_minor)) {
          BOOST_LOG(warning) << "Gamescope composites on a different GPU than Ares encodes on; frames will cross devices";
        }
        // Zero from a 1.0 Gamescope, which offers HDR only once configured.
        hello_pq = hello.state_flags & ARES_STATE_HDR_ACTIVE;
        game_input_held = hello.state_flags & ARES_STATE_GAME_INPUT_HELD;
        color = make_color(hello_pq);
        return true;
      }

      bool configure() {
        auto client_hello = make_message<ares_client_hello>(ARES_CLIENT_HELLO);
        client_hello.version_major = ARES_STREAM_VERSION_MAJOR;
        client_hello.version_minor = ARES_STREAM_VERSION_MINOR;
        std::strncpy(client_hello.client_name, "ares", sizeof(client_hello.client_name) - 1);
        if (!send_message(&client_hello, sizeof(client_hello))) {
          return false;
        }

        // PQ needs ten bits; 8-bit stays second, for a GPU that cannot export them.
        std::vector<ares_format_modifier> formats;
        for (const std::uint32_t fourcc : {DRM_FORMAT_XBGR2101010, DRM_FORMAT_XRGB8888}) {
          if (fourcc == DRM_FORMAT_XBGR2101010 && !hdr) {
            continue;
          }
          for (const auto modifier : modifiers_for(fourcc)) {
            if (formats.size() < ARES_MAX_FORMATS) {
              formats.push_back({fourcc, 0, modifier});
            }
          }
        }

        ares_client_configure configure {};
        configure.hdr.type = ARES_CLIENT_CONFIGURE;
        configure.hdr.size = sizeof(configure) + formats.size() * sizeof(ares_format_modifier);
        configure.refresh_mhz = refresh_mhz;
        configure.slot_count = pool_slots;
        configure.flags = hdr ? ARES_CONFIGURE_HDR : 0;
        // The client's panel, so its HDR metadata and the EDID games read ask for no tone mapping; zero
        // leaves Gamescope's defaults.
        if (const auto client = session_for(socket_path)->client_display(); client.known()) {
          configure.hdr_max_luminance = client.max_luminance;
          configure.hdr_max_frame_average = client.max_frame_average;
          configure.hdr_min_luminance = client.min_luminance;
        }
        configure.num_formats = static_cast<std::uint32_t>(formats.size());

        std::vector<std::uint8_t> request(configure.hdr.size);
        std::memcpy(request.data(), &configure, sizeof(configure));
        std::memcpy(request.data() + sizeof(configure), formats.data(), formats.size() * sizeof(ares_format_modifier));
        return send_message(request.data(), request.size());
      }

      /**
       * The layouts to offer Gamescope for a format, best first. VA-API takes linear: every GPU's
       * EGL imports it, and Gamescope only writes it once. NVENC takes what the EGL behind its CUDA
       * device imports as a 2D texture, tiled layouts first: those are the GPU's own, which it
       * composites into and samples from fastest. NVIDIA's EGL lists linear as external-only, so
       * there it is not offered at all; linear is left only for when EGL cannot be asked.
       */
      std::vector<std::uint64_t> modifiers_for(std::uint32_t fourcc) const {
#ifdef ARES_BUILD_CUDA
        if (mem_type == mem_type_e::cuda) {
          auto modifiers = cuda::importable_modifiers(fourcc);
          std::ranges::stable_partition(modifiers, [](std::uint64_t modifier) {
            return modifier != DRM_FORMAT_MOD_LINEAR;
          });
          if (!modifiers.empty()) {
            return modifiers;
          }
        }
#endif
        return {DRM_FORMAT_MOD_LINEAR};
      }

      /**
       * The encoder is built for the colour of the first frame. One painted before Gamescope took this
       * CONFIGURE can still have the old colour, so wait briefly for one that matches the request.
       */
      bool read_first_frame() {
        const auto deadline = std::chrono::steady_clock::now() + 1s;
        bool seen = false;
        for (auto now = std::chrono::steady_clock::now(); now < deadline; now = std::chrono::steady_clock::now()) {
          const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
          if (!poll_fd(connection.el, POLLIN, static_cast<int>(left) + 1)) {
            break;
          }
          std::optional<frame_message_t> frame;
          if (read_message(frame) || gamescope_gone) {
            BOOST_LOG(::error) << "Gamescope stream capture: no first frame";
            return false;
          }
          if (!frame) {
            continue;
          }
          seen = true;
          color = color_of(frame->message);
          release(frame->message.pool_id, frame->message.slot);
          if (color.pq() == hdr) {
            return true;
          }
          auto request = make_message<ares_client_request_frame>(ARES_CLIENT_REQUEST_FRAME);
          send_message(&request, sizeof(request));
        }
        if (!seen) {
          // Nothing painted yet: guess from HELLO; a different first frame rebuilds capture.
          color = make_color(hdr && hello_pq);
        }
        return true;
      }

      bool send_message(const void *message, std::size_t size) {
        const auto sent = ::send(connection.el, message, size, MSG_NOSIGNAL);
        if (sent != static_cast<ssize_t>(size)) {
          BOOST_LOG(::error) << "Gamescope stream capture: send failed: " << std::strerror(errno);
          return false;
        }
        return true;
      }

      // Nothing to report means keep capturing. A FRAME is handed back in frame.
      std::optional<capture_e> read_message(std::optional<frame_message_t> &frame) {
        std::array<std::uint8_t, ARES_MAX_MESSAGE_SIZE> data;
        std::array<char, CMSG_SPACE(sizeof(int))> control;
        iovec io {data.data(), data.size()};
        msghdr message {};
        message.msg_iov = &io;
        message.msg_iovlen = 1;
        message.msg_control = control.data();
        message.msg_controllen = control.size();

        const auto size = ::recvmsg(connection.el, &message, MSG_CMSG_CLOEXEC);
        if (size <= 0) {
          BOOST_LOG(info) << "Gamescope stream capture: Gamescope closed the connection";
          gamescope_gone = std::chrono::steady_clock::now();
          return std::nullopt;
        }

        file_t received;
        for (auto *header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
          if (header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS) {
            int fd;
            std::memcpy(&fd, CMSG_DATA(header), sizeof(fd));
            received.el = fd;
          }
        }

        if (static_cast<std::size_t>(size) < sizeof(ares_msg_header)) {
          return capture_e::error;
        }
        ares_msg_header header;
        std::memcpy(&header, data.data(), sizeof(header));

        const auto view = [&]<typename T>(T &out) {
          if (static_cast<std::size_t>(size) < sizeof(T)) {
            return false;
          }
          std::memcpy(&out, data.data(), sizeof(T));
          return true;
        };

        switch (header.type) {
          case ARES_SERVER_POOL: {
            ares_server_pool pool;
            if (!view(pool)) {
              return capture_e::error;
            }
            if (static_cast<int>(pool.width) != width || static_cast<int>(pool.height) != height) {
              return capture_e::reinit;
            }
            current_pool = pool.pool_id;
            fourcc = pool.drm_format;
            modifier = pool.modifier;
            slots.clear();
            slots.resize(pool.slot_count);
            return std::nullopt;
          }
          case ARES_SERVER_BUFFER: {
            ares_server_buffer buffer;
            if (!view(buffer) || buffer.pool_id != current_pool || buffer.slot >= slots.size() || received.el < 0) {
              return capture_e::error;
            }
            slots[buffer.slot] = {std::move(received), buffer.offsets[0], buffer.strides[0]};
            return std::nullopt;
          }
          case ARES_SERVER_FRAME: {
            ares_server_frame message;
            if (!view(message)) {
              return capture_e::error;
            }
            frame.emplace(message, std::move(received));
            return std::nullopt;
          }
          case ARES_SERVER_STATE: {
            ares_server_state state;
            if (!view(state)) {
              return capture_e::error;
            }
            const bool held = state.flags & ARES_STATE_GAME_INPUT_HELD;
            if (held != game_input_held) {
              BOOST_LOG(info) << "Gamescope stream capture: Steam " << (held ? "took the game's input" : "gave the game its input back");
              game_input_held = held;
              if (!held && session) {
                session->input_returned();
              }
            }
            return std::nullopt;
          }
          case ARES_SERVER_ERROR: {
            ares_server_error error;
            if (!view(error)) {
              return capture_e::error;
            }
            error.message[sizeof(error.message) - 1] = '\0';
            BOOST_LOG(::error) << "Gamescope stream capture: " << error.message;
            return error.fatal ? std::optional {capture_e::error} : std::nullopt;
          }
          default:
            return std::nullopt;
        }
      }

      std::optional<capture_e> on_frame(const ares_server_frame &frame, file_t fence, const push_captured_image_cb_t &push, const pull_free_image_cb_t &pull) {
        if (frame.pool_id != current_pool || frame.slot >= slots.size() || slots[frame.slot].fd.el < 0) {
          return capture_e::error;
        }

        // A display's colour is fixed, as its encoder and the client's HDR state were set up for it.
        if (!(color_of(frame) == color)) {
          BOOST_LOG(info) << "Gamescope stream capture: the frames' colour changed";
          release(frame.pool_id, frame.slot);
          return capture_e::reinit;
        }

        if (fence.el >= 0 && !poll_fd(fence.el, POLLIN, 1000)) {
          BOOST_LOG(warning) << "Gamescope stream capture: frame fence timed out";
          release(frame.pool_id, frame.slot);
          return std::nullopt;
        }

        std::shared_ptr<img_t> image;
        const bool hide = session->curtain_hides(std::chrono::steady_clock::now());
        if (hide && curtain_drawn) {
          release(frame.pool_id, frame.slot);
          // Still ask whether to go on: with every frame dropped here, nothing else would notice the stream ending.
          return push(nullptr, false) ? std::nullopt : std::optional<capture_e> {capture_e::ok};
        }
        if (!pull(image)) {
          release(frame.pool_id, frame.slot);
          return capture_e::interrupted;
        }

        auto *descriptor = static_cast<egl::img_descriptor_t *>(image.get());
        descriptor->reset();
        // A Steam library game's session shows nothing of Steam: one blank picture (sequence 0, as the dummy),
        // which the encoder repeats, stands in for Gamescope's frames until the session shows them again.
        curtain_drawn = hide;
        lift_requested = false;
        if (curtain_drawn) {
          release(frame.pool_id, frame.slot);
          descriptor->sequence = 0;
          descriptor->frame_timestamp = std::chrono::steady_clock::now();
          return push(std::move(image), true) ? std::nullopt : std::optional<capture_e> {capture_e::ok};
        }
        descriptor->sd.width = width;
        descriptor->sd.height = height;
        descriptor->sd.fourcc = fourcc;
        descriptor->sd.modifier = modifier;
        std::fill_n(descriptor->sd.offsets, 4, 0);
        std::fill_n(descriptor->sd.pitches, 4, 0);
        descriptor->sd.fds[0] = ::fcntl(slots[frame.slot].fd.el, F_DUPFD_CLOEXEC, 0);
        descriptor->sd.offsets[0] = static_cast<int>(slots[frame.slot].offset);
        descriptor->sd.pitches[0] = static_cast<int>(slots[frame.slot].pitch);
        descriptor->sequence = ++sequence;
        // Both clocks are CLOCK_MONOTONIC. It counts the composite as host time.
        descriptor->frame_timestamp = std::chrono::steady_clock::time_point {std::chrono::nanoseconds {frame.submit_time_ns}};

        leases.push_back({image, sequence, frame.pool_id, frame.slot});
        if (!push(std::move(image), true)) {
          return capture_e::ok;
        }
        return std::nullopt;
      }

      void release(std::uint32_t pool_id, std::uint32_t slot) {
        auto message = make_message<ares_client_release>(ARES_CLIENT_RELEASE);
        message.pool_id = pool_id;
        message.slot = slot;
        send_message(&message, sizeof(message));
      }

      // A slot goes back once the encoder is past it: its image is free and is not the one it
      // last started on, which it reads until the next begins (the VCN reads the buffer directly,
      // NVENC's device converts it again, and the last picture is encoded again when nothing new
      // comes). A dma-buf polls writable when all its fences have signalled; NVENC's device waits
      // for its own reads before it moves on.
      void release_finished() {
        const auto reading = converted->load();
        std::erase_if(leases, [&](const lease_t &lease) {
          if (lease.image.use_count() > 2 || lease.sequence == reading) {
            return false;
          }
          if (lease.pool_id == current_pool && lease.slot < slots.size() &&
              !poll_fd(slots[lease.slot].fd.el, POLLOUT, 0)) {
            return false;
          }
          static_cast<egl::img_descriptor_t *>(lease.image.get())->reset();
          if (lease.pool_id == current_pool) {
            release(lease.pool_id, lease.slot);
          }
          return true;
        });
      }

      mem_type_e mem_type {mem_type_e::vaapi};
      bool probe_only {false};
      bool hdr {false};  ///< Asked Gamescope for PQ.
      bool hello_pq {false};
      bool game_input_held {false};  ///< ARES_STATE_GAME_INPUT_HELD as last reported.
      color::color_t color;
      std::optional<std::chrono::steady_clock::time_point> gamescope_gone;
      std::uint32_t refresh_mhz {};
      file_t connection;
      file_t encode_render_fd;
      std::shared_ptr<session_t> session;
      std::string socket_path;
      std::uint32_t current_pool {};
      std::uint32_t fourcc {};
      std::uint64_t modifier {};
      std::vector<slot_t> slots;
      std::deque<lease_t> leases;
      std::uint64_t sequence {};
      const bool poll_events {config::video.gamescope_stream_poll == "events"};
      std::shared_ptr<stream_progress_t> converted {std::make_shared<stream_progress_t>(poll_events)};
      bool curtain_drawn {false};
      bool lift_requested {false};  ///< A frame was asked for since the drawn curtain lifted.
      std::uint64_t late_releases {};  ///< Slots that went back only on the events mode's timeout.
    };
  }  // namespace

  void session_t::attach(int new_fd) {
    std::lock_guard lock {mutex};
    fd = new_fd;
  }

  void session_t::detach(int old_fd) {
    std::lock_guard lock {mutex};
    if (fd == old_fd) {
      fd = -1;
    }
  }

  bool session_t::send(const void *message, std::size_t size) {
    std::lock_guard lock {mutex};
    return fd >= 0 && ::send(fd, message, size, MSG_NOSIGNAL) == static_cast<ssize_t>(size);
  }

  void session_t::draw_curtain(std::chrono::milliseconds reveal_after, std::string name) {
    std::lock_guard lock {curtain_mutex};
    curtain.emplace(reveal_after);
    reveal_after_s.store(static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(reveal_after).count()));
    curtain_name = std::move(name);
    game_running = false;
    focus.close();
    hidden_now.store(true);
  }

  void session_t::set_hidden(bool hide) {
    std::lock_guard lock {curtain_mutex};
    curtain.reset();
    reveal_after_s.store(0);
    focus.close();
    hidden_now.store(hide);
  }

  void session_t::curtain_game(bool running, const std::string &display) {
    std::lock_guard lock {curtain_mutex};
    game_running = running;
    if (!display.empty()) {
      x_display = display;
    }
  }

  void session_t::curtain_watched() {
    std::lock_guard lock {curtain_mutex};
    if (curtain && hidden_now.load()) {
      curtain->watched_from(std::chrono::steady_clock::now());
    }
  }

  bool session_t::curtain_hides(std::chrono::steady_clock::time_point now) {
    std::lock_guard lock {curtain_mutex};
    if (!curtain) {
      return hidden_now.load();
    }
    const auto front = focus.focus(x_display);
    const bool hide = curtain->hidden(front ? std::optional {front->front} : std::nullopt, game_running, now, front ? std::optional {front->game_window} : std::nullopt);
    if (hide != hidden_now.exchange(hide)) {
      BOOST_LOG(info) << "Gamescope stream capture: " << curtain_name << (hide ? ": holding the stream back" : ": showing the stream")
                      << " (app in front " << (front ? std::to_string(front->front) : "unknown") << (curtain->gave_up() ? ", no game window in time)" : ")");
    }
    return hide;
  }

  void session_t::set_client_display(const client_hdr::display_t &client) {
    std::lock_guard lock {mutex};
    display = client;
  }

  client_hdr::display_t session_t::client_display() {
    std::lock_guard lock {mutex};
    return display;
  }

  void session_t::on_input_returned(const void *owner, std::function<void()> callback) {
    std::lock_guard lock {listener_mutex};
    listener_owner = owner;
    listener = std::move(callback);
  }

  void session_t::forget_input_returned(const void *owner) {
    std::lock_guard lock {listener_mutex};
    if (listener_owner == owner) {
      listener_owner = nullptr;
      listener = {};
    }
  }

  void session_t::input_returned() {
    std::lock_guard lock {listener_mutex};
    if (listener) {
      listener();
    }
  }

  std::shared_ptr<session_t> session_for(const std::string &socket) {
    std::lock_guard lock {sessions_mutex};
    auto &session = sessions[socket];
    if (!session) {
      session = std::make_shared<session_t>();
    }
    return session;
  }

  std::shared_ptr<session_t> find_session(const std::string &socket) {
    std::lock_guard lock {sessions_mutex};
    const auto it = sessions.find(socket);
    return it == sessions.end() ? nullptr : it->second;
  }

  void forget_session(const std::string &socket) {
    std::lock_guard lock {sessions_mutex};
    sessions.erase(socket);
  }

  std::shared_ptr<display_t> display(mem_type_e memory, const video::config_t &config) {
    auto display = std::make_shared<stream_display_t>();
    if (!display->init(memory, config)) {
      return nullptr;
    }
    return display;
  }
}  // namespace platf::gamescope_stream
