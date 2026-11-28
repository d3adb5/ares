/**
 * @file tests/unit/platform/test_gamescope_stream_nvenc.cpp
 * @brief Opt-in tests of NVENC capture from a live `gamescope --backend=ares`.
 */
#include "../../tests_common.h"

#include <algorithm>
#include <cstdlib>
#include <drm_fourcc.h>
#include <fstream>
#include <iostream>
#include <optional>
#include <src/platform/linux/gamescope_stream.h>
#include <src/platform/linux/graphics.h>
#include <src/platform/linux/misc.h>
#include <src/video.h>
#include <string>
#include <vector>

#ifdef ARES_BUILD_CUDA
  #include <src/platform/linux/cuda.h>

extern "C" {
  #include <libavutil/frame.h>
  #include <libavutil/hwcontext.h>
}
#endif

namespace {
  const char *stream_socket() {
    const char *socket = std::getenv("ARES_STREAM_TEST_SOCKET");
    return socket && *socket ? socket : nullptr;
  }

  video::config_t stream_config(const char *socket) {
    video::config_t config {};
    config.width = 1920;
    config.height = 1080;
    config.framerate = 60;
    config.dynamicRange = 0;
    config.gamescope_stream_socket = socket;
    return config;
  }

  std::shared_ptr<platf::img_t> capture_one(platf::display_t &display) {
    std::shared_ptr<platf::img_t> frame;
    std::vector<std::shared_ptr<platf::img_t>> pool;
    bool cursor = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds {5};
    display.capture(
      [&](std::shared_ptr<platf::img_t> &&img, bool captured) {
        if (captured && img) {
          frame = std::move(img);
          return false;
        }
        return std::chrono::steady_clock::now() < deadline;
      },
      [&](std::shared_ptr<platf::img_t> &out) {
        out = pool.emplace_back(display.alloc_img());
        return true;
      },
      &cursor
    );
    return frame;
  }

  struct picture_t {
    int width {};
    int height {};
    std::vector<std::uint8_t> rgb;
  };

  /** A binary PPM (P6, maxval 255), such as gamescope-ares-client --dump writes. */
  std::optional<picture_t> read_ppm(const std::string &path) {
    std::ifstream file {path, std::ios::binary};
    std::string magic;
    int maxval {};
    picture_t picture;
    if (!(file >> magic >> picture.width >> picture.height >> maxval) || magic != "P6" || maxval != 255) {
      return std::nullopt;
    }
    file.get();
    picture.rgb.resize(static_cast<std::size_t>(picture.width) * picture.height * 3);
    if (!file.read(reinterpret_cast<char *>(picture.rgb.data()), static_cast<std::streamsize>(picture.rgb.size()))) {
      return std::nullopt;
    }
    return picture;
  }
}  // namespace

#ifdef ARES_BUILD_CUDA

// Gamescope composites into whichever of the layouts it was offered the GPU exports; NVENC's
// capture offers what EGL on its CUDA device imports, its own tiled layouts before linear.
// With ARES_STREAM_TEST_PICTURE naming a PPM of the same static scene (gamescope-ares-client
// --dump, from a linear buffer), the imported frame is compared with it.
TEST(GamescopeStreamNvenc, FramesComeInALayoutNvencImports) {
  const char *socket = stream_socket();
  if (!socket) {
    GTEST_SKIP() << "Set ARES_STREAM_TEST_SOCKET to a gamescope started with --backend ares";
  }
  ASSERT_EQ(gbm::init(), 0);
  if (cuda::init()) {
    GTEST_SKIP() << "No CUDA driver";
  }

  const auto importable = cuda::importable_modifiers(DRM_FORMAT_XRGB8888);
  ASSERT_FALSE(importable.empty());

  auto display = platf::gamescope_stream::display(platf::mem_type_e::cuda, stream_config(socket));
  ASSERT_TRUE(display);
  auto frame = capture_one(*display);
  ASSERT_TRUE(frame);
  auto &descriptor = static_cast<egl::img_descriptor_t &>(*frame);
  EXPECT_EQ(descriptor.sd.fourcc, DRM_FORMAT_XRGB8888);
  EXPECT_TRUE(std::ranges::contains(importable, descriptor.sd.modifier)) << std::hex << descriptor.sd.modifier;
  if (std::ranges::any_of(importable, [](std::uint64_t modifier) {
        return modifier != DRM_FORMAT_MOD_LINEAR;
      })) {
    EXPECT_NE(descriptor.sd.modifier, DRM_FORMAT_MOD_LINEAR);
  }

  const char *reference_path = std::getenv("ARES_STREAM_TEST_PICTURE");
  if (!reference_path || !*reference_path) {
    return;
  }
  const auto reference = read_ppm(reference_path);
  ASSERT_TRUE(reference) << reference_path;
  ASSERT_EQ(reference->width, descriptor.sd.width);
  ASSERT_EQ(reference->height, descriptor.sd.height);

  // Import it as the NVENC device does, then read the texture back.
  file_t fd {platf::open_encode_render_node(true)};
  gbm::gbm_t gbm {gbm::create_device(fd.el)};
  auto egl_display = egl::make_display(gbm.get());
  auto ctx = egl::make_ctx(egl_display.get());
  ASSERT_TRUE(egl_display && ctx);
  auto rgb = egl::import_source(egl_display.get(), descriptor.sd);
  ASSERT_TRUE(rgb);
  auto framebuffer = gl::frame_buf_t::make(1);
  const GLuint texture = (*rgb)->tex[0];
  framebuffer.bind(&texture, &texture + 1);
  gl::ctx.ReadBuffer(GL_COLOR_ATTACHMENT0);
  std::vector<std::uint8_t> rgba(static_cast<std::size_t>(reference->width) * reference->height * 4);
  gl::ctx.ReadPixels(0, 0, reference->width, reference->height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  ASSERT_EQ(gl::ctx.GetError(), static_cast<GLenum>(GL_NO_ERROR));

  // A tiling mistake scrambles blocks of the picture, so compare all of it.
  int worst = 0;
  std::size_t mismatched = 0;
  for (std::size_t pixel = 0; pixel < rgba.size() / 4; ++pixel) {
    int difference = 0;
    for (int channel = 0; channel < 3; ++channel) {
      difference = std::max(difference, std::abs(int {rgba[pixel * 4 + channel]} - int {reference->rgb[pixel * 3 + channel]}));
    }
    worst = std::max(worst, difference);
    mismatched += difference > 2;
  }
  std::cout << "Imported frame against " << reference_path << ": worst channel difference " << worst << ", "
            << mismatched << " pixels off by more than 2" << std::endl;
  EXPECT_EQ(mismatched, 0u);
}

// Gamescope lends capture a few buffers, and each has to come back once NVENC's device has gone on
// to a later frame, or the stream stalls when the pool runs dry. Converts every frame of a scene that
// keeps changing (run glxgears in the session and set ARES_STREAM_TEST_MOVING=1), each into the same
// CUDA frame, as the encoder does.
TEST(GamescopeStreamNvenc, BuffersComeBackWhileTheSceneMoves) {
  const char *socket = stream_socket();
  if (!socket || !std::getenv("ARES_STREAM_TEST_MOVING")) {
    GTEST_SKIP() << "Set ARES_STREAM_TEST_SOCKET to a gamescope started with --backend ares, running a moving "
                    "scene, and ARES_STREAM_TEST_MOVING=1";
  }
  ASSERT_EQ(gbm::init(), 0);
  if (cuda::init()) {
    GTEST_SKIP() << "No CUDA driver";
  }

  auto display = platf::gamescope_stream::display(platf::mem_type_e::cuda, stream_config(socket));
  ASSERT_TRUE(display);
  auto device = display->make_avcodec_encode_device(platf::pix_fmt_e::nv12);
  ASSERT_TRUE(device);
  auto &encode_device = static_cast<platf::avcodec_encode_device_t &>(*device);

  // The CUDA frame FFmpeg's NVENC would encode from, on the primary context as Ares opens it.
  AVBufferRef *hw_device = nullptr;
  ASSERT_EQ(av_hwdevice_ctx_create(&hw_device, AV_HWDEVICE_TYPE_CUDA, nullptr, nullptr, 1 /* AV_CUDA_USE_PRIMARY_CONTEXT */), 0);
  AVBufferRef *hw_frames = av_hwframe_ctx_alloc(hw_device);
  ASSERT_TRUE(hw_frames);
  auto *frames = reinterpret_cast<AVHWFramesContext *>(hw_frames->data);
  frames->format = AV_PIX_FMT_CUDA;
  frames->sw_format = AV_PIX_FMT_NV12;
  frames->width = display->width;
  frames->height = display->height;
  ASSERT_EQ(av_hwframe_ctx_init(hw_frames), 0);
  AVFrame *frame = av_frame_alloc();
  frame->format = AV_PIX_FMT_CUDA;
  frame->width = display->width;
  frame->height = display->height;
  ASSERT_EQ(encode_device.set_frame(frame, hw_frames), 0);

  constexpr int wanted = 300;
  int converted = 0;
  bool failed = false;
  std::vector<std::shared_ptr<platf::img_t>> pool;
  bool cursor = false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds {20};
  display->capture(
    [&](std::shared_ptr<platf::img_t> &&img, bool captured) {
      if (captured && img) {
        if (encode_device.convert(*img)) {
          failed = true;
          return false;
        }
        ++converted;
      }
      return converted < wanted && std::chrono::steady_clock::now() < deadline;
    },
    // Images stay with capture while their buffer is lent; a buffer never given back runs this dry.
    [&](std::shared_ptr<platf::img_t> &out) {
      for (auto &img : pool) {
        if (img.use_count() == 1) {
          out = img;
          return true;
        }
      }
      if (pool.size() >= 8) {
        return false;
      }
      out = pool.emplace_back(display->alloc_img());
      return true;
    },
    &cursor
  );

  device.reset();
  av_buffer_unref(&hw_frames);
  av_buffer_unref(&hw_device);
  EXPECT_FALSE(failed);
  EXPECT_EQ(converted, wanted);
}

// The capture readiness check: capture, conversion and an NVENC encode of an SDR frame.
TEST(GamescopeStreamNvenc, CaptureReadinessEncodesSdr) {
  const char *socket = stream_socket();
  if (!socket) {
    GTEST_SKIP() << "Set ARES_STREAM_TEST_SOCKET to a gamescope started with --backend ares";
  }
  ASSERT_EQ(gbm::init(), 0);
  ASSERT_EQ(video::probe_encoders_without_display(), 0);
  std::string failure;
  ASSERT_EQ(video::check_capture_path(stream_config(socket), failure), 0) << failure;
  const auto readiness = video::last_capture_readiness();
  EXPECT_TRUE(readiness.frame_seen);
  if (readiness.encoder != "nvenc") {
    GTEST_SKIP() << "The probed encoder is " << readiness.encoder << ", not NVENC";
  }
}

#endif
