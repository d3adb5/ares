#pragma once

namespace ares::build {
  inline void add_web_assets(const std::filesystem::path &root, const std::filesystem::path &out,
                             const std::filesystem::path &runtime_assets) {
    const auto script = root / "mcpp/host/stage-assets.sh";
    const auto web = root / "src_assets/common/assets/web";
    const auto assets = out / "assets";
    const auto stamp = out / "ares-web-assets.stamp";
    const auto depfile = out / "ares-web-assets.d";
    std::ostringstream define;
    define << "ARES_ASSETS_DIR=" << std::quoted(runtime_assets.string());
    mcpp::define(define.str().c_str());

    mcpp::action action;
    action.id = "ares-web-assets";
    action.role = mcpp::roles::prepare;
    action.depfile = depfile.c_str();
    action.arg("bash").arg(script.c_str()).arg(root.c_str()).arg(assets.c_str())
      .arg(stamp.c_str()).arg(depfile.c_str())
      .input(script.c_str()).input((script.parent_path() / "depfile.sh").c_str())
      .input((web / "package.json").c_str())
      .input((web / "vite.config.ts").c_str())
      .input((web / "tsconfig.json").c_str())
      .input((web / "bun.lock").c_str())
      .output(stamp.c_str()).output_dir(assets.c_str());
    action.submit();
  }
}  // namespace ares::build
