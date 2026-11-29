#include "plugins/deep-whale/BasicClock.h"

namespace deep_basic {
auto BasicSpec::clock() const -> clockplugin::Spec {
    return {id,
            kind == BasicKind::Analog,
            int(rows),
            int(columns),
            kind == BasicKind::Flip,
            kind == BasicKind::Lcd ? clockplugin::Display::Lcd : clockplugin::Display::Classic};
}

bool BasicSpec::hasInlineDate() const {
    return columns == 4 && (kind == BasicKind::Digital || kind == BasicKind::Lcd);
}

const char* BasicSpec::dateSetting() const {
    // Saved instances include the previous toggle defaults. Give the new displays their own opt-outs.
    return hasInlineDate() ? "show_calendar_date" : "date";
}

const char* BasicSpec::secondsSetting() const {
    return kind == BasicKind::Lcd && columns == 2 ? "show_seconds_inline" : "seconds";
}
}  // namespace deep_basic
