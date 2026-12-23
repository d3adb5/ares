/**
 * @file src/steam_session.h
 * @brief The Steam of isolated sessions: its games and curtain, kept warm or running between launches, and its keeper.
 *
 * Part of process.cpp, its only includer, after the helpers and isolated_runtime_t: that struct stays there, where
 * upstream edits it, so this can't be compiled alone. process.cpp uses steam_game_ended (follows the game, feeds the
 * curtain), park_warm, adopt_warm_runtime, shut_down_session_steam, find_kept_*, quit_steam_games_soon and the keeper's
 * start, wake and stop.
 */
#pragma once

// standard includes
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// local includes
#include "logging.h"
#include "nvhttp.h"
#include "platform/linux/gamescope_session.h"
#include "platform/linux/gamescope_stream.h"
#include "platform/linux/steam_gate.h"
#include "process.h"
#include "steam_keeper_backoff.h"
#include "steam_library.h"

namespace proc {
  namespace {
    // process.cpp's, which also stop and follow sessions without Steam.
    bool isolated_runtime_running(const std::shared_ptr<isolated_runtime_t> &runtime);
    void stop_isolated_runtime(const std::shared_ptr<isolated_runtime_t> &runtime);

    /**
     * @brief Ask the session's Steam for a non-Steam game once its UI has loaded them.
     *
     * A launch on Steam's command line reaches the UI first, which then waits for ever on an id it cannot resolve
     * (the library shows "Cancel"). After 20 s without the UI's log line the launch is sent anyway.
     */
    void send_steam_shortcut(isolated_runtime_t &runtime, std::uint32_t appid) {
      const bool ready = runtime.warm_reused || steam_library::ui_ready(steam_library::ui_log(steam_root()), runtime.steam_ui_log_size);
      if (!ready && std::chrono::steady_clock::now() - runtime.steam_started_at < 20s) {
        return;
      }
      runtime.game_sent = true;
      const auto command = steam_library::send_command(runtime.app.cmd, appid, runtime.app.steam_shortcut);
      BOOST_LOG(info) << "[IsolatedSession] Steam's UI " << (ready ? "is up" : "did not report in") << "; launching "
                      << runtime.app.name << ": [" << command << ']';
      std::error_code ec;
      boost::filesystem::path working_dir;
      auto child = platf::run_command(false, true, command, working_dir, runtime.env, nullptr, ec, nullptr);
      if (ec) {
        BOOST_LOG(warning) << "[IsolatedSession] Could not launch " << runtime.app.name << ": " << ec.message();
        return;
      }
      child.detach();
    }

    /// The DISPLAY of the user's running Steam: in a session, Gamescope's first Xwayland, whose root has its focus.
    std::string steam_x_display() {
      const char *home = std::getenv("HOME");
      pid_t pid = 0;
      std::ifstream {std::string {home ? home : ""} + "/.steam/steam.pid"} >> pid;
      if (pid <= 0 || read_proc_line(pid, "comm") != "steam") {
        return {};
      }
      std::ifstream environ {"/proc/" + std::to_string(pid) + "/environ"};
      for (std::string variable; std::getline(environ, variable, '\0');) {
        if (variable.starts_with("DISPLAY=")) {
          return variable.substr(8);
        }
      }
      return {};
    }

    /// What the curtain over the game (gamescope_stream session_t) needs from here: whether the game runs, and where to look.
    void tell_steam_curtain(isolated_runtime_t &runtime, bool game_running) {
      if (runtime.steam_x_display.empty()) {
        runtime.steam_x_display = steam_x_display();
      }
      platf::gamescope_stream::session_for(runtime.gamescope_stream_socket)->curtain_game(game_running, runtime.steam_x_display);
    }

    /**
     * @brief Whether a Steam library entry's game has quit, which ends its session.
     *
     * Steam itself stays up after the game, back in Big Picture, so the session's own processes never end it.
     * The stream loop asks every 150 ms: a known reaper costs one read, /proc is scanned 4 times a second without.
     */
    bool steam_game_ended(isolated_runtime_t &runtime) {
      if (runtime.app.steam_appid.empty()) {
        return false;
      }
      const auto appid = steam_library::parse_appid(runtime.app.steam_appid);
      if (!appid) {
        return false;
      }
      std::lock_guard<std::mutex> lock(runtime.game_mutex);
      if ((runtime.app.steam_shortcut || runtime.warm_reused) && !runtime.game_sent) {
        send_steam_shortcut(runtime, *appid);
      }
      if (runtime.game_ended) {
        return true;
      }
      const auto now = std::chrono::steady_clock::now();
      const bool known = runtime.game_reaper && steam_library::is_reaper(*appid, "/proc/" + std::to_string(runtime.game_reaper));
      if (!known && now - runtime.game_scanned_at >= 250ms) {
        runtime.game_scanned_at = now;
        runtime.game_reaper = steam_library::game_reaper(*appid);
      }
      const bool running = known || runtime.game_reaper != 0;
      if (runtime.app.steam_hide && !runtime.gamescope_stream_socket.empty()) {
        tell_steam_curtain(runtime, running);
      }
      if (running) {
        runtime.game_watch.ended(true, now);
        return false;
      }
      runtime.game_ended = runtime.game_watch.ended(false, now);
      if (!runtime.app.steam_end_with_game) {
        runtime.game_ended = false;  // followed for the curtain only
      }
      if (runtime.game_ended) {
        BOOST_LOG(info) << "[IsolatedSession] " << runtime.app.name << " quit; ending " << runtime.runtime_id << '.';
      }
      return runtime.game_ended;
    }

    std::string steam_warm_key(const ctx_t &app, const rtsp_stream::launch_session_t &launch_session) {
      // A Steam kept running serves any rate: each stream's CONFIGURE sets Gamescope's.
      const int fps = app.steam_keep_running ? 0 : launch_session.fps;
      return std::format("{}|{}x{}@{}|hdr{}", steam_library::template_command(app.cmd), launch_session.width, launch_session.height, fps, launch_session.enable_hdr ? 1 : 0);
    }

    /// Who started the Steam that is kept running, before any client took it.
    constexpr std::string_view STEAM_KEEPER {"ares-steam-keeper"};

    /// Kept running and no client's: any client's Steam launch takes it.
    bool kept_for_anyone(const isolated_runtime_t &runtime) {
      return runtime.app.steam_keep_running && runtime.warm.load();
    }

    void wake_steam_keeper();

    std::filesystem::path warm_mode_path() {
      return platf::appdata() / "steam_warm_mode";
    }

    /// The mode Steam is started in for nobody: the last client's.
    void remember_warm_mode(const rtsp_stream::launch_session_t &launch_session) {
      const steam_library::warm_mode_t mode {launch_session.width, launch_session.height, launch_session.fps, launch_session.enable_hdr, launch_session.surround_info};
      std::ofstream {warm_mode_path()} << mode.str() << '\n';
    }

    steam_library::warm_mode_t remembered_warm_mode() {
      std::ifstream file {warm_mode_path()};
      std::string line;
      std::getline(file, line);
      return steam_library::warm_mode_t::parse(line).value_or(steam_library::warm_mode_t {});
    }

    /**
     * @brief Keep a game entry's Gamescope and Steam after its game quit, so the next launch skips Steam's start.
     *
     * The client sees its app end (any_running, running_for_client) while the runtime lives on; a launch with the
     * same template and mode takes it over (adopt_warm_runtime), anything else or the timer stops it.
     */
    bool park_warm(const std::shared_ptr<isolated_runtime_t> &runtime) {
      const int minutes = runtime->app.steam_keep_warm;
      const bool always = runtime->app.steam_keep_running;
      if ((minutes <= 0 && !always) || runtime->account || runtime->gamescope_stream_socket.empty() || runtime->warm_key.empty()) {
        return false;
      }
      if (runtime->warm.exchange(true)) {
        return true;
      }
      const auto generation = ++runtime->warm_generation;
      runtime->parked_at = std::chrono::steady_clock::now().time_since_epoch().count();
      platf::gamescope_stream::session_for(runtime->gamescope_stream_socket)->set_hidden(true);
      if (always) {
        BOOST_LOG(info) << "[IsolatedSession] Keeping " << runtime->runtime_id << " and its Steam running for the next launch.";
        return true;
      }
      BOOST_LOG(info) << "[IsolatedSession] Keeping " << runtime->runtime_id << " and its Steam warm for " << minutes << " min.";
      std::thread([runtime, generation, minutes]() {
        auto until = std::chrono::steady_clock::now() + std::chrono::minutes {minutes};
        while (std::chrono::steady_clock::now() < until) {
          std::this_thread::sleep_for(1s);
          if (!runtime->warm.load() || runtime->warm_generation.load() != generation || runtime->stopping.load()) {
            return;
          }
          // A game left running in Big Picture is not stopped under the player: the wait starts over while one runs.
          if (std::chrono::steady_clock::now() >= until && steam_library::any_game_running()) {
            until = std::chrono::steady_clock::now() + 1min;
          }
        }
        {
          std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
          if (!runtime->warm.load() || runtime->warm_generation.load() != generation) {
            return;
          }
          const auto it = isolated_runtimes.find(runtime->launch_session_id);
          if (it != isolated_runtimes.end() && it->second == runtime) {
            isolated_runtimes.erase(it);
          }
        }
        BOOST_LOG(info) << "[IsolatedSession] " << runtime->runtime_id << " was kept warm for " << minutes << " min unused; stopping it.";
        stop_isolated_runtime(runtime);
      }).detach();
      return true;
    }

    /// Set from a quit's request until its games are gone: a launch meanwhile waits for them (wait_for_game_quit).
    std::atomic_bool steam_games_quitting {false};

    /// Ends the games Steam runs as Steam's Stop does: each reaper's whole tree, by force after 10 s. Steam stays.
    void quit_steam_games() {
      auto done = util::fail_guard([]() {
        steam_games_quitting.store(false);
      });
      const auto reapers = session_game_reapers();
      if (reapers.empty()) {
        return;
      }
      const auto signal_trees = [&reapers](int signal) {
        for (const auto &[reaper, appid] : reapers) {
          for (const auto pid : steam_library::process_tree(reaper)) {
            ::kill(static_cast<pid_t>(pid), signal);
          }
        }
      };
      const auto alive = [&reapers]() {
        return std::ranges::any_of(reapers, [](const auto &reaper) {
          return steam_library::is_reaper(reaper.second, "/proc/" + std::to_string(reaper.first));
        });
      };
      for (const auto &[reaper, appid] : reapers) {
        BOOST_LOG(info) << "[IsolatedSession] Quitting the game Steam runs (app " << appid << ", reaper " << reaper << "); Steam stays.";
      }
      signal_trees(SIGTERM);
      const auto deadline = std::chrono::steady_clock::now() + 10s;
      while (alive() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(100ms);
      }
      if (alive()) {
        BOOST_LOG(warning) << "[IsolatedSession] The game ignored SIGTERM for 10 s; killing it.";
        signal_trees(SIGKILL);
      }
    }

    void quit_steam_games_soon() {
      steam_games_quitting.store(true);
      std::thread(quit_steam_games).detach();
    }

    /// Waits up to 15 s for a quit in progress; then a second more for Steam to see its game gone.
    void wait_for_game_quit() {
      if (!steam_games_quitting.load()) {
        return;
      }
      BOOST_LOG(info) << "[IsolatedSession] Waiting for the game being quit to end before the launch.";
      for (const auto until = std::chrono::steady_clock::now() + 15s; steam_games_quitting.load() && std::chrono::steady_clock::now() < until;) {
        std::this_thread::sleep_for(100ms);
      }
      std::this_thread::sleep_for(1s);
    }

    /**
     * @brief Ask the Steam a session started to shut down, before the session is stopped.
     *
     * Stopping the session's processes gives Steam no time to log off and save
     * its config. Only this session's own client is asked: Steam is one instance
     * per user, and one started elsewhere took this session's launch for itself.
     */
    void shut_down_session_steam(const isolated_runtime_t &runtime) {
      const char *home = std::getenv("HOME");
      pid_t pid = 0;
      std::ifstream {std::string {home ? home : ""} + "/.steam/steam.pid"} >> pid;
      // The pid file outlives the client, and with none left -shutdown starts Steam's updater.
      if (pid <= 0 || read_proc_line(pid, "comm") != "steam") {
        return;
      }
      std::ifstream environ {"/proc/" + std::to_string(pid) + "/environ"};
      const std::string env_of_steam {std::istreambuf_iterator<char> {environ}, {}};
      const auto &started_for = runtime.steam_client_uuid.empty() ? runtime.client_uuid : runtime.steam_client_uuid;
      if (env_of_steam.find("APOLLO_CLIENT_UUID=" + started_for) == std::string::npos) {
        BOOST_LOG(info) << "[IsolatedSession] Steam (pid " << pid << ") is not " << runtime.runtime_id << "'s; leaving it running.";
        return;
      }

      const auto command = platf::gamescope::steam_shutdown_command(runtime.app.cmd);
      BOOST_LOG(info) << "[IsolatedSession] Asking Steam to shut down: [" << command << ']';
      std::error_code ec;
      boost::filesystem::path working_dir;
      boost::process::v1::group group;
      auto child = platf::run_command(false, true, command, working_dir, runtime.env, nullptr, ec, &group);
      if (ec) {
        BOOST_LOG(warning) << "[IsolatedSession] Could not ask Steam to shut down: " << ec.message();
        return;
      }

      const auto deadline = std::chrono::steady_clock::now() + 30s;
      while (read_proc_line(pid, "comm") == "steam" && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(100ms);
      }
      if (read_proc_line(pid, "comm") == "steam") {
        BOOST_LOG(warning) << "[IsolatedSession] Steam did not shut down within 30 s; stopping the session anyway.";
      } else {
        BOOST_LOG(info) << "[IsolatedSession] Steam has shut down.";
      }
      terminate_process_group(child, group, 0s);
    }

    /// The Steam kept running for any client, while none has it.
    std::shared_ptr<isolated_runtime_t> find_kept_steam_locked() {
      for (const auto &[id, runtime] : isolated_runtimes) {
        if (runtime && kept_for_anyone(*runtime) && !runtime->stopping.load()) {
          return runtime;
        }
      }
      return {};
    }

    /// The Steam kept running this client has just left: Athena's Quit Session ends the stream, then sends /cancel.
    std::shared_ptr<isolated_runtime_t> find_just_left_locked(const std::string &client_uuid) {
      const auto runtime = find_kept_steam_locked();
      const std::chrono::steady_clock::time_point parked {std::chrono::steady_clock::duration {runtime ? runtime->parked_at.load() : 0}};
      return runtime && runtime->client_uuid == client_uuid && std::chrono::steady_clock::now() - parked < 30s ? runtime : nullptr;
    }

    struct kept_game_t {
      std::shared_ptr<isolated_runtime_t> runtime;
      ctx_t app;  ///< the entry of the game it runs
    };

    /**
     * @brief The Steam kept running with a game its client left running, and that game's entry.
     *
     * Any client sees it as its running app (serverinfo, /resume, /cancel), as Moonlight-style clients expect: the same
     * entry resumes it, another one asks the user to quit it first. A game the library doesn't list (started in Big
     * Picture) is reported as the Steam entry.
     */
    std::optional<kept_game_t> find_kept_game() {
      // Being quit, it is gone already: clients check that /cancel worked through serverinfo right after it.
      if (steam_games_quitting.load()) {
        return std::nullopt;
      }
      std::shared_ptr<isolated_runtime_t> runtime;
      ctx_t kept_app;
      {
        std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
        runtime = find_kept_steam_locked();
        if (!runtime) {
          return std::nullopt;
        }
        kept_app = runtime->app;
      }
      const auto entry = kept_app.steam_appid.empty() ? std::nullopt : steam_library::parse_appid(kept_app.steam_appid);
      const auto game = steam_library::reported_game(entry, session_games());
      if (!game) {
        return std::nullopt;
      }
      if (game == entry) {
        return kept_game_t {runtime, kept_app};
      }
      const auto &apps = proc.get_apps();
      const auto listed = std::ranges::find_if(apps, [&game](const ctx_t &app) {
        return !app.steam_appid.empty() && steam_library::parse_appid(app.steam_appid) == game;
      });
      if (listed != apps.end()) {
        return kept_game_t {runtime, *listed};
      }
      if (kept_app.steam_appid.empty()) {
        return kept_game_t {runtime, kept_app};
      }
      const auto steam = std::ranges::find_if(apps, [](const ctx_t &app) {
        return app.steam_appid.empty() && app.steam_keep_running && runs_steam(app) && !app.host_session;
      });
      return steam != apps.end() ? std::optional {kept_game_t {runtime, *steam}} : std::nullopt;
    }

    /// Whether a process lives and runs a program: not gone, not a zombie its parent has yet to reap.
    bool alive(pid_t pid) {
      std::ifstream file {"/proc/" + std::to_string(pid) + "/cmdline"};
      return pid > 0 && file.peek() != std::ifstream::traits_type::eof();
    }

    /**
     * @brief Keeps the Steam of an entry with steam-library-keep-running up while Ares runs.
     *
     * Started a while after Ares starts, and again a few seconds after it exits, unless the desktop has Steam: then
     * once that one is gone. A gate on Steam's launcher hands an idle one over to a desktop start (on_desktop_start).
     */
    class steam_keeper_t {
    public:
      static constexpr auto SETTLE = 10s;  ///< After Ares' start; after the desktop's Steam left (it restarts to update).
      static constexpr auto AFTER_EXIT = 5s;
      static constexpr auto POLL = 5s;  ///< Reads two small /proc files; launches and exits wake it at once.
      static constexpr auto SWEEP = 10min;  ///< Reads every process' maps and fds: not each POLL.
      static constexpr auto SWEEP_AGE = 10min;  ///< Unused this long while Steam runs: dropped, not yet picked up.

      steam_keeper_t():
          thread {[this]() {
            run();
          }} {}

      ~steam_keeper_t() {
        {
          std::lock_guard lock {mutex};
          stop = true;
        }
        wakeup.notify_all();
        thread.join();
        gate.reset();
      }

      void wake() {
        {
          std::lock_guard lock {mutex};
          woken = true;
        }
        wakeup.notify_all();
      }

      /**
       * A start of Steam's launcher, held until this returns. Ares' own pass at once. The desktop's finds Steam
       * gone if it was only kept for nobody, and starts it on the desktop; it reaches the streamed one if a client
       * has it or a game runs in it.
       */
      static void on_desktop_start(pid_t pid) {
        if (started_by_ares(pid)) {
          return;
        }
        desktop_launcher = pid;
        // One being started for nobody is let finish, then stopped.
        for (const auto until = std::chrono::steady_clock::now() + 60s; std::chrono::steady_clock::now() < until;) {
          {
            std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
            if (!isolated_launching_clients.contains(std::string {STEAM_KEEPER})) {
              break;
            }
          }
          std::this_thread::sleep_for(200ms);
        }
        std::shared_ptr<isolated_runtime_t> kept;
        {
          std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
          kept = find_kept_steam_locked();
          if (!kept) {
            return;
          }
          if (steam_library::any_game_running()) {
            BOOST_LOG(info) << "[SteamKeeper] The desktop starts Steam (pid " << pid << "), which runs a game in "
                            << kept->runtime_id << "; it stays there.";
            return;
          }
          isolated_runtimes.erase(kept->launch_session_id);
        }
        BOOST_LOG(info) << "[SteamKeeper] The desktop starts Steam (pid " << pid << "); handing it over from " << kept->runtime_id << '.';
        stop_isolated_runtime(kept);
      }

    private:
      void run() {
        std::unique_lock lock {mutex};
        wakeup.wait_for(lock, SETTLE, [this]() {
          return stop;
        });
        while (!stop) {
          woken = false;
          lock.unlock();
          pass();
          lock.lock();
          wakeup.wait_for(lock, POLL, [this]() {
            return stop || woken;
          });
        }
      }

      /// The entry whose Steam is kept: the first Steam entry with the setting.
      static std::optional<ctx_t> kept_entry() {
        if (!config::video.isolated_sessions) {
          return std::nullopt;
        }
        for (const auto &app : proc.get_apps()) {
          if (app.steam_keep_running && app.steam_appid.empty() && runs_steam(app) && !app.host_session) {
            return app;
          }
        }
        return std::nullopt;
      }

      /**
       * Whether a gamepad Ares made on the host still exists: its start probes every type, and the kernel takes up to
       * 15 s to give up on the Switch one. A Steam started meanwhile sees that hidraw node in /sys, cannot open it
       * from the session's /dev, and then ignores the client's pad given the same node name (2026-11-17).
       */
      static bool host_pads_present() {
        std::error_code ec;
        for (const auto &entry : std::filesystem::directory_iterator {"/sys/class/hidraw", ec}) {
          std::ifstream uevent {entry.path() / "device" / "uevent"};
          for (std::string line; std::getline(uevent, line);) {
            if (line.starts_with("HID_PHYS=libvirtualhid/")) {
              return true;
            }
          }
        }
        return false;
      }

      static bool desktop_has_steam() {
        const pid_t launcher = desktop_launcher;
        // The launcher lives as long as the Steam it started, across its restarts to update.
        return desktop_steam_pid() != 0 || alive(launcher);
      }

      void pass() {
        sweep_while_steam_runs();
        const auto entry = kept_entry();
        if (!entry) {
          gate.reset();
          gate_tried = false;
          stop_kept_if_idle();
          return;
        }
        if (!gate_tried) {
          gate_tried = true;
          // Static: a held start may be decided after this keeper is gone.
          gate = platf::steam_gate::start("/usr/lib/steam", "bin_steam.sh", &steam_keeper_t::on_desktop_start);
        }

        const auto now = std::chrono::steady_clock::now();
        std::vector<std::shared_ptr<isolated_runtime_t>> runtimes;
        bool launching;
        {
          std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
          for (const auto &[id, runtime] : isolated_runtimes) {
            if (runtime && !runtime->account && runs_steam(runtime->app)) {
              runtimes.push_back(runtime);
            }
          }
          launching = !isolated_launching_clients.empty();
        }
        bool steam_up = false;
        for (const auto &runtime : runtimes) {
          // A client's stream follows its own; one kept for nobody is followed here.
          if (!runtime->warm.load() || isolated_runtime_running(runtime)) {
            steam_up = steam_up || !runtime->stopping.load();
            continue;
          }
          BOOST_LOG(info) << "[SteamKeeper] " << runtime->runtime_id << "'s Steam has exited.";
          // Always a wait: one that hands itself to another Steam of the user exits again at once.
          const auto wait = exit_backoff.after_exit(now - runtime->started_at);
          not_before = std::max(not_before, now + wait.delay);
          if (wait.backing_off) {
            BOOST_LOG(warning) << "[SteamKeeper] Steam keeps exiting right after start; next try in " << wait.delay.count() << " s.";
          }
          {
            std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
            const auto it = isolated_runtimes.find(runtime->launch_session_id);
            if (it != isolated_runtimes.end() && it->second == runtime) {
              isolated_runtimes.erase(it);
            }
          }
          stop_isolated_runtime(runtime);
        }
        const bool desktop = desktop_has_steam();
        if ((had_steam && !steam_up) || (had_desktop && !desktop)) {
          not_before = std::max(not_before, now + (had_desktop ? SETTLE : AFTER_EXIT));
        }
        had_steam = steam_up;
        had_desktop = desktop;
        if (!steam_up && host_pads_present()) {
          not_before = std::max(not_before, now + SETTLE);  // and a while after the last one is gone
          return;
        }
        if (steam_up || desktop || launching || now < not_before) {
          return;
        }
        start(*entry);
      }

      void start(const ctx_t &entry) {
        const auto mode = steam_library::warm_mode_t::parse_setting(entry.steam_keep_running_mode).value_or(remembered_warm_mode());
        auto launch_session = std::make_shared<rtsp_stream::launch_session_t>();
        launch_session->id = nvhttp::next_launch_id();
        launch_session->unique_id = STEAM_KEEPER;
        launch_session->device_name = "Ares";
        launch_session->perm = crypto::PERM::_all;
        launch_session->input_only = false;
        launch_session->host_audio = false;
        launch_session->width = mode.width;
        launch_session->height = mode.height;
        launch_session->fps = mode.fps;
        launch_session->gcmap = 0;
        launch_session->surround_info = mode.surround;
        launch_session->enable_hdr = mode.hdr;
        launch_session->enable_sops = false;
        launch_session->virtual_display = true;
        launch_session->vsync_double_buffer = false;
        launch_session->scale_factor = 100;
        launch_session->launch_mode = "normal";
        launch_session->control_connect_data = 0;
        launch_session->rtsp_iv_counter = 0;

        BOOST_LOG(info) << "[SteamKeeper] Starting " << entry.name << "'s Steam for the next launch, in " << mode.str() << '.';
        if (const int status = proc.execute_isolated(entry, launch_session); status != 0) {
          failures = std::min(failures + 1, 5);
          const auto wait = std::chrono::minutes {1 << failures};  // 2, 4 ... 32 min
          not_before = std::chrono::steady_clock::now() + wait;
          BOOST_LOG(warning) << "[SteamKeeper] Could not start Steam (" << status << "); trying again in " << wait.count() << " min.";
          return;
        }
        failures = 0;
      }

      /// Segments a running session Steam dropped: the stop's sweep never comes for one kept running.
      void sweep_while_steam_runs() {
        const auto now = std::chrono::steady_clock::now();
        if (now < next_sweep) {
          return;
        }
        next_sweep = now + SWEEP;
        bool steam = false;
        {
          std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
          for (const auto &[id, runtime] : isolated_runtimes) {
            steam = steam || (runtime && !runtime->account && runs_steam(runtime->app) && !runtime->stopping.load());
          }
        }
        if (steam) {
          remove_steam_leftovers(SWEEP_AGE);
        }
      }

      /// With the setting gone, one kept for nobody goes too, unless a game is left in it.
      static void stop_kept_if_idle() {
        std::shared_ptr<isolated_runtime_t> kept;
        {
          std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
          kept = find_kept_steam_locked();
          if (!kept || steam_library::any_game_running()) {
            return;
          }
          isolated_runtimes.erase(kept->launch_session_id);
        }
        stop_isolated_runtime(kept);
      }

      std::mutex mutex;
      std::condition_variable wakeup;
      bool stop {false};
      bool woken {false};
      static inline std::atomic<pid_t> desktop_launcher {0};  ///< The desktop's last start of Steam.
      std::unique_ptr<platf::steam_gate::gate_t> gate;
      bool gate_tried {false};
      bool had_steam {false};
      bool had_desktop {false};
      int failures {0};
      steam_keeper_backoff_t exit_backoff;
      std::chrono::steady_clock::time_point not_before {};
      std::chrono::steady_clock::time_point next_sweep {};
      std::thread thread;  // last: run() uses everything above
    };

    std::mutex steam_keeper_mutex;
    std::unique_ptr<steam_keeper_t> steam_keeper;

    void wake_steam_keeper() {
      std::lock_guard lock {steam_keeper_mutex};
      if (steam_keeper) {
        steam_keeper->wake();
      }
    }

    void start_steam_keeper() {
      std::lock_guard lock {steam_keeper_mutex};
      steam_keeper = std::make_unique<steam_keeper_t>();
    }

    /// Stops the keeper and waits for its pass.
    void stop_steam_keeper() {
      std::unique_ptr<steam_keeper_t> keeper;
      {
        std::lock_guard lock {steam_keeper_mutex};
        keeper = std::move(steam_keeper);
      }
      keeper.reset();  // outside the lock: its last pass may wake it
    }
  }  // namespace

  /**
   * @brief Give a runtime kept warm to a new launch of its client: another game of the library, or the Steam entry.
   *
   * Steam is up already, so the game is asked of it at once (steam_game_ended sends it) unless it still runs; the Steam entry shows
   * Big Picture where Steam was left. The runtime keeps its registry id, as for a resume.
   */
  static bool adopt_warm_runtime(const std::shared_ptr<isolated_runtime_t> &runtime, const ctx_t &app, rtsp_stream::launch_session_t &launch_session) {
    const bool hide = !app.steam_appid.empty() && app.steam_hide;
    // A game still running (its client left without quitting it) is resumed: asked again, Steam says "Game already running".
    const auto wanted = app.steam_appid.empty() ? std::nullopt : steam_library::parse_appid(app.steam_appid);
    const long running = wanted ? steam_library::game_reaper(*wanted) : 0;
    {
      std::lock_guard<std::mutex> lock(isolated_runtimes_mutex);
      const auto it = isolated_runtimes.find(runtime->launch_session_id);
      if (it == isolated_runtimes.end() || it->second != runtime || !runtime->warm.load() || runtime->stopping.load()) {
        return false;
      }
      std::lock_guard<std::mutex> game_lock(runtime->game_mutex);
      ++runtime->warm_generation;
      runtime->app = app;
      runtime->client_uuid = launch_session.unique_id;
      runtime->client_name = launch_session.device_name;
      runtime->warm_reused = true;
      runtime->game_sent = running != 0;
      runtime->game_reaper = running;
      runtime->game_ended = false;
      runtime->game_scanned_at = {};
      runtime->game_watch = steam_library::game_watch_t {};
      runtime->steam_x_display.clear();
      runtime->steam_started_at = std::chrono::steady_clock::now();
      const auto stream = platf::gamescope_stream::session_for(runtime->gamescope_stream_socket);
      if (hide) {
        stream->draw_curtain(std::chrono::seconds {app.steam_hide_timeout}, runtime->runtime_id);
      } else {
        stream->set_hidden(false);
      }
      stream->set_client_display(launch_session.client_hdr_display);
      runtime->warm.store(false);
    }

    launch_session.isolated_session = true;
    launch_session.isolated_runtime_owner_id = runtime->launch_session_id;
    launch_session.isolated_session_profile = runtime->profile;
    launch_session.isolated_runtime_id = runtime->runtime_id;
    launch_session.isolated_seat_id = runtime->seat_id;
    launch_session.session_scoped_virtual_display = true;
    launch_session.session_virtual_display_cleanup_pending = false;
    launch_session.virtual_display = true;
    launch_session.display_name = runtime->display_name;
    launch_session.display_guid = runtime->display_guid;
    launch_session.drm_device_path = runtime->drm_device_path;
    launch_session.wayland_display = runtime->wayland_display;
    launch_session.kwin_wayland_socket = runtime->kwin_wayland_socket;
    launch_session.kwin_pipewire_socket = runtime->kwin_pipewire_socket;
    launch_session.gamescope_stream_socket = runtime->gamescope_stream_socket;
    if (!app.allow_client_commands) {
      launch_session.client_do_cmds.clear();
      launch_session.client_undo_cmds.clear();
    }
    BOOST_LOG(info) << "[IsolatedSession] " << app.name << " takes over " << runtime->runtime_id << ", kept warm with its Steam"
                    << (running ? "; the game still runs there: resuming it, not launching it again." : ".");
    return true;
  }
}  // namespace proc
