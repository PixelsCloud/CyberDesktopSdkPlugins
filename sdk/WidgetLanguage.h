#pragma once

#include <string_view>

namespace cdsdk {
constexpr std::string_view widgetLanguage(std::string_view locale) {
    return locale == "zh" || locale.starts_with("zh-") || locale.starts_with("zh_") ? "zh-CN" : "en";
}
}  // namespace cdsdk
